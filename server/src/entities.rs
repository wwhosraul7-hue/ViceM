//! Interest management helpers and script-visible entity summary (routing buckets, LOD).
//!
//! The server's authoritative entity list lives in [`crate::Core`]; this module holds shared
//! helpers and types scripts read through the runtime.

use std::collections::{BTreeMap, HashMap};

use vimp_proto::{ENTITY_PED, ENTITY_PLAYER, ENTITY_VEHICLE};

pub const DEFAULT_BUCKET: i32 = 0;

/// N5: Per-client priority accumulator scheduler for entity poses under a byte budget.
/// Near / fast / player entities accumulate priority every tick and get 20–60 Hz; far / stationary / parked
/// entities accumulate slower (~3–5 Hz).
#[derive(Debug, Default)]
pub struct PriorityScheduler {
    acc: HashMap<u16, f32>,
    last_saturated: u16,
}

impl PriorityScheduler {
    /// Selects which entities from `candidates` (`(net, kind, dist_sq, speed, parked)`) should be sent this tick,
    /// respecting `budget_bytes` (0 = unlimited).
    pub fn pick(
        &mut self,
        candidates: &[(u16, u8, f32, f32, bool)],
        entry_bytes: usize,
        budget_bytes: usize,
    ) -> Vec<u16> {
        const CEILING: f32 = 10.0;
        let mut scored: Vec<(f32, u16)> = Vec::with_capacity(candidates.len());
        for &(net, kind, dist_sq, speed, parked) in candidates {
            let base: f32 = if parked {
                0.20
            } else {
                match kind {
                    ENTITY_PLAYER => 1.0,
                    ENTITY_VEHICLE => 1.0,
                    ENTITY_PED => 0.55,
                    _ => 0.4,
                }
            };
            let dist_f = if dist_sq <= 35.0 * 35.0 {
                1.0
            } else if dist_sq <= 100.0 * 100.0 {
                0.55
            } else if dist_sq <= 200.0 * 200.0 {
                0.25
            } else {
                0.15
            };
            let speed_f = if speed > 8.0 {
                1.35
            } else if speed > 1.0 {
                1.0
            } else {
                0.5
            };
            let delta: f32 = (base * dist_f * speed_f).max(0.05);
            let e = self.acc.entry(net).or_insert(1.0);
            *e = (*e + delta).min(CEILING);
            if *e >= 1.0 {
                scored.push((*e, net));
            }
        }
        // Keep accumulator bounded to currently visible entities.
        if self.acc.len() > candidates.len() + 64 {
            let live: std::collections::HashSet<u16> = candidates.iter().map(|c| c.0).collect();
            self.acc.retain(|k, _| live.contains(k));
        }
        // At the ceiling an old unsent pose ties a recently served, fast one. Rotate only
        // these ties; ID ordering everywhere else and the existing byte cap stay unchanged.
        let first = self.last_saturated.wrapping_add(1);
        scored.sort_by(|a, b| b.0.total_cmp(&a.0).then_with(|| {
            if a.0 == CEILING {
                a.1.wrapping_sub(first).cmp(&b.1.wrapping_sub(first))
            } else {
                a.1.cmp(&b.1)
            }
        }));
        let max_entries = if budget_bytes == 0 {
            usize::MAX
        } else {
            (budget_bytes / entry_bytes.max(1)).max(1)
        };
        let mut chosen = Vec::with_capacity(scored.len().min(max_entries));
        for (score, net) in scored.into_iter().take(max_entries) {
            if score == CEILING {
                self.last_saturated = net;
            }
            if let Some(a) = self.acc.get_mut(&net) {
                *a = 0.0;
            }
            chosen.push(net);
        }
        chosen
    }

    pub fn forget(&mut self, net: u16) {
        self.acc.remove(&net);
    }
}

