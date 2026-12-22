//! vimp-netbench: the real server (`vimp_server::Core`) and N protocol clients (`vimp_proto::client::Client`) over a
//! simulated network, measured. Each player replays a real recording (testdata/rec-larp1.csv) at its own offset in
//! time and place, at the frame rhythm of a game; every client draws every other one as the game client does (the
//! adaptive delay of client/jitter.h, or a fixed delay) and the drawn place is compared with where that player really
//! was. Reliable items (shots, state nodes, a late joiner's full state) are timed from send to delivery.
//!
//! The point (docs/NETBENCH.md): decide the network's options by measuring them against what VI:MP does today, on
//! the same seeded runs.
//!
//!   vimp-netbench [--profile lan|good|normal|bad|awful|all] [--players N] [--secs S] [--seed K]
//!                 [--delay adaptive|<ms>] [--tick HZ] [--pose-hz HZ] [--fps LO-HI] [--relay instant|tick] [--csv]
//!                 [--phase0] [--npcs N] [--traffic N] [--parked N] [--npc-hz HZ] [--churn]

mod net;
mod play;

use std::collections::BTreeMap;
use std::net::SocketAddr;
use std::time::Instant;

use net::{Link, Profile, PROFILES};
use play::{PlayCfg, Playback, Stats};
use vimp_proto::blob;
use vimp_proto::client::Client;
use vimp_proto::sim::Rng;
use vimp_proto::{appearance, rec, Pose, EVENT_JUMP, NODE_APPEARANCE, NODE_HEALTH, NODE_IDENTITY, NODE_OUTFIT, NODE_WEAPON};
use vimp_server::{Config, Core};

const REC: &str = include_str!("../../../testdata/rec-larp1.csv");

#[derive(Debug, Clone)]
struct Opts {
    profiles: Vec<Profile>,
    players: usize,
    secs: u64,
    seed: u64,
    /// None: adaptive (client/jitter.h); Some(ms): fixed.
    delay: Option<u32>,
    delay_min: f32,
    delay_max: f32,
    delay_pct: f64,
    delay_margin: f32,
    tick: u16,
    /// setr vimp_pose_hz: poses a second each client sends (never more than one a frame).
    pose_hz: u16,
    /// The games' frame rates, lowest and highest (each client gets one in between).
    fps: (f64, f64),
    instant: bool,
    csv: bool,
    // Phase 0 options (N1..N12). The server has batching, quantized poses, the priority scheduler, the retransmit
    // timer and the session token always on; these say what the simulated clients ask for (a client that asks for
    // nothing is an old one, served as before) and which retransmit timer they run.
    net_batch: bool,
    rto: bool,
    fast_retransmit: bool,
    quant: bool,
    budget_kbps: u32,
    hermite: bool,
    extrap_ms: u32,
    blend_back_ms: f32,
    max_dgram: usize,
    session_token: bool,
    /// Shared people (ENTITY_PED), driven traffic and parked cars in all, spread over the players (--npcs, --traffic,
    /// --parked): each owner sends their poses at `npc_hz` (parked ones once a second).
    npcs: usize,
    traffic: usize,
    parked: usize,
    npc_hz: u16,
    /// --churn: CONTROLS (10 Hz) and MOTION nodes that change as they do in play, for players and the shared.
    churn: bool,
    /// --no-grid: the server scans every entity for every player (the spatial grid off).
    no_grid: bool,
}

impl Default for Opts {
    fn default() -> Self {
        Opts {
            profiles: PROFILES.to_vec(),
            players: 8,
            secs: 60,
            seed: 1,
            delay: None,
            delay_min: 120.0,
            delay_max: 400.0,
            delay_pct: 0.9,
            delay_margin: 10.0,
            tick: 20,
            pose_hz: 30,
            fps: (45.0, 90.0),
            instant: true,
            csv: false,
            net_batch: false,
            rto: false,
            fast_retransmit: false,
            quant: false,
            budget_kbps: 0,
            hermite: false,
            extrap_ms: 250,
            blend_back_ms: 0.0,
            max_dgram: vimp_proto::SNAPSHOT_MAX_BYTES,
            session_token: false,
            npcs: 0,
            traffic: 0,
            parked: 0,
            npc_hz: 10,
            churn: false,
            no_grid: false,
        }
    }
}

