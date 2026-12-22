//! What a player sends when something goes wrong: the launcher's own log (`vimp-launcher.log` beside config.ini)
//! and Settings > Save diagnostics, which puts VI:MP's logs and a summary of the setup in one .zip.
//!
//! The launcher's log says what the window did: each Connect, each line `vimp play` said, how the game it started
//! went (seen, closed, never seen) and every notice it showed. It starts over at 1 MB (the old one is kept once).
//!
//! The bundle holds copies of the logs (the last 2 MB of each), config.ini with any password, token or secret taken
//! out, and `summary.txt`. It holds the player's name and folder paths, and nothing else of theirs. Std only.

use std::io::Write;
use std::path::{Path, PathBuf};
use std::sync::Mutex;

/// The launcher's log starts over past this size (the previous one stays as vimp-launcher.old.log).
const LOG_MAX: u64 = 1024 * 1024;
/// At most this much of each file goes into the bundle: its end, where a failure is.
const TAIL_MAX: u64 = 2 * 1024 * 1024;

static LOG: Mutex<()> = Mutex::new(());

/// The folder of config.ini: the launcher's log, the mods guard's log and the bundles go there.
pub fn dir() -> PathBuf {
    crate::config_path().parent().map(Path::to_path_buf).unwrap_or_else(crate::exe_dir)
}

pub fn launcher_log() -> PathBuf {
    dir().join("vimp-launcher.log")
}

/// At the window's start: a log past `LOG_MAX` becomes vimp-launcher.old.log (replacing the older one).
pub fn rotate(path: &Path) {
    let _l = LOG.lock().unwrap_or_else(|e| e.into_inner());
    if std::fs::metadata(path).map(|m| m.len() > LOG_MAX).unwrap_or(false) {
        let old = path.with_file_name(old_name(path));
        let _ = std::fs::remove_file(&old);
        let _ = std::fs::rename(path, &old);
    }
}

fn old_name(path: &Path) -> String {
    let stem = path.file_stem().map(|s| s.to_string_lossy().to_string()).unwrap_or_default();
    format!("{stem}.old.log")
}

/// One line in the launcher's log, with the time (UTC). A log that cannot be written is no stop.
pub fn log(line: &str) {
    log_to(&launcher_log(), crate::now_ms(), line);
}

pub fn log_to(path: &Path, now_ms: u64, line: &str) {
    let _l = LOG.lock().unwrap_or_else(|e| e.into_inner());
    if let Some(d) = path.parent() {
        let _ = std::fs::create_dir_all(d);
    }
    if let Ok(mut f) = std::fs::OpenOptions::new().create(true).append(true).open(path) {
        let one: String = line.chars().map(|c| if c == '\r' || c == '\n' { ' ' } else { c }).collect();
        let _ = writeln!(f, "{} {}", stamp(now_ms), one.trim_end());
    }
}

/// `2026-12-20 17:30:05` (UTC) from Unix milliseconds.
pub fn stamp(ms: u64) -> String {
    let s = ms / 1000;
    let (y, mo, d) = civil(s / 86_400);
    format!("{y:04}-{mo:02}-{d:02} {:02}:{:02}:{:02}", s % 86_400 / 3600, s % 3600 / 60, s % 60)
}

/// Days since 1970-01-01 to (year, month, day), in the proleptic Gregorian calendar (H. Hinnant's algorithm).
fn civil(days: u64) -> (u64, u64, u64) {
    let z = days + 719_468;
    let era = z / 146_097;
    let doe = z % 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    (yoe + era * 400 + u64::from(m <= 2), m, d)
}

/// config.ini as it can be sent: the value of any key that names a password, token or secret becomes `<removed>`.
pub fn redact_ini(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    for line in text.lines() {
        match line.split_once('=') {
            Some((k, _)) if ["password", "token", "secret"].iter().any(|w| k.to_ascii_lowercase().contains(w)) => {
                out.push_str(k.trim_end());
                out.push_str(" = <removed>");
            }
            _ => out.push_str(line),
        }
        out.push('\n');
    }
    out
}

/// The `n` newest files in `dir` whose name starts with `prefix` and ends with `suffix` (case ignored).
pub fn newest(dir: &Path, prefix: &str, suffix: &str, n: usize) -> Vec<PathBuf> {
    let (prefix, suffix) = (prefix.to_ascii_lowercase(), suffix.to_ascii_lowercase());
    let mut found: Vec<(std::time::SystemTime, PathBuf)> = std::fs::read_dir(dir)
        .into_iter()
        .flatten()
        .flatten()
        .filter(|e| {
            let name = e.file_name().to_string_lossy().to_ascii_lowercase();
            name.starts_with(&prefix) && name.ends_with(&suffix)
        })
        .filter_map(|e| {
            let m = e.metadata().ok().filter(|m| m.is_file())?;
            Some((m.modified().unwrap_or(std::time::UNIX_EPOCH), e.path()))
        })
        .collect();
    found.sort_by_key(|f| std::cmp::Reverse(f.0));
    found.into_iter().take(n).map(|(_, p)| p).collect()
}