/// Snapshot of one networked entity for server Lua (`GetEntityCoords`, routing buckets...).
#[derive(Debug, Clone, Copy, Default, PartialEq)]
pub struct EntityView {
    pub net: u16,
    /// Stable across ownership changes, different when this network ID is reused.
    pub generation: u64,
    pub kind: u8,
    pub owner: u16,
    pub bucket: i32,
    pub pos: Option<[f32; 3]>,
    pub heading: f32,
    pub model: u64,
    pub health: i16,
    pub weapon: Option<u32>,
    pub vehicle: Option<(u16, i8)>,
    pub tilt: [f32; 2],
    pub velocity: [f32; 3],
    pub ragdoll: bool,
    pub death: Option<(u16, u64)>,
    pub state: Option<vimp_proto::VehState>,
    pub plate: Option<vimp_proto::Plate>,
}

/// Distance rates (always on, vehicles too): the least time between two poses of one entity that go
/// on to a player this far (squared metres) from it, in ms of the shared clock the poses carry. 0: every pose.
/// Within 50 m a player gets everything its sender sends (30 a second from a game with someone that near, after 0.3.3-beta.3);
/// to 150 m 20 a second, to 300 m 10, past it (up to the 350 m where it stops seeing the entity) 5.
pub fn rate_interval_ms(dist_sq: f32) -> u32 {
    if dist_sq <= 50.0 * 50.0 {
        0
    } else if dist_sq <= 150.0 * 150.0 {
        50
    } else if dist_sq <= 300.0 * 300.0 {
        100
    } else {
        200
    }
}

/// Whether a pose taken at `t` goes, when the next one was due at `next` (None: none went yet), one every `every`
/// ms on average whatever the sender's own rate (30 a second thinned to 20 sends two of each three, not one of
/// two); and when the one after is due. Times wrap (u32 ms).
pub fn rate_due(next: Option<u32>, t: u32, every: u32) -> (bool, u32) {
    let Some(next) = next else { return (true, t.wrapping_add(every)) };
    if (t.wrapping_sub(next) as i32) < 0 {
        return (false, next);
    }
    let (a, b) = (next.wrapping_add(every), t.wrapping_add(every / 2));
    (true, if (b.wrapping_sub(a) as i32) > 0 { b } else { a })
}

pub fn entity_type_label(kind: u8) -> &'static str {
    match kind {
        ENTITY_PLAYER => "ped",
        ENTITY_VEHICLE => "vehicle",
        _ => "object",
    }
}

/// Maps `vimp_world_mode` to replicated client convars (`players_only`, `empty_world`).
pub fn world_mode_convars(mode: &str) -> (&'static str, &'static str) {
    match mode.trim().to_ascii_lowercase().as_str() {
        "local" => ("0", "0"),
        _ => ("1", "1"), // `empty` and anything else: players only, empty world sphere
    }
}

#[derive(Debug, Default)]
pub struct ScriptEntities {
    rows: BTreeMap<u16, EntityView>,
    seats: BTreeMap<(u16, i8), u16>,
    last_vehicle: BTreeMap<u16, u16>,
}

impl ScriptEntities {
    pub fn replace(&mut self, rows: impl IntoIterator<Item = EntityView>) {
        let before = std::mem::take(&mut self.seats);
        self.rows.clear();
        for r in rows {
            if let Some(seat) = r.vehicle {
                let held = self.seats.entry(seat).or_insert(r.net);
                if r.kind == vimp_proto::ENTITY_PLAYER {
                    *held = r.net;
                }
            }
            self.rows.insert(r.net, r);
        }
        for ((vehicle, _), ped) in before {
            if self.rows.get(&ped).is_some_and(|r| r.vehicle.map(|v| v.0) != Some(vehicle)) {
                self.last_vehicle.insert(ped, vehicle);
            }
        }
        let rows = &self.rows;
        self.last_vehicle.retain(|ped, vehicle| rows.contains_key(ped) && rows.contains_key(vehicle));
    }