fn parse_args() -> Result<Opts, String> {
    let mut o = Opts::default();
    let mut a = std::env::args().skip(1);
    while let Some(k) = a.next() {
        let mut v = || a.next().ok_or(format!("{k} needs a value"));
        match k.as_str() {
            "--profile" => {
                let p = v()?;
                o.profiles = if p == "all" { PROFILES.to_vec() } else { vec![net::profile(&p).ok_or(format!("no profile {p}"))?] };
            }
            "--players" => o.players = v()?.parse().map_err(|_| "--players N")?,
            "--secs" => o.secs = v()?.parse().map_err(|_| "--secs S")?,
            "--seed" => o.seed = v()?.parse().map_err(|_| "--seed K")?,
            "--delay" => {
                let d = v()?;
                o.delay = if d == "adaptive" { None } else { Some(d.parse().map_err(|_| "--delay adaptive|<ms>")?) };
            }
            "--delay-min" => o.delay_min = v()?.parse().map_err(|_| "--delay-min MS")?,
            "--delay-max" => o.delay_max = v()?.parse().map_err(|_| "--delay-max MS")?,
            "--delay-pct" => o.delay_pct = v()?.parse().map_err(|_| "--delay-pct 0..1")?,
            "--delay-margin" => o.delay_margin = v()?.parse().map_err(|_| "--delay-margin MS")?,
            "--tick" => o.tick = v()?.parse().map_err(|_| "--tick HZ")?,
            "--pose-hz" => o.pose_hz = v()?.parse().map_err(|_| "--pose-hz HZ")?,
            "--fps" => {
                let f = v()?;
                let (lo, hi) = f.split_once('-').unwrap_or((&f, &f));
                o.fps = (lo.parse().map_err(|_| "--fps LO-HI")?, hi.parse().map_err(|_| "--fps LO-HI")?);
            }
            "--relay" => o.instant = v()? == "instant",
            "--csv" => o.csv = true,
            // What the server and a current game now run: N1 + N2 + N3 + N5 (512 kbps) + N7 + N9 + N12.
            "--phase0" => {
                o.net_batch = true;
                o.rto = true;
                o.fast_retransmit = true;
                o.quant = true;
                o.budget_kbps = 512;
                o.session_token = true;
                o.hermite = true;
                o.delay_max = 700.0;
            }
            "--net-batch" => o.net_batch = true,
            "--rto" => o.rto = true,
            "--fast-retransmit" => o.fast_retransmit = true,
            "--pose" => match v()?.as_str() {
                "full" => {
                    o.quant = false;
                }
                "quant" => {
                    o.quant = true;
                }
                _ => return Err("--pose full|quant".into()),
            },
            "--budget-kbps" => o.budget_kbps = v()?.parse().map_err(|_| "--budget-kbps N")?,
            "--hermite" => o.hermite = true,
            "--extrap-ms" => o.extrap_ms = v()?.parse().map_err(|_| "--extrap-ms MS")?,
            "--blend-back-ms" => o.blend_back_ms = v()?.parse().map_err(|_| "--blend-back-ms MS")?,
            "--max-dgram" => o.max_dgram = v()?.parse().map_err(|_| "--max-dgram BYTES")?,
            "--session-token" => o.session_token = true,
            "--npcs" => o.npcs = v()?.parse().map_err(|_| "--npcs N")?,
            "--traffic" => o.traffic = v()?.parse().map_err(|_| "--traffic N")?,
            "--parked" => o.parked = v()?.parse().map_err(|_| "--parked N")?,
            "--npc-hz" => o.npc_hz = v()?.parse().map_err(|_| "--npc-hz HZ")?,
            "--churn" => o.churn = true,
            "--no-grid" => o.no_grid = true,
            "-h" | "--help" => return Err(String::new()),
            _ => return Err(format!("unknown {k}")),
        }
    }
    if o.players < 2 || o.players > 250 {
        return Err("--players 2..250".into());
    }
    Ok(o)
}

fn addr(node: usize) -> SocketAddr {
    SocketAddr::from(([127, 0, 0, 1], 10_000 + node as u16))
}

/// What a sender puts in an event's data: the bench's own time, to time its delivery.
fn stamp(now: u64) -> Vec<u8> {
    let mut d = now.to_le_bytes().to_vec();
    d.extend_from_slice(&[0; 4]);
    d
}

fn outfit_part(part: u8, seed: u32) -> Vec<u8> {
    // u8 format, u8 parts, u8 items, u8 0, u32 fold, then 24 pairs of u32: a full 200-byte node.
    let mut d = vec![1, 3, 72, part];
    d.extend_from_slice(&seed.to_le_bytes());
    for i in 0..24u32 {
        d.extend_from_slice(&(seed ^ (i * 7919)).to_le_bytes());
        d.extend_from_slice(&i.to_le_bytes());
    }
    d
}

#[derive(Debug, Clone, Copy, PartialEq)]
enum Motion {
    Rec,
    Run,
    Car,
    Fast,
}

fn motion(i: usize) -> Motion {
    [Motion::Rec, Motion::Run, Motion::Car, Motion::Fast][i % 4]
}

fn pose(x: f64, y: f64, vx: f64, vy: f64, flags: u8) -> Pose {
    // Heading in degrees, 0 = +y, counter-clockwise (the game's).
    let heading = ((-vx).atan2(vy).to_degrees() as f32).rem_euclid(360.0);
    Pose { pos: [x as f32, y as f32, 0.0], heading, vel: [vx as f32, vy as f32, 0.0], flags, ..Pose::default() }
}