/// How the last start went, for a player left in the story's prologue: what `vimp play` started (the launcher's log) and what
/// the client said about the story (its vimp.log, rewritten at each start: client/freeroam.h, lobby.h), with a verdict
/// first. `client` and `launcher` are the texts of vimp.log and vimp-launcher.log, None when there is none.
pub fn start_report(client: Option<&str>, launcher: Option<&str>) -> String {
    let mut out = String::from("Start (the prologue)\n");
    let has = |t: Option<&str>, w: &str| t.is_some_and(|t| t.contains(w));
    let verdict = if client.is_none() {
        "no vimp.log in the mods folder: VI:MP's client did not load in the game (ViceHook, the mods folder or an \
         antivirus), so a new game plays its prologue as without VI:MP"
    } else if has(client, "lobby: no server given") {
        "the game was opened without Connect (its own launcher): VI:MP stays offline and the story plays, its \
         prologue on a new game; Connect in VI:MP's launcher starts the game in freeroam"
    } else if has(client, "freeroam: off") {
        "story mode (vimp play --story): the story's scripts are left alone"
    } else if has(client, "still running after it was ended") {
        "the prologue was ended but this game kept running it: the cut does not work with this game or layer"
    } else if has(client, "freeroam: start report: prologue (F024C932) never seen") {
        "the game never started the prologue's script: it started from a save, or its prologue is another script \
         (see the script lists below)"
    } else if has(client, "freeroam: start report:") {
        "the prologue was cut; if the player still saw it, see the spawn and the script lists below"
    } else if has(client, "freeroam: the world is not up") {
        "the world never came up (a loading screen or a faded-out scene): nothing of the story was ended"
    } else if has(client, "freeroam: on") {
        "freeroam was on but the game closed (or this was saved) before the start report, 30 s into the world"
    } else {
        "the client's log says nothing of freeroam: an older client, or it stopped before the world"
    };
    out.push_str(&format!("Verdict: {verdict}\n"));
    if let Some(p) = launcher {
        // The last Connect in the launcher's log, and what its `vimp play` said about the save it started from.
        let lines: Vec<&str> = p.lines().collect();
        let from = lines.iter().rposition(|l| l.contains(" Connect: ")).unwrap_or(0);
        out.push_str("Last Connect (vimp-launcher.log):\n");
        let mut n = 0;
        for l in &lines[from..] {
            let low = l.to_ascii_lowercase();
            let keep = low.contains(" connect: ")
                || low.contains("vimp play failed")
                || (low.contains("vimp play: ")
                    && (low.contains(": server ")
                        || ["data folder", "base save", "save game", "autosave", "copied the game", "your save", "error"].iter().any(|w| low.contains(w))));
            if keep && n < 15 {
                out.push_str(&format!("  {}\n", l.trim()));
                n += 1;
            }
        }
    } else {
        out.push_str("Last Connect: no launcher log\n");
    }
    if let Some(c) = client {
        out.push_str("vimp.log:\n");
        let mut n = 0;
        for l in c.lines() {
            let keep = ["freeroam:", "lobby:", "VI:MP client up", "not game build"].iter().any(|w| l.contains(w));
            let always = l.contains("start report") || l.contains("still running after") || l.contains("world is not up");
            if keep && (n < 30 || always) {
                out.push_str(&format!("  {}\n", l.trim()));
                n += 1;
            }
        }
        if n == 0 {
            out.push_str("  (no line about freeroam)\n");
        }
    }
    out
}

/// One file for the bundle: the name it gets there and where it is.
pub struct Part {
    pub name: String,
    pub path: PathBuf,
    /// config.ini: passwords, tokens and secrets out.
    pub redact: bool,
}

impl Part {
    pub fn new(name: impl Into<String>, path: PathBuf) -> Part {
        Part { name: name.into(), path, redact: false }
    }
}