    /// Retire an entity before the next full mirror update. The next entity with this ID must not
    /// inherit a seat or a last vehicle from its previous lifetime.
    pub fn remove(&mut self, net: u16) {
        let Some(row) = self.rows.remove(&net) else { return };
        if row.kind == ENTITY_VEHICLE && self.seats.range((net, i8::MIN)..=(net, i8::MAX)).next().is_some() {
            // Inspect the rows only for an occupied vehicle: all occupants, even a duplicate
            // report that lost the reverse seat lookup, must stop pointing at this vehicle.
            for ped in self.rows.values_mut() {
                if ped.vehicle.is_some_and(|(vehicle, _)| vehicle == net) {
                    ped.vehicle = None;
                }
            }
        }
        self.seats.retain(|&(vehicle, _), ped| vehicle != net && *ped != net);
        self.last_vehicle.retain(|ped, vehicle| *ped != net && *vehicle != net);
    }

    pub fn get(&self, net: u16) -> Option<&EntityView> {
        self.rows.get(&net)
    }

    pub(crate) fn add_vehicle(&mut self, row: EntityView) {
        if row.kind == ENTITY_VEHICLE {
            self.rows.insert(row.net, row);
        }
    }

    /// Make a queued write visible to the next script read, even in the same handler.
    pub(crate) fn set_vehicle_plate(&mut self, net: u16, plate: vimp_proto::Plate) -> Option<u64> {
        let vehicle = self.rows.get_mut(&net).filter(|e| e.kind == ENTITY_VEHICLE)?;
        vehicle.plate = Some(plate);
        Some(vehicle.generation)
    }

    pub fn life(&mut self, net: u16, death: Option<(u16, u64)>) {
        if let Some(r) = self.rows.get_mut(&net) {
            r.death = death;
            if death.is_some() {
                r.health = 0;
            }
        }
    }

    /// Script handles in the current server snapshot, not players from the connection registry.
    /// The server has no script handles for ambient objects or pickups.
    pub fn game_pool(&self, name: &str) -> Vec<u16> {
        let include: fn(u8) -> bool = match name {
            "CPed" => |kind| matches!(kind, ENTITY_PLAYER | ENTITY_PED),
            "CVehicle" => |kind| kind == ENTITY_VEHICLE,
            _ => return Vec::new(),
        };
        self.rows.values().filter(|row| include(row.kind)).map(|row| row.net).collect()
    }