struct Player {
    cl: Client,
    up: Link,
    down: Link,
    /// Offset into the recording (ms) and place (m).
    t_off: u64,
    shift: [f32; 3],
    /// Its game's frames: the next one, and when it last sent a pose.
    next_frame: u64,
    frame_ms: f64,
    /// When its next pose goes (ms), as client/vimp.cpp's g_nextPose: every 1000 / pose_hz on average.
    next_pose: f64,
    skew: u64,
    shooter: bool,
    joined_at: Option<u64>,
    /// Drawn: one playback per remote it sees.
    views: BTreeMap<u16, Playback>,
    /// The people and cars it shares, and when its next CONTROLS goes (ms).
    owned: Vec<Owned>,
    next_churn: f64,
}

#[derive(Debug, Clone, Copy, PartialEq)]
enum Shared {
    Ped,
    Traffic,
    Parked,
}

/// An entity a player shares with the others: where it goes about, and its own clock for poses.
struct Owned {
    local: u16,
    what: Shared,
    centre: [f64; 2],
    r: f64,
    phase: f64,
    /// Metres a second along its circle.
    speed: f64,
    next_pose: f64,
}

impl Owned {
    fn kind(&self) -> u8 {
        if self.what == Shared::Ped { vimp_proto::ENTITY_PED } else { vimp_proto::ENTITY_VEHICLE }
    }

    /// Where it is at `t` ms: a ped walks a small circle, a car a big one, a parked car stands.
    fn at(&self, t: u64) -> Pose {
        if self.what == Shared::Parked {
            return Pose { pos: [self.centre[0] as f32, self.centre[1] as f32, 0.0], heading: self.phase.to_degrees() as f32 % 360.0, ..Pose::default() };
        }
        let w = self.speed / self.r;
        let a = self.phase + w * t as f64 / 1000.0;
        let (x, y) = (self.centre[0] + self.r * a.cos(), self.centre[1] + self.r * a.sin());
        pose(x, y, -self.speed * a.sin(), self.speed * a.cos(), 0)
    }
}

struct Run {
    core: Core,
    pl: Vec<Player>,
    flight: Vec<(u64, u64, usize, bool, Vec<u8>)>, // (arrives, order, client, to_server, bytes)
    order: u64,
    now: u64,
    rows: Vec<(u64, Pose)>,
    rec_len: u64,
    rng: Rng,
    opts: Opts,
    stats: Stats,
    server_us: u128,
    measuring: bool,
    /// Player id -> index in `pl`.
    by_id: BTreeMap<u16, usize>,
}

impl Run {
    fn new(opts: &Opts, prof: Profile) -> Run {
        let (mut rows, _) = rec::parse(REC);
        // The recording around the origin, where the other paths are.
        let o = rows[0].1.pos;
        for (_, p) in &mut rows {
            for k in 0..3 {
                p.pos[k] -= o[k];
            }
        }
        let rec_len = rows.last().map(|r| r.0).unwrap_or(1).max(1);
        let cfg = Config {
            tick_hz: opts.tick,
            relay_instant: opts.instant,
            max: opts.players.max(2) + 1,
            net_budget_kbps: opts.budget_kbps,
            max_dgram_bytes: opts.max_dgram,
            ..Config::default()
        };
        let mut rng = Rng::new(opts.seed * 7919 + 1);
        let mut pl = Vec::new();
        for i in 0..opts.players + 1 {
            let ang = rng.f() * std::f64::consts::TAU;
            let r = 5.0 + rng.f() * 60.0;
            let mut cl = Client::new(&format!("P{i}"));
            cl.set_rto(opts.rto, opts.fast_retransmit);
            cl.max_dgram = opts.max_dgram;
            pl.push(Player {
                cl,
                up: Link::new(prof, true, opts.seed * 1000 + i as u64 * 2 + 1),
                down: Link::new(prof, false, opts.seed * 1000 + i as u64 * 2 + 2),
                t_off: (rng.next_u64() % rec_len),
                shift: [(ang.cos() * r) as f32, (ang.sin() * r) as f32, 0.0],
                next_frame: rng.next_u64() % 17,
                // 45 to 90 fps by default, as games run.
                frame_ms: 1000.0 / (opts.fps.0 + rng.f() * (opts.fps.1 - opts.fps.0)),
                next_pose: 0.0,
                skew: 1_000_000 * (i as u64 + 1) + 37,
                shooter: i % 4 == 0,
                joined_at: None,
                views: BTreeMap::new(),
                owned: Vec::new(),
                next_churn: 0.0,
            });
        }
        // The shared: dealt out to the players in turn (never to the late joiner), all around the middle.
        let mut local = 1000u16;
        for (what, count) in [(Shared::Ped, opts.npcs), (Shared::Traffic, opts.traffic), (Shared::Parked, opts.parked)] {
            for k in 0..count {
                let owner = k % opts.players;
                if pl[owner].owned.len() >= vimp_server::MAX_NPC_CLAIMS {
                    continue;
                }
                let (r, speed) = match what {
                    Shared::Ped => (3.0 + rng.f() * 12.0, 1.4),
                    Shared::Traffic => (60.0 + rng.f() * 90.0, 8.0 + rng.f() * 10.0),
                    Shared::Parked => (0.0, 0.0),
                };
                let ang = rng.f() * std::f64::consts::TAU;
                let d = 10.0 + rng.f() * 140.0;
                local += 1;
                pl[owner].owned.push(Owned {
                    local,
                    what,
                    centre: [ang.cos() * d, ang.sin() * d],
                    r,
                    phase: rng.f() * std::f64::consts::TAU,
                    speed,
                    next_pose: rng.f() * 100.0,
                });
            }
        }
        let mut core = Core::new(cfg);
        if opts.no_grid {
            core.grid_min = usize::MAX;
        }
        Run {
            core,
            pl,
            flight: Vec::new(),
            order: 0,
            now: 0,
            rows,
            rec_len,
            rng,
            opts: opts.clone(),
            stats: Stats::default(),
            server_us: 0,
            measuring: false,
            by_id: BTreeMap::new(),
        }
    }

