//! The network between the server and each client: one link each way per client, with delay, jitter (datagrams
//! overtake each other), loss with bursts, duplicates and a bandwidth cap with a queue. Seeded, so a run repeats.

use vimp_proto::sim::Rng;

/// IP and UDP headers: what a datagram costs on the line besides its bytes.
pub const OVERHEAD: usize = 28;

/// How bad a link is.
#[derive(Debug, Clone, Copy)]
pub struct Profile {
    pub name: &'static str,
    /// One way.
    pub delay_ms: u64,
    /// Up to this much more, at random.
    pub jitter_ms: u64,
    /// Lost outside a burst.
    pub loss: f64,
    pub duplicate: f64,
    /// A burst (everything lost) starts on average once in this many seconds (0: never) and lasts `burst_ms`.
    pub burst_every_s: f64,
    pub burst_ms: u64,
    /// Client upload and download caps, kbit/s (0: none). A datagram that would wait over 500 ms is dropped.
    pub up_kbps: u64,
    pub down_kbps: u64,
}

pub const PROFILES: [Profile; 5] = [
    Profile { name: "lan", delay_ms: 1, jitter_ms: 0, loss: 0.0, duplicate: 0.0, burst_every_s: 0.0, burst_ms: 0, up_kbps: 0, down_kbps: 0 },
    Profile { name: "good", delay_ms: 30, jitter_ms: 5, loss: 0.005, duplicate: 0.0, burst_every_s: 0.0, burst_ms: 0, up_kbps: 0, down_kbps: 0 },
    Profile { name: "normal", delay_ms: 60, jitter_ms: 20, loss: 0.02, duplicate: 0.0, burst_every_s: 0.0, burst_ms: 0, up_kbps: 0, down_kbps: 0 },
    Profile { name: "bad", delay_ms: 120, jitter_ms: 50, loss: 0.05, duplicate: 0.0, burst_every_s: 20.0, burst_ms: 300, up_kbps: 0, down_kbps: 0 },
    Profile {
        name: "awful",
        delay_ms: 200,
        jitter_ms: 80,
        loss: 0.15,
        duplicate: 0.01,
        burst_every_s: 10.0,
        burst_ms: 500,
        up_kbps: 1000,
        down_kbps: 4000,
    },
];

pub fn profile(name: &str) -> Option<Profile> {
    PROFILES.iter().copied().find(|p| p.name == name)
}

/// One direction of one client's line.
#[derive(Debug)]
pub struct Link {
    p: Profile,
    cap_kbps: u64,
    rng: Rng,
    busy_until: f64,
    burst_until: u64,
    next_burst: u64,
    pub sent: u64,
    pub bytes: u64,
    pub lost: u64,
}

impl Link {
    pub fn new(p: Profile, up: bool, seed: u64) -> Link {
        let mut rng = Rng::new(seed);
        let next_burst = next_burst(&p, &mut rng, 0);
        Link { p, cap_kbps: if up { p.up_kbps } else { p.down_kbps }, rng, busy_until: 0.0, burst_until: 0, next_burst, sent: 0, bytes: 0, lost: 0 }
    }

    /// When a datagram sent at `now` arrives (none: lost), and how many copies.
    pub fn send(&mut self, now: u64, len: usize) -> Vec<u64> {
        self.sent += 1;
        self.bytes += (len + OVERHEAD) as u64;
        if now >= self.next_burst {
            self.burst_until = now + self.p.burst_ms;
            self.next_burst = next_burst(&self.p, &mut self.rng, now);
        }
        // The line: a datagram goes out after the ones before it.
        let mut leave = now as f64;
        if self.cap_kbps > 0 {
            let start = self.busy_until.max(now as f64);
            if start - now as f64 > 500.0 {
                self.lost += 1;
                return Vec::new();
            }
            leave = start + ((len + OVERHEAD) * 8) as f64 / self.cap_kbps as f64;
            self.busy_until = leave;
        }
        if now < self.burst_until || self.rng.chance(self.p.loss) {
            self.lost += 1;
            return Vec::new();
        }
        let copies = if self.rng.chance(self.p.duplicate) { 2 } else { 1 };
        (0..copies)
            .map(|_| {
                let j = if self.p.jitter_ms > 0 { self.rng.next_u64() % (self.p.jitter_ms + 1) } else { 0 };
                leave.ceil() as u64 + self.p.delay_ms + j
            })
            .collect()
    }
}

fn next_burst(p: &Profile, rng: &mut Rng, now: u64) -> u64 {
    if p.burst_every_s <= 0.0 {
        return u64::MAX;
    }
    // Exponential gaps: bursts come at random, `burst_every_s` apart on average.
    let u = rng.f().max(1e-9);
    now + (-u.ln() * p.burst_every_s * 1000.0) as u64
}