    pub fn places(&self) -> impl Iterator<Item = (u16, u8, Option<[f32; 3]>)> + '_ {
        self.rows.values().map(|r| (r.net, r.kind, r.pos))
    }

    pub fn near(&self, at: [f64; 3], radius: f64, vehicles: bool) -> Vec<u16> {
        let mut found: Vec<(f64, u16)> = self
            .places()
            .filter(|(_, kind, _)| (*kind == ENTITY_VEHICLE) == vehicles)
            .filter_map(|(net, _, pos)| {
                let pos = pos?;
                let d: f64 = (0..3).map(|i| (f64::from(pos[i]) - at[i]).powi(2)).sum();
                (radius >= 0.0 && d <= radius * radius).then_some((d, net))
            })
            .collect();
        found.sort_by(|a, b| a.0.total_cmp(&b.0).then(a.1.cmp(&b.1)));
        found.into_iter().map(|(_, net)| net).collect()
    }

    pub fn ped_in_seat(&self, vehicle: u16, seat: i8) -> Option<u16> {
        self.seats.get(&(vehicle, seat)).copied()
    }

    pub fn last_vehicle(&self, ped: u16) -> Option<u16> {
        self.last_vehicle.get(&ped).copied()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn saturated_pose_budget_reaches_every_id() {
        let mut scheduler = PriorityScheduler::default();
        // Two distant ID blocks exercise the wrap. One near, moving player's pose fits per tick.
        let candidates: Vec<_> = (1..=16).chain((u16::MAX - 15)..=u16::MAX)
            .map(|id| (id, ENTITY_PLAYER, 1.0, 10.0, false)).collect();
        let mut last = BTreeMap::new();
        for tick in 1..=160 {
            let chosen = scheduler.pick(&candidates, 43, 50);
            assert_eq!(chosen.len(), 1);
            last.insert(chosen[0], tick);
        }
        assert_eq!(last.len(), candidates.len());
        assert!(last.values().all(|&tick| 160 - tick < candidates.len()));
    }

    #[test]
    fn rate_bands() {
        assert_eq!(rate_interval_ms(10.0 * 10.0), 0);
        assert_eq!(rate_interval_ms(50.0 * 50.0), 0);
        assert_eq!(rate_interval_ms(100.0 * 100.0), 50);
        assert_eq!(rate_interval_ms(250.0 * 250.0), 100);
        assert_eq!(rate_interval_ms(320.0 * 320.0), 200);
    }

    #[test]
    fn script_entities_know_who_sits_where() {
        let row = |net: u16, kind: u8, vehicle: Option<(u16, i8)>| EntityView {
            net,
            kind,
            owner: net,
            bucket: 0,
            pos: None,
            heading: 0.0,
            model: 0,
            health: 100,
            weapon: None,
            vehicle,
            ..EntityView::default()
        };
        let (car, other) = (row(20, 2, None), row(21, 2, None));
        let mut e = ScriptEntities::default();
        e.replace([row(1, 1, Some((20, -1))), row(2, 1, Some((20, 0))), car, other]);
        assert_eq!((e.ped_in_seat(20, -1), e.ped_in_seat(20, 0), e.ped_in_seat(20, 1), e.ped_in_seat(21, -1)), (Some(1), Some(2), None, None));
        assert_eq!(e.last_vehicle(1), None);
        e.replace([row(1, 1, Some((21, -1))), row(2, 1, Some((20, -1))), car, other]);
        assert_eq!((e.last_vehicle(1), e.last_vehicle(2)), (Some(20), None));
        e.replace([row(1, 1, None), row(2, 1, None), car, other]);
        e.replace([row(1, 1, None), row(2, 1, None), car, other]);
        assert_eq!((e.last_vehicle(1), e.last_vehicle(2)), (Some(21), Some(20)));
        assert_eq!(e.ped_in_seat(20, -1), None);
        e.replace([row(1, 1, None), car]);
        assert_eq!((e.last_vehicle(1), e.last_vehicle(2)), (None, None));
        e.replace([row(1, 1, Some((20, -1))), row(0, 3, Some((20, -1))), row(30, 3, Some((20, -1))), row(31, 3, Some((20, 1))), car]);
        assert_eq!((e.ped_in_seat(20, -1), e.ped_in_seat(20, 1)), (Some(1), Some(31)));
    }

    /// Poses every `gap` ms thinned to one every `every`: how many go in 3 s.
    fn thinned(gap: u32, every: u32, start: u32) -> usize {
        let (mut next, mut n) = (None, 0);
        let mut t = start;
        while t.wrapping_sub(start) < 3000 {
            let (go, nx) = rate_due(next, t, every);
            next = Some(nx);
            n += go as usize;
            t = t.wrapping_add(gap);
        }
        n
    }

    #[test]
    fn rate_due_keeps_the_average() {
        // One every `every` ms on average (within one in 3 s): 30 a second to 20; 20 to 10; 20 to 20: all; 10 a
        // second (an NPC) under a 20 a second cap: all; 20 to 5; and across the clock's wrap.
        let near = |got: usize, want: usize| assert!(got.abs_diff(want) <= 1, "{got} poses, about {want} wanted");
        near(thinned(33, 50, 0), 60);
        near(thinned(50, 100, 0), 30);
        near(thinned(50, 50, 0), 60);
        near(thinned(100, 50, 0), 30);
        near(thinned(50, 200, 0), 15);
        near(thinned(50, 100, u32::MAX - 1000), 30);
    }

    #[test]
    fn world_mode_maps() {
        assert_eq!(world_mode_convars("empty"), ("1", "1"));
        assert_eq!(world_mode_convars("local"), ("0", "0"));
    }
}