    /// Where player `i` really is at bench time `t`: a quarter replay the recording (mostly on foot, standing and
    /// walking), a quarter run in a circle at 6 m/s, a quarter drive a figure of eight in town (up to ~33 m/s) and a
    /// quarter a wide one at highway speed (up to ~55 m/s).
    fn truth(&self, i: usize, t: u64) -> Pose {
        let pl = &self.pl[i];
        let mut p = match motion(i) {
            Motion::Rec => {
                // Forward, then back the same way: no jump where the recording would start over.
                let tt = (t + pl.t_off) % (2 * self.rec_len);
                if tt < self.rec_len {
                    rec::at(&self.rows, tt)
                } else {
                    let mut p = rec::at(&self.rows, 2 * self.rec_len - tt);
                    p.vel = [-p.vel[0], -p.vel[1], -p.vel[2]];
                    p
                }
            }
            Motion::Run => {
                let (r, v) = (25.0f64, 6.0f64);
                let a = (t + pl.t_off) as f64 / 1000.0 * v / r;
                let (x, y) = (r * a.cos(), r * a.sin());
                let (vx, vy) = (-v * a.sin(), v * a.cos());
                pose(x, y, vx, vy, 0)
            }
            Motion::Car | Motion::Fast => {
                let (ax, ay, w) = if motion(i) == Motion::Car { (150.0, 80.0, 0.15) } else { (250.0, 120.0, 0.2) };
                let s = (t + pl.t_off) as f64 / 1000.0 * w;
                let (x, y) = (ax * s.sin(), ay * (2.0 * s).sin());
                let (vx, vy) = (ax * w * s.cos(), ay * 2.0 * w * (2.0 * s).cos());
                pose(x, y, vx, vy, 1 << 5)
            }
        };
        for k in 0..3 {
            p.pos[k] += pl.shift[k];
        }
        p
    }

    fn send(&mut self, i: usize, to_server: bool, b: Vec<u8>) {
        let link = if to_server { &mut self.pl[i].up } else { &mut self.pl[i].down };
        let len = b.len();
        for at in link.send(self.now, len) {
            self.order += 1;
            self.flight.push((at, self.order, i, to_server, b.clone()));
        }
        if self.measuring {
            let s = &mut self.stats;
            if to_server {
                s.up_bytes[i] += (len + net::OVERHEAD) as u64;
                s.up_dgrams[i] += 1;
            } else {
                s.down_bytes[i] += (len + net::OVERHEAD) as u64;
                s.down_dgrams[i] += 1;
            }
        }
    }

    /// One millisecond.
    fn step(&mut self, active: usize) {
        let now = self.now;
        // Arrivals, in the order they come.
        let mut due: Vec<_> = Vec::new();
        self.flight.retain(|f| {
            if f.0 <= now {
                due.push(f.clone());
                false
            } else {
                true
            }
        });
        due.sort_by_key(|f| (f.0, f.1));
        let t0 = Instant::now();
        for (_, _, i, to_server, b) in due {
            if to_server {
                self.core.on_datagram(addr(i + 1), &b, now);
            } else if i < active {
                let l = now + self.pl[i].skew;
                self.pl[i].cl.on_datagram(&b, l);
            }
        }
        self.core.poll(now);
        // The tick on the exact rate (128 Hz: 7 or 8 ms), as the server's loop does it in microseconds.
        let hz = self.opts.tick.max(1) as u64;
        if now == 0 || now * hz / 1000 != (now - 1) * hz / 1000 {
            self.core.step(now);
        }
        let out = self.core.take_out();
        if self.measuring {
            self.server_us += t0.elapsed().as_micros();
        }
        for (a, b) in out {
            let i = (a.port() - 10_000) as usize - 1;
            self.send(i, false, b);
        }
        for i in 0..active {
            if now < self.pl[i].next_frame {
                continue;
            }
            let jitter = (self.rng.f() - 0.5) * 4.0;
            self.pl[i].next_frame = now + (self.pl[i].frame_ms + jitter).max(5.0) as u64;
            self.frame(i);
        }
        self.now += 1;
    }

