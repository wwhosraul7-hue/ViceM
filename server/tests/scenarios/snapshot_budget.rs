//! Measurement fixtures, not a new scheduler. Run directly with --nocapture (docs/NETBENCH.md).
use super::{addr, at, Conditions, Config, Msg, World};
use std::collections::BTreeSet;
use vimp_proto::{blob, tdiff, Item, SNAPSHOT, SNAPSHOT_QUANT};

#[derive(Default, Debug)]
struct Wire {
    payload: usize,
    datagrams: usize,
    snapshots: usize,
    snapshot_payload: usize,
}

impl Wire {
    fn record(&mut self, b: &[u8]) {
        self.payload += b.len();
        self.datagrams += 1;
        // These fixtures deliberately don't negotiate session wrapping.
        if matches!(b.get(2), Some(&SNAPSHOT) | Some(&SNAPSHOT_QUANT)) {
            self.snapshots += 1;
            self.snapshot_payload += b.len();
        }
    }

    fn ipv4_udp_bytes(&self) -> usize {
        self.payload + 28 * self.datagrams
    }
}

fn crowd_row(samples: u64, quant: bool, instant: bool) -> Wire {
    let mut w = World::with(
        Config {
            relay_instant: instant,
            ..Config::default()
        },
        Conditions::PERFECT,
        132,
    );
    w.step_ms = 1;
    let peers: Vec<_> = (0..32).map(|i| w.add(&format!("P{i}"))).collect();
    let caps =
        blob::NET_BATCH | blob::NET_PLAYER_BASELINE | if quant { blob::NET_QUANT } else { 0 };
    for &i in &peers {
        w.cl[i].hello_net(caps);
    }
    // Everyone sends once or four times per *existing* 50 ms tick, at offsets 0 or 0/12/25/37.
    // Slightly move them together; peer 1 stays the nearest neighbour of peer 0.
    let send = |w: &mut World| {
        if !(0..samples).any(|n| n * 50 / samples == w.now % 50) {
            return;
        }
        for &i in &peers {
            let (id, local) = (w.id(i), w.local(i));
            w.cl[i].send_move(
                id,
                at(i as f32 * 2.0 + (w.now % 10000) as f32 * 0.0005),
                local,
            );
        }
    };
    w.run(1200, send);
    assert!(w.cl.iter().all(|c| c.net_caps == caps));
    let (observer, source) = (peers[0], w.id(peers[1]));
    let mut wire = Wire::default();
    let mut ages = Vec::new();
    for _ in 0..2000 {
        send(&mut w);
        w.frame_observed(|to, b| {
            if to == addr(observer + 1) {
                wire.record(b);
            }
        });
        let cl = &w.cl[observer];
        if let (Some(now), Some(last)) = (
            cl.server_now(w.local(observer)),
            cl.remotes.get(&source).and_then(|r| r.timeline.last_t()),
        ) {
            let age = tdiff(now, last);
            if age >= 0 {
                ages.push(age);
            }
        }
    }
    assert_eq!(
        ages.len(),
        2000,
        "synchronized observation with a usable nearest pose on each frame"
    );
    ages.sort_unstable();
    let p95 = ages[(95 * ages.len()).div_ceil(100) - 1];
    eprintln!(
        "snapshot-budget players=32 ms=2000 samples_per_tick={samples} relay={} quant={quant} datagrams={} payload_bytes={} ipv4_udp_bytes={} snapshot_packets={} snapshot_payload_bytes={} nearest_age_p95_ms={p95} age_samples={}",
        if instant { "instant" } else { "tick" }, wire.datagrams, wire.payload, wire.ipv4_udp_bytes(), wire.snapshots, wire.snapshot_payload, ages.len()
    );
    assert!(wire.snapshots > 0 && wire.snapshot_payload > 0);
    assert_eq!(
        w.core.flood.moves_dropped, 0,
        "the fixture must not silently compare rate-limited sources"
    );
    wire
}

