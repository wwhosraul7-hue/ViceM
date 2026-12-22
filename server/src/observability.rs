//! A read-only loopback endpoint for local service monitors. No public roster, commands,
//! paths, resource names or convars enter its snapshots. Polling and HTTP writes are off
//! the game tick thread; a monitor can still read that a stalled game loop went stale.

use std::net::SocketAddr;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::thread::{self, JoinHandle};
use std::time::{Duration, Instant};

use crate::http::{self, Http};

const COLLECT_EVERY: Duration = Duration::from_secs(1);
const STALE_AFTER: Duration = Duration::from_secs(3);
const HTTP_POLL: Duration = Duration::from_millis(25);

/// Aggregate script diagnostics, not the resource-level rows of resmon.
#[derive(Clone, Copy, Debug, Default)]
pub struct ScriptHealth {
    pub resource_count: usize,
    pub usage_us_per_s: u64,
    pub peak_call_us: u64,
    pub lua_memory_kib: u64,
    pub profiler_recording: bool,
}

#[derive(Clone, Copy, Debug, Default)]
pub struct Counters {
    pub players: usize,
    pub capacity: usize,
    pub entities: usize,
    pub scripts: Option<ScriptHealth>,
}

#[derive(Clone, Copy, Debug)]
struct Sample {
    at: Instant,
    late_us: u64,
    counters: Counters,
}

pub struct Observer {
    state: Arc<Mutex<Option<Sample>>>,
    stop: Arc<AtomicBool>,
    worker: Option<JoinHandle<()>>,
    addr: SocketAddr,
    next: Option<Instant>,
    late: Duration,
}

fn response(now: Instant, begun: Instant, tick_hz: u16, sample: Option<Sample>) -> (&'static str, String) {
    let uptime = now.saturating_duration_since(begun).as_millis();
    let Some(Sample { at, late_us, counters }) = sample else {
        return ("503 Service Unavailable", format!(
            "{{\"schema\":1,\"state\":\"starting\",\"uptime_ms\":{uptime},\"sample_age_ms\":null}}"
        ));
    };
    let age = now.saturating_duration_since(at);
    let (status, state) = if age >= STALE_AFTER {
        ("503 Service Unavailable", "stale")
    } else if late_us >= 1_000_000 / u64::from(tick_hz.max(1)) {
        ("200 OK", "degraded")
    } else {
        ("200 OK", "ok")
    };
    let scripts = counters.scripts.map_or_else(|| String::from("null"), |x| format!(
        "{{\"resources\":{},\"usage_us_per_s\":{},\"peak_call_us\":{},\"lua_memory_kib\":{},\"profiler_recording\":{}}}",
        x.resource_count, x.usage_us_per_s, x.peak_call_us, x.lua_memory_kib, x.profiler_recording
    ));
    let version = http::esc(env!("CARGO_PKG_VERSION"));
    (status, format!(
        "{{\"schema\":1,\"state\":\"{state}\",\"version\":{version},\"uptime_ms\":{uptime},\"sample_age_ms\":{},\"players\":{},\"capacity\":{},\"entities\":{},\"tick_hz\":{tick_hz},\"peak_tick_late_us\":{late_us},\"scripts\":{scripts}}}",
        age.as_millis(), counters.players, counters.capacity, counters.entities
    ))
}

/// Check the same listener used at runtime without accepting requests or starting a worker.
pub fn probe_bind(port: u16) -> std::io::Result<SocketAddr> {
    Http::local_observer(port).map(|(_, addr)| addr)
}

impl Observer {
    pub fn listen(port: u16, tick_hz: u16) -> std::io::Result<Self> {
        let (mut http, addr) = Http::local_observer(port)?;
        let host = addr.to_string();
        let state = Arc::new(Mutex::new(None));
        let stop = Arc::new(AtomicBool::new(false));
        let worker_state = state.clone();
        let worker_stop = stop.clone();
        let begun = Instant::now();
        let worker = thread::Builder::new().name("vimp-health".into()).spawn(move || {
            while !worker_stop.load(Ordering::Relaxed) {
                http.poll_observer(&host, || {
                    let sample = *worker_state.lock().unwrap();
                    response(Instant::now(), begun, tick_hz, sample)
                });
                thread::park_timeout(HTTP_POLL);
            }
        })?;
        Ok(Self { state, stop, worker: Some(worker), addr, next: None, late: Duration::ZERO })
    }

    pub fn addr(&self) -> SocketAddr { self.addr }