    /// One game frame of player `i`: send its pose when due (pose_hz), shots, node changes; draw the others.
    fn frame(&mut self, i: usize) {
        let now = self.now;
        let l = now + self.pl[i].skew;
        if let Some(id) = self.pl[i].cl.id {
            if self.pl[i].joined_at.is_none() {
                self.pl[i].joined_at = Some(now);
                self.by_id.insert(id, i);
                let owned: Vec<(u16, u8)> = self.pl[i].owned.iter().map(|o| (o.local, o.kind())).collect();
                let c = &mut self.pl[i].cl;
                let mut net_flags = 0u8;
                if self.opts.net_batch {
                    net_flags |= blob::NET_BATCH;
                }
                if self.opts.quant {
                    net_flags |= blob::NET_QUANT;
                }
                if self.opts.session_token {
                    net_flags |= blob::NET_TOKEN;
                }
                if net_flags != 0 {
                    c.hello_net(net_flags);
                }
                c.set_node(id, NODE_APPEARANCE, appearance(0xFBF1_DAE4_1545_B75D, i as u64));
                for part in 0..3u8 {
                    c.set_node(id, NODE_OUTFIT + part, outfit_part(part, i as u32 * 31 + part as u32));
                }
                c.set_node(id, NODE_WEAPON, vec![0; 9]);
                c.set_node(id, NODE_HEALTH, vec![200, 0, 0]);
                for o in &owned {
                    c.claim(o.0, o.1);
                }
            }
            self.shared_frame(i, l);
            if now as f64 >= self.pl[i].next_pose {
                // As vimp.asi: on average every `every` ms whatever the frame rate, at most one a frame.
                let every = 1000.0 / self.opts.pose_hz.clamp(10, vimp_proto::MAX_POSE_HZ) as f64;
                self.pl[i].next_pose = (self.pl[i].next_pose + every).max(now as f64 + every / 2.0);
                let p = self.truth(i, now);
                self.pl[i].cl.send_move(id, p, l);
                if self.pl[i].shooter && self.rng.chance(0.15) {
                    self.pl[i].cl.event(id, EVENT_JUMP, stamp(now), l);
                }
                if self.rng.chance(0.01) {
                    let w = (self.rng.next_u64() % 8).to_le_bytes();
                    let mut d = w.to_vec();
                    d.push(0);
                    self.pl[i].cl.set_node(id, NODE_WEAPON, d);
                }
            }
        }
        for b in self.pl[i].cl.tick(l) {
            self.send(i, true, b);
        }
        self.draw(i);
    }

    /// What player `i` sends for what it shares, and (with --churn) its own CONTROLS and MOTION changing as in play.
    fn shared_frame(&mut self, i: usize, l: u64) {
        let now = self.now;
        let Some(id) = self.pl[i].cl.id else { return };
        let every = 1000.0 / self.opts.npc_hz.clamp(1, vimp_proto::MAX_POSE_HZ) as f64;
        let churn = self.opts.churn;
        let mut churn_tick = false;
        if churn && now as f64 >= self.pl[i].next_churn {
            self.pl[i].next_churn = (self.pl[i].next_churn + 100.0).max(now as f64 + 50.0);
            churn_tick = true;
        }
        let t = now as f64 / 1000.0;
        if churn_tick {
            // A player: the stick wobbles at 10 Hz, its state changes now and then (walk, run, sprint, stand).
            let c = &mut self.pl[i].cl;
            let ph = t + i as f64;
            c.set_node(id, vimp_proto::NODE_CONTROLS, vimp_proto::controls((ph * 1.7).sin() as f32, (0.6 + 0.4 * (ph * 0.9).sin()) as f32, 0.0, 0.0));
            let state = match motion(i) {
                Motion::Car | Motion::Fast => vimp_proto::MOTION_VEHICLE,
                _ => [vimp_proto::MOTION_WALK, vimp_proto::MOTION_RUN, vimp_proto::MOTION_SPRINT, vimp_proto::MOTION_IDLE][((t / 2.5) as usize + i) % 4],
            };
            c.set_node(id, vimp_proto::NODE_MOTION, vimp_proto::motion(state, 0, 0, -1));
        }
        for k in 0..self.pl[i].owned.len() {
            let (local, what, at, due) = {
                let o = &self.pl[i].owned[k];
                (o.local, o.what, o.at(now), now as f64 >= o.next_pose)
            };
            let Some(&net) = self.pl[i].cl.mine.get(&local) else { continue };
            let o_every = if what == Shared::Parked { 1000.0 } else { every };
            if due {
                self.pl[i].owned[k].next_pose = (self.pl[i].owned[k].next_pose + o_every).max(now as f64 + o_every / 2.0);
                self.pl[i].cl.send_move(net, at, l);
                if what == Shared::Parked {
                    // (a node that has not changed is not sent again)
                    self.pl[i].cl.set_node(net, vimp_proto::NODE_TRAFFIC, vimp_proto::traffic_meta(2, 0));
                }
            }
            if churn_tick && what != Shared::Parked {
                let ph = t + local as f64;
                let c = &mut self.pl[i].cl;
                match what {
                    Shared::Traffic => {
                        c.set_node(net, vimp_proto::NODE_CONTROLS, vimp_proto::controls((ph * 1.3).sin() as f32 * 0.3, 0.5 + 0.5 * (ph * 0.4).sin() as f32, 0.0, 0.0));
                        c.set_node(net, vimp_proto::NODE_MOTION, vimp_proto::motion(vimp_proto::MOTION_VEHICLE, 0, 0, -1));
                    }
                    _ => {
                        c.set_node(net, vimp_proto::NODE_CONTROLS, vimp_proto::controls((ph * 0.8).sin() as f32 * 0.5, 0.3, 0.0, 0.0));
                        let state = if (t / 4.0 + local as f64 * 0.37).fract() < 0.3 { vimp_proto::MOTION_IDLE } else { vimp_proto::MOTION_WALK };
                        c.set_node(net, vimp_proto::NODE_MOTION, vimp_proto::motion(state, 0, 0, -1));
                    }
                }
            }
        }
    }

