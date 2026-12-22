//! How a client draws a remote: the shared-clock timeline (vimp_proto::Timeline) played a delay behind, the delay
//! adaptive as client/jitter.h does it (lateness percentile plus the sender's interval and a margin, moved a little
//! each frame) or fixed. And what the bench counts.

use std::collections::VecDeque;

use vimp_proto::{Pose, Timeline};

// client/jitter.h's Params (configurable for N9 sweep and N8 smooth post-extrapolation return).
#[derive(Debug, Clone, Copy)]
pub struct PlayCfg {
    pub fixed: Option<u32>,
    pub min_ms: f32,
    pub max_ms: f32,
    pub margin_ms: f32,
    pub pct: f64,
    pub window: usize,
    pub rise: f32,
    pub fall: f32,
    /// N8: smooth blend-back time (ms) after coming back from extrapolation (0: snap immediately, as baseline).
    pub blend_back_ms: f32,
}

impl Default for PlayCfg {
    fn default() -> Self {
        PlayCfg {
            fixed: None,
            min_ms: 120.0,
            max_ms: 400.0,
            margin_ms: 10.0,
            pct: 0.9,
            window: 60,
            rise: 0.15,
            fall: 0.03,
            blend_back_ms: 0.0,
        }
    }
}

pub struct Playback {
    cfg: PlayCfg,
    late: VecDeque<i32>,
    gaps: VecDeque<i32>,
    interval: f32,
    last_t: Option<u32>,
    delay: f32,
    at: u64,
    was_past: bool,
    blend_off: [f32; 3],
    blend_rem_ms: f32,
    pub prev_drawn: Option<Pose>,
    pub prev_truth: Option<Pose>,
    pub born: u64,
}

impl Playback {
    pub fn new(cfg: PlayCfg, born: u64) -> Playback {
        Playback {
            cfg,
            late: VecDeque::new(),
            gaps: VecDeque::new(),
            interval: 50.0,
            last_t: None,
            delay: -1.0,
            at: 0,
            was_past: false,
            blend_off: [0.0; 3],
            blend_rem_ms: 0.0,
            prev_drawn: None,
            prev_truth: None,
            born,
        }
    }

    fn target(&self) -> f32 {
        if self.late.len() < 5 {
            return self.cfg.min_ms;
        }
        let mut v: Vec<i32> = self.late.iter().copied().collect();
        v.sort_unstable();
        let p = v[((v.len() - 1) as f64 * self.cfg.pct).round() as usize] as f32;
        (p + self.interval + self.cfg.margin_ms).clamp(self.cfg.min_ms, self.cfg.max_ms)
    }

    /// One frame at shared-clock time `st` (bench time `now`): the pose drawn, the delay used and whether it is past
    /// the newest pose held (carried forward by its velocity).
    pub fn frame(&mut self, tl: &Timeline, st: u32, now: u64) -> Option<(Pose, f32, bool)> {
        let newest = tl.last_t()?;
        if self.last_t != Some(newest) {
            // A newer pose came: how late (the clock now minus its time), and the gap to the one before.
            let late = st.wrapping_sub(newest) as i32;
            self.late.push_back(late.clamp(-1000, 1000));
            if self.late.len() > self.cfg.window {
                self.late.pop_front();
            }
            if let Some(prev) = self.last_t {
                let gap = newest.wrapping_sub(prev) as i32;
                if gap > 0 && gap <= 2000 {
                    self.gaps.push_back(gap);
                    if self.gaps.len() > 15 {
                        self.gaps.pop_front();
                    }
                    if self.gaps.len() >= 5 {
                        let mut v: Vec<i32> = self.gaps.iter().copied().collect();
                        v.sort_unstable();
                        self.interval = v[v.len() / 2] as f32;
                    }
                }
            }
            self.last_t = Some(newest);
        }
        let dt = if self.at > 0 { now.saturating_sub(self.at).min(100) as f32 } else { 0.0 };
        let delay = match self.cfg.fixed {
            Some(d) => {
                self.at = now;
                d as f32
            }
            None => {
                let target = self.target();
                if self.delay < 0.0 {
                    self.delay = target;
                } else {
                    self.delay = if target > self.delay {
                        (self.delay + dt * self.cfg.rise).min(target)
                    } else {
                        (self.delay - dt * self.cfg.fall).max(target)
                    };
                }
                self.at = now;
                self.delay
            }
        };
        let show = st.wrapping_sub(delay.round() as u32);
        let past = (show.wrapping_sub(newest) as i32) > 0;
        let mut pose = tl.at(show)?;
        // N8: smooth return from extrapolation instead of snapping on the first fresh pose.
        if self.cfg.blend_back_ms > 0.0 {
            if self.was_past && !past {
                if let Some(prev) = self.prev_drawn {
                    for k in 0..3 {
                        self.blend_off[k] = prev.pos[k] - pose.pos[k];
                    }
                    self.blend_rem_ms = self.cfg.blend_back_ms;
                }
            }
            if self.blend_rem_ms > 0.0 {
                self.blend_rem_ms = (self.blend_rem_ms - dt).max(0.0);
                let frac = self.blend_rem_ms / self.cfg.blend_back_ms;
                for k in 0..3 {
                    pose.pos[k] += self.blend_off[k] * frac;
                }
            }
        }
        self.was_past = past;
        Some((pose, delay, past))
    }
}

#[derive(Default)]
pub struct Stats {
    pub err: Vec<f32>,
    pub err_foot: Vec<f32>,
    pub err_car: Vec<f32>,
    pub lag_m: Vec<f32>,
    pub delay: Vec<f32>,
    pub frames: u64,
    pub past_newest: u64,
    pub jumps: u64,
    pub event_ms: Vec<f32>,
    pub up_bytes: Vec<u64>,
    pub down_bytes: Vec<u64>,
    pub up_dgrams: Vec<u64>,
    pub down_dgrams: Vec<u64>,
}

impl Stats {
    pub fn new(n: usize) -> Stats {
        Stats { up_bytes: vec![0; n], down_bytes: vec![0; n], up_dgrams: vec![0; n], down_dgrams: vec![0; n], ..Stats::default() }
    }
}