/// Puts each part that exists in `out`, the last `TAIL_MAX` of each, and `summary.txt`: `summary`, then which
/// files were copied from where and which were not there.
pub fn gather(out: &Path, summary: &str, parts: &[Part]) -> Result<(), String> {
    std::fs::create_dir_all(out).map_err(|e| format!("cannot make {}: {e}", out.display()))?;
    let mut files = String::from("\nFiles\n");
    for p in parts {
        let got = if p.redact {
            std::fs::read(&p.path).map(|b| redact_ini(&String::from_utf8_lossy(&b)).into_bytes())
        } else {
            tail(&p.path, TAIL_MAX)
        };
        match got {
            Ok(bytes) => {
                let to = out.join(safe_name(&p.name));
                match std::fs::write(&to, &bytes) {
                    Ok(()) => files.push_str(&format!("  {}: {} ({} bytes)\n", p.name, p.path.display(), bytes.len())),
                    Err(e) => files.push_str(&format!("  {}: {} (cannot copy: {e})\n", p.name, p.path.display())),
                }
            }
            Err(_) => files.push_str(&format!("  {}: {} (not there)\n", p.name, p.path.display())),
        }
    }
    std::fs::write(out.join("summary.txt"), format!("{summary}{files}")).map_err(|e| format!("cannot write summary.txt: {e}"))
}

/// A part's name as a file name in the bundle: no folders.
fn safe_name(name: &str) -> String {
    name.chars().map(|c| if matches!(c, '/' | '\\' | ':' | '*' | '?' | '"' | '<' | '>' | '|') { '_' } else { c }).collect()
}

/// The last `max` bytes of a file (all of it when smaller).
fn tail(path: &Path, max: u64) -> std::io::Result<Vec<u8>> {
    use std::io::{Read, Seek, SeekFrom};
    let mut f = std::fs::File::open(path)?;
    let len = f.metadata()?.len();
    let mut out = Vec::new();
    if len > max {
        f.seek(SeekFrom::Start(len - max))?;
        out.extend_from_slice(format!("[... the first {} bytes are left out ...]\n", len - max).as_bytes());
    }
    f.take(max).read_to_end(&mut out)?;
    Ok(out)
}