    fn draw(&mut self, i: usize) {
        let now = self.now;
        let l = now + self.pl[i].skew;
        let Some(st) = self.pl[i].cl.server_now(l) else { return };
        // Shots that came since the last frame.
        let evs = std::mem::take(&mut self.pl[i].cl.events);
        for (_, _, kind, data) in &evs {
            if *kind == EVENT_JUMP && data.len() == 12 && self.measuring {
                let sent = u64::from_le_bytes(data[..8].try_into().unwrap());
                self.stats.event_ms.push((now - sent) as f32);
            }
        }
        let play_cfg = PlayCfg {
            fixed: self.opts.delay,
            min_ms: self.opts.delay_min,
            max_ms: self.opts.delay_max,
            margin_ms: self.opts.delay_margin,
            pct: self.opts.delay_pct,
            blend_back_ms: self.opts.blend_back_ms,
            ..PlayCfg::default()
        };
        let hermite = self.opts.hermite;
        let extrap_ms = self.opts.extrap_ms;
        let measuring = self.measuring;
        let mut views = std::mem::take(&mut self.pl[i].views);
        // A remote that left (out of range) starts over when it comes back, as its copy does in the game.
        views.retain(|net, _| self.pl[i].cl.remotes.contains_key(net));
        let ids: Vec<u16> = self.pl[i].cl.remotes.keys().copied().collect();
        for net in ids {
            let Some(&who) = self.by_id.get(&net) else { continue };
            if who == i {
                continue;
            }
            let view = views.entry(net).or_insert_with(|| Playback::new(play_cfg, now));
            let rm = self.pl[i].cl.remotes.get_mut(&net).unwrap();
            rm.timeline.hermite = hermite;
            rm.timeline.max_extrapolate_ms = extrap_ms;
            let Some((pose, delay_ms, past_newest)) = view.frame(&rm.timeline, st, now) else { continue };
            // Its first 500 ms are the copy being made (counted apart: `appear`), not the network's steady state.
            if !measuring || now < view.born + 500 {
                continue;
            }
            let t_show = (st as i64 - delay_ms.round() as i64).max(0) as u64;
            let truth = self.truth(who, t_show);
            let now_truth = self.truth(who, now);
            let err = pose.dist2(&truth).sqrt();
            let s = &mut self.stats;
            s.err.push(err);
            if matches!(motion(who), Motion::Car | Motion::Fast) {
                s.err_car.push(err);
            } else {
                s.err_foot.push(err);
            }
            s.delay.push(delay_ms);
            s.lag_m.push(pose.dist2(&now_truth).sqrt());
            if past_newest {
                s.past_newest += 1;
            }
            s.frames += 1;
            if let Some(prev) = view.prev_drawn.replace(pose) {
                let prev_truth = view.prev_truth.unwrap_or(truth);
                let drawn_step = prev.dist2(&pose).sqrt();
                let true_step = prev_truth.dist2(&truth).sqrt();
                if (drawn_step - true_step).abs() > 0.5 {
                    s.jumps += 1;
                }
            }
            view.prev_truth = Some(truth);
        }
        self.pl[i].views = views;
    }
}

fn pct(v: &mut [f32], q: f64) -> f32 {
    if v.is_empty() {
        return f32::NAN;
    }
    v.sort_by(f32::total_cmp);
    v[((v.len() - 1) as f64 * q).round() as usize]
}

fn mean(v: &[f32]) -> f32 {
    if v.is_empty() {
        return f32::NAN;
    }
    v.iter().sum::<f32>() / v.len() as f32
}

struct Outcome {
    profile: &'static str,
    players: usize,
    err_p50: f32,
    err_p95: f32,
    foot_p95: f32,
    car_p95: f32,
    err_max: f32,
    lag_p50: f32,
    delay_mean: f32,
    past_pct: f32,
    jumps_per_min: f32,
    ev_p50: f32,
    ev_p99: f32,
    join_ms: f32,
    up_kbps: f32,
    down_kbps: f32,
    down_kbps_max: f32,
    up_dps: f32,
    down_dps: f32,
    server_ms_per_s: f32,
}

