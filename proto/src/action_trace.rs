//! Explicit, local-only C2 diagnostics shared by the bot and server. No wire changes.
use std::sync::{atomic::{AtomicUsize, Ordering}, OnceLock};

const LIMIT: usize = 512;
static RUN_ID: OnceLock<Option<String>> = OnceLock::new();
static ROWS: AtomicUsize = AtomicUsize::new(0);

fn valid(value: &str) -> bool {
    !value.is_empty() && value.len() <= 64 && value.as_bytes()[0].is_ascii_alphanumeric()
        && value.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'_' || c == b'-')
}

/// A bounded debug log line; does not transmit or include addresses, access keys, coordinates or chat.
pub fn record(stage: &'static str, actor: u16, wire_ms: u32, value: u16) -> Option<String> {
    let run = RUN_ID.get_or_init(|| std::env::var("VIMP_SYNCTEST_ACTION_RUN").ok().filter(|s| valid(s))).as_ref()?;
    let mut row = ROWS.load(Ordering::Relaxed);
    loop {
        if row > LIMIT { return None; }
        match ROWS.compare_exchange_weak(row, row + 1, Ordering::Relaxed, Ordering::Relaxed) {
            Ok(_) => break,
            Err(now) => row = now,
        }
    }
    let (stage, actor, wire_ms, value) = if row == LIMIT { ("overflow", 0, 0, 0) } else { (stage, actor, wire_ms, value) };
    Some(format!("[synctest-action] schema=1 run={run} stage={stage} actor={actor} wire_ms={wire_ms} value={value}"))
}

#[cfg(test)]
mod tests {
    #[test]
    fn validates_run_ids() {
        for valid in ["a", "C2-base_001", &"x".repeat(64)] { assert!(super::valid(valid)); }
        for bad in ["", "-bad", "a b", "a=b", "a\n", "à", &"x".repeat(65)] { assert!(!super::valid(bad)); }
    }
}