/// The folder as a .zip beside it, with Windows' own tar.exe (bsdtar, in Windows 10 1803 and later), as the
/// updater unzips with it. The folder is removed once the .zip is made.
#[cfg(windows)]
pub fn zip(folder: &Path) -> Result<PathBuf, String> {
    use std::os::windows::process::CommandExt;
    let parent = folder.parent().ok_or("no parent folder")?;
    let name = folder.file_name().ok_or("no folder name")?.to_string_lossy().to_string();
    let zip = parent.join(format!("{name}.zip"));
    let tar = std::env::var_os("SystemRoot")
        .map(|r| PathBuf::from(r).join("System32").join("tar.exe"))
        .filter(|p| p.is_file())
        .unwrap_or_else(|| PathBuf::from("tar.exe"));
    let out = std::process::Command::new(tar)
        .arg("-a")
        .arg("-cf")
        .arg(&zip)
        .arg("-C")
        .arg(parent)
        .arg(&name)
        .stdin(std::process::Stdio::null())
        .creation_flags(0x0800_0000) // CREATE_NO_WINDOW
        .output()
        .map_err(|e| format!("cannot run tar.exe: {e}"))?;
    if !out.status.success() || !zip.is_file() {
        return Err(format!("tar.exe could not make the .zip: {}", String::from_utf8_lossy(&out.stderr).trim()));
    }
    let _ = std::fs::remove_dir_all(folder);
    Ok(zip)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tmp(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("vimp-diag-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(&d).unwrap();
        d
    }

    #[test]
    fn the_start_report_says_why_the_prologue_played() {
        let r = start_report(None, None);
        assert!(r.contains("did not load"), "{r}");
        let r = start_report(Some("[01:00:00.000] lobby: no server given (the game was not started by vimp play)"), None);
        assert!(r.contains("without Connect"), "{r}");
        let r = start_report(Some("freeroam: off (story mode)"), None);
        assert!(r.contains("story mode"), "{r}");
        let kept = "freeroam: on (police off)\nfreeroam: the prologue (thread 7) is still running after it was ended\n\
                    freeroam: start report: prologue (F024C932) ended 40 times, first 3 ms after the world was up, BUT it kept running";
        assert!(start_report(Some(kept), None).contains("kept running it"));
        let never = "freeroam: on\nfreeroam: start report: prologue (F024C932) never seen (this game did not start it)";
        assert!(start_report(Some(never), None).contains("never started"));
        let cut = "VI:MP client up (ViceHook 0x010203, game build stamp 1)\nfreeroam: on\n\
                   freeroam: start report: prologue (F024C932) ended 9 times, it stays ended; spawn: at the server's spawn point";
        let launcher = "2026-12-20 10:00:00 Connect: A (a:1) as X\n2026-12-20 10:00:01 vimp play:   cleared 2 autosave(s) from D\n\
                        2026-12-20 11:00:00 Connect: B (b:2) as Y\n2026-12-20 11:00:01 vimp play:   made D (no save game) from E\n\
                        2026-12-20 11:00:02 vimp play: server b:2 as Y (freeroam, new game)\n2026-12-20 11:00:03 vimp play: streamed files: 3 ready\n";
        let r = start_report(Some(cut), Some(launcher));
        assert!(r.contains("prologue was cut"), "{r}");
        assert!(r.contains("Connect: B") && r.contains("server b:2 as Y") && r.contains("no save game"), "{r}");
        assert!(!r.contains("cleared 2 autosave") && !r.contains("streamed files"), "{r}");
        let failed = start_report(Some(cut), Some("2026-12-20 11:00:00 Connect: B (b:2) as Y\n2026-12-20 11:00:01 vimp play failed: error: no data folder to start from (D)\n"));
        assert!(failed.contains("no data folder to start from"), "{failed}");
        assert!(start_report(None, None).contains("no launcher log"));
        assert!(r.contains("VI:MP client up") && r.contains("spawn: at the server's spawn point"), "{r}");
        assert!(start_report(Some("freeroam: on\nfreeroam: the world is not up 60 s after"), None).contains("never came up"));
        assert!(start_report(Some("freeroam: on (police off)"), None).contains("before the start report"));
    }

    #[test]
    fn stamps_are_utc_dates() {
        assert_eq!(stamp(0), "1970-01-01 00:00:00");
        assert_eq!(stamp(1_797_787_805_000), "2026-12-20 17:30:05");
        assert_eq!(stamp(951_782_400_000), "2000-02-29 00:00:00");
    }

    #[test]
    fn passwords_and_tokens_are_taken_out() {
        let ini = "[vimp]\nname = Ana\nlarp=C:\\larp\n[servers]\nHome password=hunter2\ndiscord_token = abc\napi_secret=x\n; a comment\n";
        let r = redact_ini(ini);
        assert!(r.contains("name = Ana") && r.contains("larp=C:\\larp") && r.contains("; a comment"));
        assert!(!r.contains("hunter2") && !r.contains("abc") && !r.contains("=x"));
        assert!(r.contains("Home password = <removed>"));
    }

    #[test]
    fn the_log_has_one_line_each_and_starts_over_when_big() {
        let d = tmp("log");
        let log = d.join("vimp-launcher.log");
        log_to(&log, 0, "first\r\nsecond");
        log_to(&log, 1000, "third");
        let text = std::fs::read_to_string(&log).unwrap();
        assert_eq!(text, "1970-01-01 00:00:00 first  second\n1970-01-01 00:00:01 third\n");
        std::fs::write(&log, vec![b'x'; (LOG_MAX + 1) as usize]).unwrap();
        rotate(&log);
        assert!(!log.exists());
        assert!(d.join("vimp-launcher.old.log").is_file());
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn the_bundle_has_the_summary_the_ends_of_the_logs_and_says_what_was_missing() {
        let d = tmp("bundle");
        let big = d.join("vimp.log");
        let mut text = vec![b'a'; (TAIL_MAX + 10) as usize];
        text.extend_from_slice(b"the end");
        std::fs::write(&big, &text).unwrap();
        std::fs::write(d.join("config.ini"), "[vimp]\npassword=1\n").unwrap();
        let out = d.join("out");
        let parts = [
            Part::new("vimp.log", big),
            Part { name: "config.ini".into(), path: d.join("config.ini"), redact: true },
            Part::new("mods-guard.log", d.join("nope.log")),
        ];
        gather(&out, "VI:MP 1.0\n", &parts).unwrap();
        let log = std::fs::read(out.join("vimp.log")).unwrap();
        assert!(log.ends_with(b"the end") && log.starts_with(b"[... the first 17 bytes are left out ...]"));
        assert_eq!(std::fs::read_to_string(out.join("config.ini")).unwrap(), "[vimp]\npassword = <removed>\n");
        let summary = std::fs::read_to_string(out.join("summary.txt")).unwrap();
        assert!(summary.starts_with("VI:MP 1.0\n") && summary.contains("mods-guard.log") && summary.contains("(not there)"));
        assert!(!out.join("mods-guard.log").exists());
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn newest_picks_by_name_and_time() {
        let d = tmp("newest");
        for n in ["vimp-play-a.log", "vimp-play-b.log", "other.log", "vimp-play-c.txt"] {
            std::fs::write(d.join(n), n).unwrap();
            std::thread::sleep(std::time::Duration::from_millis(20));
        }
        let got: Vec<String> =
            newest(&d, "vimp-play-", ".log", 5).iter().map(|p| p.file_name().unwrap().to_string_lossy().to_string()).collect();
        assert_eq!(got, ["vimp-play-b.log", "vimp-play-a.log"]);
        assert_eq!(newest(&d, "vimp-play-", ".log", 1).len(), 1);
        let _ = std::fs::remove_dir_all(&d);
    }
}