fn run(opts: &Opts, prof: Profile) -> Outcome {
    let n = opts.players;
    let mut r = Run::new(opts, prof);
    r.stats = Stats::new(n + 1);
    // Everyone in (one at a time, as people join), then 5 s to settle.
    for i in 0..n {
        let t_end = r.now + 20_000;
        while r.pl[i].cl.id.is_none() && r.now < t_end {
            r.step(i + 1);
        }
    }
    for _ in 0..5000 {
        r.step(n);
    }
    // Measure.
    r.measuring = true;
    let start = r.now;
    for _ in 0..opts.secs * 1000 {
        r.step(n);
    }
    let secs = (r.now - start) as f32 / 1000.0;
    r.measuring = false;
    // A late joiner: how long until it holds every other player's name, look and outfit.
    let late = n;
    let join_start = r.now;
    let mut join_ms = f32::NAN;
    let need = [NODE_IDENTITY, NODE_APPEARANCE, NODE_OUTFIT, NODE_OUTFIT + 1, NODE_OUTFIT + 2];
    while r.now < join_start + 30_000 {
        r.step(n + 1);
        // Every player within 250 m of it (well inside the 300 m range, so range churn does not count).
        let me = r.truth(late, r.now);
        let near: Vec<u16> = r.by_id.iter().filter(|(_, &j)| j != late && r.truth(j, r.now).dist2(&me) < 250.0 * 250.0).map(|(&id, _)| id).collect();
        let c = &r.pl[late].cl;
        let full = c.id.is_some() && near.iter().all(|id| c.remotes.get(id).is_some_and(|rm| need.iter().all(|k| rm.nodes.contains_key(k))));
        if std::env::var("NETBENCH_DEBUG").is_ok() && !full && r.now.is_multiple_of(5000) {
            let missing: Vec<String> = near
                .iter()
                .filter_map(|&id| {
                    let have: Vec<u8> = c.remotes.get(&id).map(|rm| rm.nodes.keys().copied().collect()).unwrap_or_default();
                    (!need.iter().all(|k| have.contains(k))).then(|| format!("{id}:{have:?}"))
                })
                .collect();
            eprintln!("join +{} ms: missing {}", r.now - join_start, missing.join(" "));
        }
        if full {
            join_ms = (r.now - join_start) as f32;
            break;
        }
    }
    if r.core.flood.moves_dropped + r.core.flood.nodes_dropped > 0 {
        eprintln!("netbench: the anti-flood limits dropped {} MOVE and {} NODE", r.core.flood.moves_dropped, r.core.flood.nodes_dropped);
    }
    let s = &mut r.stats;
    let per = |v: &[u64]| v[..n].iter().map(|b| *b as f32 * 8.0 / 1000.0 / secs).collect::<Vec<f32>>();
    let up = per(&s.up_bytes);
    let down = per(&s.down_bytes);
    let up_d: Vec<f32> = s.up_dgrams[..n].iter().map(|d| *d as f32 / secs).collect();
    let down_d: Vec<f32> = s.down_dgrams[..n].iter().map(|d| *d as f32 / secs).collect();
    let frames = s.frames.max(1) as f32;
    Outcome {
        profile: prof.name,
        players: n,
        err_p50: pct(&mut s.err, 0.5),
        err_p95: pct(&mut s.err, 0.95),
        foot_p95: pct(&mut s.err_foot, 0.95),
        car_p95: pct(&mut s.err_car, 0.95),
        err_max: pct(&mut s.err, 1.0),
        lag_p50: pct(&mut s.lag_m, 0.5),
        delay_mean: mean(&s.delay),
        past_pct: s.past_newest as f32 * 100.0 / frames,
        jumps_per_min: s.jumps as f32 / (n as f32 * (n as f32 - 1.0)).max(1.0) / secs * 60.0,
        ev_p50: pct(&mut s.event_ms, 0.5),
        ev_p99: pct(&mut s.event_ms, 0.99),
        join_ms,
        up_kbps: mean(&up),
        down_kbps: mean(&down),
        down_kbps_max: down.iter().copied().fold(0.0, f32::max),
        up_dps: mean(&up_d),
        down_dps: mean(&down_d),
        server_ms_per_s: r.server_us as f32 / 1000.0 / secs,
    }
}