    /// Call on the main thread after a game tick. Collect expensive aggregate counters at most once a second.
    pub fn tick(&mut self, now: Instant, late: Duration, counters: impl FnOnce() -> Counters) {
        self.late = self.late.max(late);
        if self.next.is_some_and(|t| now < t) {
            return;
        }
        self.next = Some(now + COLLECT_EVERY);
        let late_us = self.late.as_micros().min(u128::from(u64::MAX)) as u64;
        self.late = Duration::ZERO;
        let sample = Sample { at: now, late_us, counters: counters() };
        *self.state.lock().unwrap() = Some(sample);
    }
}

impl Drop for Observer {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Relaxed);
        if let Some(worker) = self.worker.take() {
            worker.thread().unpark();
            let _ = worker.join();
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::{Read, Write};
    use std::net::TcpStream;

    fn ask(addr: SocketAddr, request: &str, host: &str, extra: &str) -> String {
        let mut conn = TcpStream::connect(addr).unwrap();
        conn.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
        write!(conn, "{request} HTTP/1.1\r\nHost: {host}\r\n{extra}\r\n").unwrap();
        let mut result = String::new();
        conn.read_to_string(&mut result).unwrap();
        result
    }

    #[test]
    fn local_health_has_no_public_routes_and_reports_stale_and_degraded() {
        let mut o = Observer::listen(0, 20).unwrap();
        let addr = o.addr();
        assert!(addr.ip().is_loopback());
        let host = addr.to_string();
        let newer = Instant::now() - Duration::from_secs(5);
        let starting = ask(addr, "GET /healthz", &host, "");
        assert!(starting.starts_with("HTTP/1.1 503") && starting.contains("\"state\":\"starting\""));
        o.tick(newer, Duration::ZERO, Counters::default);
        let stale = ask(addr, "GET /healthz", &host, "");
        assert!(stale.starts_with("HTTP/1.1 503") && stale.contains("\"state\":\"stale\""));
        o.tick(Instant::now(), Duration::from_millis(70), || Counters {
            players: 2, capacity: 32, entities: 7,
            scripts: Some(ScriptHealth { resource_count: 3, profiler_recording: true, ..Default::default() }),
        });
        let degraded = ask(addr, "GET /healthz", &host, "");
        assert!(degraded.starts_with("HTTP/1.1 200") && degraded.contains("\"state\":\"degraded\""));
        assert!(degraded.contains("\"players\":2,\"capacity\":32,\"entities\":7"));
        assert!(degraded.contains("\"resources\":3") && degraded.contains("\"profiler_recording\":true"));
        assert!(!degraded.contains("Access-Control-Allow-Origin"));
        assert!(degraded.contains("Cache-Control: no-store"));
        for request in ["GET /", "GET /info.json", "GET /dynamic.json", "GET /players.json",
            "GET /vimp/files.json", "GET /healthz?command=restart", "POST /healthz", "GET /command"] {
            let s = ask(addr, request, &host, "");
            assert!(s.starts_with("HTTP/1.1 404") && !s.contains("\"schema\""), "{s}");
        }
        assert!(ask(addr, "GET /healthz", "unexpected.test", "X-Forwarded-For: 127.0.0.1\r\n").starts_with("HTTP/1.1 404"));
        assert!(ask(addr, "GET /healthz", &host, "Origin: https://unexpected.test\r\n").starts_with("HTTP/1.1 404"));
        assert!(ask(addr, "GET /healthz", &host, "X-Forwarded-For: 127.0.0.1\r\n").starts_with("HTTP/1.1 404"));
        assert!(ask(addr, "GET /healthz", &host, &format!("Host: {host}\r\n")).starts_with("HTTP/1.1 404"));
        assert!(http::Info::default().respond("/healthz").is_none());
    }

    #[test]
    fn collection_runs_once_per_window_and_carries_peak_lateness() {
        let mut o = Observer::listen(0, 20).unwrap();
        let t = Instant::now();
        o.tick(t, Duration::ZERO, Counters::default);
        o.tick(t + Duration::from_millis(50), Duration::from_millis(23), || panic!("collected twice in a second"));
        o.tick(t + COLLECT_EVERY, Duration::from_millis(1), Counters::default);
        let sample = *o.state.lock().unwrap();
        assert_eq!(sample.unwrap().late_us, 23_000);
        let (status, body) = response(t + COLLECT_EVERY, t, 20, sample);
        assert_eq!(status, "200 OK");
        assert!(body.contains("\"state\":\"ok\"") && body.contains("\"scripts\":null"));
    }
}
