//! Local diagnostics for the last release metadata check. Not an installation result and never sent.

use std::fs::{self, File, OpenOptions};
use std::io::{Read, Write};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::Mutex;

const MAX_TIMESTAMP: u64 = 8_640_000_000_000_000; // largest positive JavaScript Date in milliseconds
static RECORD: Mutex<()> = Mutex::new(());
static NEXT_TEMP: AtomicU64 = AtomicU64::new(0);

#[derive(Clone, Copy, Debug, Default, Eq, PartialEq)]
pub(crate) struct Health {
    pub last_success_ms: u64,
    pub failed_since_ms: u64,
}

fn path(config: &Path, channel: &str) -> Option<PathBuf> {
    let name = match channel {
        "stable" => "update-health-stable.txt",
        "beta" => "update-health-beta.txt",
        _ => return None,
    };
    let dir = config.parent().filter(|p| !p.as_os_str().is_empty()).unwrap_or(Path::new("."));
    Some(dir.join(name))
}

fn parse(text: &str) -> Option<Health> {
    let mut fields = text.split_whitespace();
    if fields.next()? != "v1" {
        return None;
    }
    let last_success_ms = fields.next()?.parse().ok()?;
    let failed_since_ms = fields.next()?.parse().ok()?;
    if last_success_ms > MAX_TIMESTAMP || failed_since_ms > MAX_TIMESTAMP || fields.next().is_some() {
        return None;
    }
    Some(Health { last_success_ms, failed_since_ms })
}

fn read(path: &Path) -> Health {
    let mut text = String::new();
    File::open(path)
        .and_then(|f| f.take(129).read_to_string(&mut text))
        .ok()
        .filter(|&len| len <= 128)
        .and_then(|_| parse(&text))
        .unwrap_or_default()
}

#[cfg(any(windows, test))]
pub(crate) fn load(config: &Path, channel: &str) -> Health {
    path(config, channel).as_deref().map(read).unwrap_or_default()
}

fn write(path: &Path, health: Health) -> std::io::Result<()> {
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent)?;
    }
    // Each channel has a separate file so updating one never replaces the other.
    let temp = path.with_extension(format!("{}.{}.tmp", std::process::id(), NEXT_TEMP.fetch_add(1, Ordering::Relaxed)));
    let mut f = OpenOptions::new().write(true).create_new(true).open(&temp)?;
    let result = writeln!(f, "v1 {} {}", health.last_success_ms, health.failed_since_ms);
    drop(f);
    let result = result.and_then(|_| fs::rename(&temp, path));
    if result.is_err() {
        let _ = fs::remove_file(&temp);
    }
    result
}

/// Record only a check that actually ran, and return its original result even if the disk is read-only.
pub(crate) fn observe<T, E>(config: &Path, channel: &str, clock: impl FnOnce() -> u64, check: impl FnOnce() -> Result<T, E>) -> Result<T, E> {
    let result = check();
    if let Some(path) = path(config, channel) {
        let _record = RECORD.lock().unwrap_or_else(|e| e.into_inner());
        let now = clock();
        if (1..=MAX_TIMESTAMP).contains(&now) {
            let previous = read(&path);
            let next = if result.is_ok() {
                Health { last_success_ms: now, failed_since_ms: 0 }
            } else {
                Health { failed_since_ms: if previous.failed_since_ms == 0 { now } else { previous.failed_since_ms }, ..previous }
            };
            if next != previous {
                let _ = write(&path, next);
            }
        }
    }
    result
}

#[cfg(test)]
mod tests {
    use super::*;

    fn directory() -> PathBuf {
        let d = std::env::temp_dir().join(format!("vimp-check-health-{}-{}", std::process::id(), NEXT_TEMP.fetch_add(1, Ordering::Relaxed)));
        fs::create_dir(&d).unwrap();
        d
    }

    #[test]
    fn persists_independent_channels_and_keeps_the_first_failure_until_success() {
        let d = directory();
        let config = d.join("config.ini");
        let miss = |at, channel| assert_eq!(observe(&config, channel, || at, || Err::<(), _>("offline")), Err("offline"));
        let found = |at, channel| assert_eq!(observe(&config, channel, || at, || Ok::<_, ()>("release")), Ok("release"));
        assert_eq!(load(&config, "stable"), Health::default());
        found(10, "stable");
        miss(20, "stable");
        miss(30, "stable");
        miss(31, "beta");
        assert_eq!(load(&config, "stable"), Health { last_success_ms: 10, failed_since_ms: 20 });
        assert_eq!(load(&config, "beta"), Health { last_success_ms: 0, failed_since_ms: 31 });
        found(40, "stable");
        assert_eq!(load(&config, "stable"), Health { last_success_ms: 40, failed_since_ms: 0 });
        assert_eq!(load(&config, "beta"), Health { last_success_ms: 0, failed_since_ms: 31 });
        miss(50, "stable");
        assert_eq!(load(&config, "stable"), Health { last_success_ms: 40, failed_since_ms: 50 });
        assert_eq!(fs::read_to_string(d.join("update-health-stable.txt")).unwrap(), "v1 40 50\n");
        assert!(!config.exists(), "recording must not touch config.ini");
        fs::remove_dir_all(d).unwrap();
    }

    #[test]
    fn malformed_disk_state_or_unusable_clock_cannot_break_check_results() {
        let d = directory();
        let config = d.join("config.ini");
        let stable = d.join("update-health-stable.txt");
        for invalid in ["v2 100 0", "v1 100 0 extra", "v1 -100 0", "v1 999999999999999999 0"] {
            fs::write(&stable, invalid).unwrap();
            assert_eq!(load(&config, "stable"), Health::default());
        }
        fs::write(&stable, format!("v1 100 0{}", " ".repeat(150))).unwrap();
        assert_eq!(load(&config, "stable"), Health::default());
        fs::remove_file(&stable).unwrap();
        fs::create_dir(&stable).unwrap(); // atomic rename over this directory fails
        assert_eq!(observe(&config, "stable", || 10, || Ok::<_, ()>("available")), Ok("available"));
        assert_eq!(observe(&config, "stable", || 20, || Err::<(), _>("network")), Err("network"));
        assert_eq!(observe(&config, "beta", || 0, || Ok::<_, ()>("clock unknown")), Ok("clock unknown"));
        assert_eq!(observe(&config, "../../outside", || 40, || Ok::<_, ()>("unknown channel")), Ok("unknown channel"));
        assert_eq!(fs::read_dir(&d).unwrap().count(), 1, "no temp files, beta file, or config were left behind");
        fs::remove_dir_all(d).unwrap();
    }
}