fn main() {
    let opts = match parse_args() {
        Ok(o) => o,
        Err(e) => {
            if !e.is_empty() {
                eprintln!("{e}");
            }
            eprintln!(
                "vimp-netbench [--profile lan|good|normal|bad|awful|all] [--players N] [--secs S] [--seed K] \
                 [--delay adaptive|<ms>] [--tick HZ] [--pose-hz HZ] [--fps LO-HI] [--relay instant|tick] [--csv] [--phase0] \
                 [--npcs N] [--traffic N] [--parked N] [--npc-hz HZ] [--churn]"
            );
            std::process::exit(2);
        }
    };
    let delay = opts.delay.map(|d| format!("{d} ms")).unwrap_or("adaptive".into());
    let relay = if opts.instant { "instant" } else { "tick" };
    let head = [
        "profile", "players", "err_p50_m", "err_p95_m", "foot_p95_m", "car_p95_m", "err_max_m", "lag_p50_m", "delay_ms", "past_newest_%", "jumps_min",
        "event_p50_ms", "event_p99_ms", "join_ms", "up_kbps", "down_kbps", "down_kbps_max", "up_dgram_s", "down_dgram_s",
        "server_ms_s",
    ];
    if opts.csv {
        println!("{}", head.join(","));
    } else {
        println!(
            "vimp-netbench: {} players, {} s measured, seed {}, delay {delay}, tick {} Hz, relay {relay}, {} people, {} cars, {} parked{}\n",
            opts.players, opts.secs, opts.seed, opts.tick, opts.npcs, opts.traffic, opts.parked, if opts.churn { ", node churn" } else { "" }
        );
        println!("| {} |", head.join(" | "));
        println!("|{}", " --- |".repeat(head.len()));
    }
    for p in &opts.profiles {
        let r = run(&opts, *p);
        let cells = [
            r.profile.to_string(),
            r.players.to_string(),
            format!("{:.3}", r.err_p50),
            format!("{:.3}", r.err_p95),
            format!("{:.3}", r.foot_p95),
            format!("{:.3}", r.car_p95),
            format!("{:.2}", r.err_max),
            format!("{:.2}", r.lag_p50),
            format!("{:.0}", r.delay_mean),
            format!("{:.1}", r.past_pct),
            format!("{:.2}", r.jumps_per_min),
            format!("{:.0}", r.ev_p50),
            format!("{:.0}", r.ev_p99),
            format!("{:.0}", r.join_ms),
            format!("{:.0}", r.up_kbps),
            format!("{:.0}", r.down_kbps),
            format!("{:.0}", r.down_kbps_max),
            format!("{:.0}", r.up_dps),
            format!("{:.0}", r.down_dps),
            format!("{:.1}", r.server_ms_per_s),
        ];
        if opts.csv {
            println!("{}", cells.join(","));
        } else {
            println!("| {} |", cells.join(" | "));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn opts(players: usize, secs: u64) -> Opts {
        Opts { profiles: Vec::new(), players, secs, ..Opts::default() }
    }

    #[test]
    fn phase0_combined_options_improve_bad_network() {
        let mut base = opts(6, 8);
        base.seed = 2;
        let r_base = run(&base, net::profile("bad").unwrap());

        let mut opt = opts(6, 8);
        opt.seed = 2;
        opt.net_batch = true;
        opt.rto = true;
        opt.fast_retransmit = true;
        opt.quant = true;
        opt.hermite = true;
        opt.blend_back_ms = 120.0;
        opt.delay_max = 650.0;
        opt.session_token = true;
        let r_opt = run(&opt, net::profile("bad").unwrap());

        assert!(r_opt.down_kbps < r_base.down_kbps, "quant+batch should cut down_kbps: {} vs {}", r_opt.down_kbps, r_base.down_kbps);
        assert!(r_opt.join_ms <= r_base.join_ms + 300.0, "join {} vs {}", r_opt.join_ms, r_base.join_ms);
    }

    #[test]
    fn people_cars_and_node_churn_cost_bandwidth_and_the_players_are_still_drawn_right() {
        let r0 = run(&opts(4, 5), net::profile("lan").unwrap());
        let mut o = opts(4, 5);
        o.npcs = 6;
        o.traffic = 3;
        o.parked = 6;
        o.churn = true;
        let r = run(&o, net::profile("lan").unwrap());
        assert!(r.down_kbps > r0.down_kbps * 1.5, "shared entities and node churn reach the others: {} vs {}", r.down_kbps, r0.down_kbps);
        assert!(r.up_kbps > r0.up_kbps, "{} vs {}", r.up_kbps, r0.up_kbps);
        assert!(r.err_p95 < 0.05 && r.jumps_per_min == 0.0, "err p95 {} jumps {}", r.err_p95, r.jumps_per_min);
        assert!(r.join_ms.is_finite());
    }

    #[test]
    fn a_lan_run_draws_everyone_where_they_were() {
        let r = run(&opts(4, 5), net::profile("lan").unwrap());
        assert!(r.err_p95 < 0.05, "err p95 {}", r.err_p95);
        assert!(r.past_pct < 1.0 && r.jumps_per_min == 0.0, "past {} jumps {}", r.past_pct, r.jumps_per_min);
        assert!(r.join_ms.is_finite() && r.join_ms < 500.0, "join {}", r.join_ms);
        assert!(r.ev_p99 < 60.0, "events p99 {}", r.ev_p99);
    }

    #[test]
    fn the_same_seed_gives_the_same_run() {
        let a = run(&opts(4, 3), net::profile("bad").unwrap());
        let b = run(&opts(4, 3), net::profile("bad").unwrap());
        assert_eq!((a.err_p95, a.ev_p99, a.join_ms.to_bits()), (b.err_p95, b.ev_p99, b.join_ms.to_bits()));
    }
}