#[test]
fn snapshot_budget_wire_matrix() {
    for instant in [false, true] {
        let mut prior = [0; 2];
        for samples in [1, 4] {
            let full = crowd_row(samples, false, instant);
            let quant = crowd_row(samples, true, instant);
            // Not an FPS or WAN latency claim. Only compare the controlled shapes on a lossless link.
            assert!(
                quant.ipv4_udp_bytes() < full.ipv4_udp_bytes(),
                "quantization should save wire bytes"
            );
            let bytes = [full.ipv4_udp_bytes(), quant.ipv4_udp_bytes()];
            assert!(
                bytes.iter().zip(prior).all(|(new, old)| *new > old),
                "the larger offered workload should be observable"
            );
            prior = bytes;
        }
    }
}

#[derive(Default)]
struct Scope {
    wire: Wire,
    introduced: BTreeSet<u16>,
    gone: BTreeSet<u16>,
}

impl Scope {
    fn item(&mut self, item: Item) {
        match item {
            Item::Entity { net, .. } | Item::PlayerBaseline { net, .. } => {
                self.introduced.insert(net);
            }
            Item::Gone { net } => {
                self.gone.insert(net);
            }
            _ => {}
        }
    }

    fn record(&mut self, b: &[u8]) {
        self.wire.record(b);
        match Msg::decode(b) {
            Some(Msg::Rel { item, .. }) => self.item(item),
            Some(Msg::RelBatch { items, .. }) => {
                for (_, item) in items {
                    self.item(item);
                }
            }
            _ => {}
        }
    }
}

#[test]
fn snapshot_budget_first_pose_scope() {
    let mut w = World::with(
        Config {
            max: 67,
            ..Config::default()
        },
        Conditions::PERFECT,
        166,
    );
    let mut near = BTreeSet::new();
    let mut far = BTreeSet::new();
    for i in 0..66 {
        let peer = w.add(&format!("P{i}"));
        let (id, local) = (w.id(peer), w.local(peer));
        let x = if i < 2 {
            near.insert(id);
            5.0 + i as f32
        } else {
            far.insert(id);
            2500.0 + i as f32 * 2.0
        };
        w.cl[peer].send_move(id, at(x), local);
    }
    w.run(600, |_| {});
    let obs = w.begin_join("late");
    w.cl[obs].hello_net(blob::NET_BATCH | blob::NET_PLAYER_BASELINE);
    // Count from the first HELLO, including introductions emitted before WELCOME is processed by the client.
    let mut before = Scope::default();
    let mut after = Scope::default();
    for _ in 0..100 {
        w.frame_observed(|to, b| {
            if to == addr(obs + 1) {
                before.record(b);
            }
        });
    }
    assert!(w.cl[obs].id.is_some() && w.cl[obs].server_now(w.local(obs)).is_some());
    let (id, local) = (w.id(obs), w.local(obs));
    w.cl[obs].send_move(id, at(0.0), local);
    for _ in 0..100 {
        w.frame_observed(|to, b| {
            if to == addr(obs + 1) {
                after.record(b);
            }
        });
    }
    for (phase, s) in [("before-first-pose", &before), ("after-first-pose", &after)] {
        eprintln!(
            "snapshot-budget scope={phase} ms=1000 near_introduced={} far_introduced={} near_gone={} far_gone={} datagrams={} payload_bytes={} ipv4_udp_bytes={}",
            near.intersection(&s.introduced).count(), far.intersection(&s.introduced).count(), near.intersection(&s.gone).count(),
            far.intersection(&s.gone).count(), s.wire.datagrams, s.wire.payload, s.wire.ipv4_udp_bytes()
        );
    }
    // Do not lock in today's speculative fan-out. A future fix can reduce pre-pose churn to zero.
    assert!(near.iter().all(|id| w.cl[obs]
        .remotes
        .get(id)
        .is_some_and(|r| r.timeline.last_t().is_some())));
    assert!(far.iter().all(|id| !w.cl[obs].remotes.contains_key(id)));
    assert!(far
        .intersection(&before.introduced)
        .all(|id| after.gone.contains(id)));
}
