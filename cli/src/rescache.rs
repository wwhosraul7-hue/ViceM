//! The resource cache: a server's client files, downloaded by the launcher before the game starts, so the player
//! enters with them in place instead of waiting on the in-game load screen.
//!
//! A VI:MP server lists its client files with their SHA-256 at `/vimp/files.json` and sends each at
//! `/vimp/file/<sha256>`, over HTTP on the game's port (server/src/http.rs). Files are kept by their hash in
//! `%LOCALAPPDATA%\ViMP\cache\files\<first two hex digits>\<sha256>`: the same file of two servers is kept once, and
//! a file is taken only when its bytes give its name back. The game (vimp.asi, client/filecache.h) reads the same
//! folder: the server sends it the hashes (blob::KIND_FILE_REF) and it asks only for the files it does not find.
//!
//! An older server answers 404 to `/vimp/files.json`: nothing is downloaded and the game gets the files as before.
//! A server with a password answers 401 unless the request says it (`X-VIMP-Password`), as the game's HELLO does.

use std::io::{Read, Write};
use std::net::{SocketAddr, TcpStream};
use std::path::{Path, PathBuf};
use std::time::Duration;

use vimp_proto::sha256;

use crate::update::Json;

/// The largest file the game takes (proto blob::MAX_BLOB) and the most it keeps of one server (script_guard.h).
const MAX_FILE: u64 = 4 << 20;
const MAX_TOTAL: u64 = 256 << 20;
/// The most files of one server.
const MAX_FILES: usize = 64 * 1024;
/// Past this the cache drops the files used longest ago (`trim`).
const KEEP_BYTES: u64 = 2 << 30;

const CONNECT_WAIT: Duration = Duration::from_secs(3);
const READ_WAIT: Duration = Duration::from_secs(20);
/// Tries for a file the server answers 503 (busy) or cuts off.
const TRIES: u32 = 4;

/// One client file a server lists.
#[derive(Debug, Clone, PartialEq)]
pub struct Listed {
    pub resource: String,
    pub path: String,
    pub sha: [u8; 32],
    pub size: u64,
}

/// What a download did.
#[derive(Debug, Default, Clone, PartialEq)]
pub struct Done {
    /// Entries the server lists, including any aliases that share the same bytes.
    pub files: usize,
    /// Unique cache files downloaded on this pass.
    pub fetched: usize,
    /// Unique cache files the server no longer offers, normally because a resource restarted.
    pub changed: usize,
    pub bytes: u64,
    /// The server lists no files (`/vimp/files.json` answered 404: an older server).
    pub unsupported: bool,
}

/// The cache folder: VIMP_CACHE_DIR, else `%LOCALAPPDATA%\ViMP\cache\files` (beside the temp folder elsewhere).
pub fn dir() -> PathBuf {
    if let Some(d) = std::env::var_os("VIMP_CACHE_DIR").filter(|d| !d.is_empty()) {
        return PathBuf::from(d);
    }
    let base = std::env::var_os("LOCALAPPDATA").map(PathBuf::from).unwrap_or_else(std::env::temp_dir);
    base.join("ViMP").join("cache").join("files")
}

/// Where a file of hash `sha` is kept.
pub fn path_of(dir: &Path, sha: &[u8; 32]) -> PathBuf {
    let hex = sha256::hex(sha);
    dir.join(&hex[..2]).join(hex)
}

/// Whether the cache has this file, whole and right. A wrong one (cut short, changed) is removed.
fn have(dir: &Path, f: &Listed) -> bool {
    let p = path_of(dir, &f.sha);
    match std::fs::metadata(&p) {
        Ok(m) if m.len() == f.size => {}
        Ok(_) => {
            let _ = std::fs::remove_file(&p);
            return false;
        }
        Err(_) => return false,
    }
    match std::fs::read(&p) {
        Ok(b) if sha256::sha256(&b) == f.sha => {
            touch(&p);
            true
        }
        _ => {
            let _ = std::fs::remove_file(&p);
            false
        }
    }
}

/// Marks a file as just used (its modified time), for `trim`.
fn touch(p: &Path) {
    if let Ok(f) = std::fs::OpenOptions::new().append(true).open(p) {
        let _ = f.set_modified(std::time::SystemTime::now());
    }
}

/// Writes a file into the cache: to a temporary name first, so a half-written file is never taken.
pub fn put(dir: &Path, sha: &[u8; 32], bytes: &[u8]) -> std::io::Result<()> {
    let p = path_of(dir, sha);
    std::fs::create_dir_all(p.parent().unwrap_or(dir))?;
    let tmp = p.with_extension(format!("part{}", std::process::id()));
    std::fs::write(&tmp, bytes)?;
    std::fs::rename(&tmp, &p).or_else(|e| {
        let _ = std::fs::remove_file(&tmp);
        if p.is_file() { Ok(()) } else { Err(e) }
    })
}

/// `/vimp/files.json` into its files; None when it is not such a list.
pub fn parse_list(body: &str) -> Option<Vec<Listed>> {
    let j = Json::parse(body.trim())?;
    let Some(Json::Arr(a)) = j.get("files") else { return None };
    let mut out = Vec::new();
    for f in a.iter().take(MAX_FILES) {
        let (Some(resource), Some(path), Some(sha), Some(size)) =
            (f.str("resource"), f.str("path"), f.str("sha256").and_then(sha256::from_hex), f.num("size"))
        else {
            continue;
        };
        if !(0.0..=MAX_FILE as f64).contains(&size) {
            continue;
        }
        out.push(Listed { resource: resource.to_string(), path: path.to_string(), sha, size: size as u64 });
    }
    Some(out)
}

/// An HTTP GET: the status and, for a 200, the body (at most `max` bytes).
pub(crate) fn get(a: &SocketAddr, path: &str, password: Option<&str>, max: u64) -> Result<(u16, Vec<u8>), String> {
    // A password on more than one line would end the headers: it cannot be right anyway.
    let pw = match password.filter(|p| !p.is_empty()) {
        Some(p) if p.contains(['\r', '\n']) => return Ok((401, Vec::new())),
        Some(p) => format!("X-VIMP-Password: {p}\r\n"),
        None => String::new(),
    };
    let mut s = TcpStream::connect_timeout(a, CONNECT_WAIT).map_err(|e| format!("cannot reach {a}: {e}"))?;
    let _ = s.set_read_timeout(Some(READ_WAIT));
    let _ = s.set_write_timeout(Some(CONNECT_WAIT));
    s.write_all(format!("GET {path} HTTP/1.0\r\nHost: vimp\r\n{pw}Connection: close\r\n\r\n").as_bytes())
        .map_err(|e| format!("{a}: {e}"))?;
    let mut buf = Vec::new();
    s.take(max + 4096).read_to_end(&mut buf).map_err(|e| format!("{a}{path}: {e}"))?;
    let end = buf.windows(4).position(|w| w == b"\r\n\r\n").ok_or_else(|| format!("{a}{path}: no answer"))?;
    let head = String::from_utf8_lossy(&buf[..end]).to_string();
    let status: u16 = head.split_whitespace().nth(1).and_then(|s| s.parse().ok()).unwrap_or(0);
    let body = buf.split_off(end + 4);
    if status == 200 {
        let len = head
            .lines()
            .find_map(|l| l.split_once(':').filter(|(k, _)| k.trim().eq_ignore_ascii_case("content-length")))
            .and_then(|(_, v)| v.trim().parse::<usize>().ok());
        if len.is_some_and(|n| n != body.len()) {
            return Err(format!("{a}{path}: cut off ({} of {} bytes)", body.len(), len.unwrap_or(0)));
        }
    }
    Ok((status, body))
}

/// Downloads the server's client files that the cache does not have. `progress` is told, before each file and at the
/// end, the bytes done of the bytes to fetch and the file (resource/path).
pub fn fetch(
    a: &SocketAddr,
    password: Option<&str>,
    dir: &Path,
    mut progress: impl FnMut(u64, u64, &str),
) -> Result<Done, String> {
    let (status, body) = get(a, "/vimp/files.json", password, 16 << 20)?;
    if status == 404 {
        return Ok(Done { unsupported: true, ..Default::default() });
    }
    if status == 401 {
        return Err("the server's password is not right".into());
    }
    if status != 200 {
        return Err(format!("{a}: the file list answered {status}"));
    }
    let list = parse_list(&String::from_utf8_lossy(&body)).ok_or_else(|| format!("{a}: the file list is not readable"))?;
    let mut done = Done { files: list.len(), ..Default::default() };
    // The same file twice (two resources share it) is fetched once.
    let mut todo: Vec<&Listed> = Vec::new();
    for f in &list {
        if !todo.iter().any(|t| t.sha == f.sha) && !have(dir, f) {
            todo.push(f);
        }
    }
    let total: u64 = todo.iter().map(|f| f.size).sum();
    if total > MAX_TOTAL {
        return Err(format!("{a}: its files are over {} MB", MAX_TOTAL >> 20));
    }
    'download: for f in todo {
        let name = format!("{}/{}", f.resource, f.path);
        progress(done.bytes, total, &name);
        let path = format!("/vimp/file/{}", sha256::hex(&f.sha));
        let mut last = String::new();
        let mut got = None;
        for k in 0..TRIES {
            if k > 0 {
                std::thread::sleep(Duration::from_millis(300 * k as u64));
            }
            match get(a, &path, password, MAX_FILE) {
                Ok((200, b)) if sha256::sha256(&b) == f.sha => {
                    got = Some(b);
                    break;
                }
                Ok((200, _)) => last = format!("{name}: the server sent other bytes than it listed"),
                // Gone since the list (the resource restarted): the game gets the new one.
                Ok((404, _)) => {
                    done.changed += 1;
                    continue 'download;
                }
                Ok((s, _)) => last = format!("{name}: the server answered {s}"),
                Err(e) => last = e,
            }
        }
        match got {
            Some(b) => {
                put(dir, &f.sha, &b).map_err(|e| format!("cannot write the cache ({}): {e}", dir.display()))?;
                done.fetched += 1;
                done.bytes += b.len() as u64;
            }
            None => return Err(last),
        }
    }
    progress(done.bytes, total, "");
    trim(dir, KEEP_BYTES);
    Ok(done)
}

/// Keeps the cache under `keep` bytes, dropping the files used longest ago.
pub fn trim(dir: &Path, keep: u64) {
    let mut files: Vec<(std::time::SystemTime, u64, PathBuf)> = Vec::new();
    let Ok(subs) = std::fs::read_dir(dir) else { return };
    for sub in subs.flatten() {
        let Ok(rd) = std::fs::read_dir(sub.path()) else { continue };
        for e in rd.flatten() {
            if let Ok(m) = e.metadata() {
                if m.is_file() {
                    files.push((m.modified().unwrap_or(std::time::UNIX_EPOCH), m.len(), e.path()));
                }
            }
        }
    }
    let mut sum: u64 = files.iter().map(|f| f.1).sum();
    files.sort();
    for (_, len, p) in files {
        if sum <= keep {
            break;
        }
        if std::fs::remove_file(&p).is_ok() {
            sum -= len;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::net::TcpListener;

    fn tmp(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("vimp-rescache-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        d
    }

    /// A tiny server: answers each request with `answer(path)` as (status, body), `n` requests.
    fn serve(n: usize, answer: impl Fn(&str) -> (u16, Vec<u8>) + Send + 'static) -> SocketAddr {
        let l = TcpListener::bind("127.0.0.1:0").unwrap();
        let a = l.local_addr().unwrap();
        std::thread::spawn(move || {
            for s in l.incoming().take(n) {
                let mut s = s.unwrap();
                let mut buf = [0u8; 1024];
                let k = s.read(&mut buf).unwrap();
                let req = String::from_utf8_lossy(&buf[..k]).to_string();
                let path = req.split_whitespace().nth(1).unwrap_or("").to_string();
                let (st, body) = answer(&path);
                let _ = s.write_all(format!("HTTP/1.1 {st} X\r\nContent-Length: {}\r\n\r\n", body.len()).as_bytes());
                let _ = s.write_all(&body);
            }
        });
        a
    }

    fn list_of(files: &[(&str, &[u8])]) -> String {
        let items: Vec<String> = files
            .iter()
            .map(|(p, b)| {
                format!(r#"{{"resource":"hud","path":"{p}","sha256":"{}","size":{}}}"#, sha256::hex(&sha256::sha256(b)), b.len())
            })
            .collect();
        format!(r#"{{"files":[{}]}}"#, items.join(","))
    }

    #[test]
    fn downloads_what_is_missing_then_nothing() {
        let d = tmp("fetch");
        let files: Vec<(&str, &[u8])> = vec![("a.lua", b"A = 1"), ("b.lua", b"B = 2"), ("same.lua", b"A = 1")];
        let list = list_of(&files);
        let answer = move |p: &str| {
            if p == "/vimp/files.json" {
                return (200, list.clone().into_bytes());
            }
            for (_, b) in [("a", b"A = 1"), ("b", b"B = 2")] {
                if p == format!("/vimp/file/{}", sha256::hex(&sha256::sha256(b))) {
                    return (200, b.to_vec());
                }
            }
            (404, vec![])
        };
        let a = serve(3, answer.clone());
        let mut seen = Vec::new();
        let done = fetch(&a, None, &d, |x, t, n| seen.push((x, t, n.to_string()))).unwrap();
        assert_eq!(done, Done { files: 3, fetched: 2, changed: 0, bytes: 10, unsupported: false });
        assert_eq!(seen, vec![(0, 10, "hud/a.lua".into()), (5, 10, "hud/b.lua".into()), (10, 10, String::new())]);
        assert_eq!(std::fs::read(path_of(&d, &sha256::sha256(b"B = 2"))).unwrap(), b"B = 2");
        // Again: all of it is in the cache, only the list is asked for.
        let a = serve(1, answer);
        assert_eq!(fetch(&a, None, &d, |_, _, _| {}).unwrap().fetched, 0);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn reload_during_prefetch_does_not_report_a_complete_cache() {
        let d = tmp("reload");
        let old = sha256::sha256(b"retired file");
        let keep = sha256::sha256(b"still available");
        let path = format!("/vimp/file/{}", sha256::hex(&old));
        let list = list_of(&[("old", b"retired file"), ("keep", b"still available"), ("alias", b"retired file")]);
        let a = serve(3, move |what| {
            if what == "/vimp/files.json" {
                (200, list.as_bytes().to_vec())
            } else if what == path {
                (404, Vec::new())
            } else {
                (200, b"still available".to_vec())
            }
        });
        let result = fetch(&a, None, &d, |_, _, _| {}).unwrap();
        assert_eq!((result.fetched, result.changed, result.bytes), (1, 1, 15));
        assert!(!result.unsupported);
        assert!(!path_of(&d, &old).exists());
        assert_eq!(std::fs::read(path_of(&d, &keep)).unwrap(), b"still available");
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn restart_after_a_retry_still_defers_the_missing_file() {
        use std::sync::atomic::{AtomicUsize, Ordering};

        let d = tmp("reload-retry");
        let list = list_of(&[("old", b"retired file")]);
        let tries = AtomicUsize::new(0);
        let a = serve(3, move |what| {
            if what == "/vimp/files.json" {
                (200, list.as_bytes().to_vec())
            } else if tries.fetch_add(1, Ordering::Relaxed) == 0 {
                (503, Vec::new())
            } else {
                (404, Vec::new())
            }
        });
        let done = fetch(&a, None, &d, |_, _, _| {}).unwrap();
        assert_eq!((done.fetched, done.changed, done.bytes), (0, 1, 0));
        assert!(!path_of(&d, &sha256::sha256(b"retired file")).exists());
    }

    #[test]
    fn a_wrong_file_is_not_kept_and_an_older_server_is_left_alone() {
        let d = tmp("wrong");
        let list = list_of(&[("a.lua", b"A = 1")]);
        let a = serve(1 + TRIES as usize, move |p| {
            if p == "/vimp/files.json" { (200, list.clone().into_bytes()) } else { (200, b"evil".to_vec()) }
        });
        assert!(fetch(&a, None, &d, |_, _, _| {}).unwrap_err().contains("other bytes"));
        assert!(!path_of(&d, &sha256::sha256(b"A = 1")).exists());
        let a = serve(1, |_| (404, vec![]));
        assert!(fetch(&a, None, &d, |_, _, _| {}).unwrap().unsupported);
        let a = serve(1, |_| (401, vec![]));
        assert!(fetch(&a, Some("wrong"), &d, |_, _, _| {}).unwrap_err().contains("password"));
        // A cached file that went bad is dropped and not taken.
        let f = Listed { resource: "hud".into(), path: "a.lua".into(), sha: sha256::sha256(b"A = 1"), size: 5 };
        put(&d, &f.sha, b"A = 2").unwrap();
        assert!(!have(&d, &f));
        assert!(!path_of(&d, &f.sha).exists());
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn the_list_skips_what_it_cannot_take() {
        let ok = sha256::hex(&sha256::sha256(b"x"));
        let body = format!(
            r#"{{"files":[{{"resource":"r","path":"p","sha256":"{ok}","size":1}},{{"resource":"r","path":"q","sha256":"zz","size":1}},{{"resource":"r","path":"big","sha256":"{ok}","size":99999999}}]}}"#
        );
        let l = parse_list(&body).unwrap();
        assert_eq!(l.len(), 1);
        assert_eq!(l[0].path, "p");
        assert!(parse_list("[]").is_none());
    }

    #[test]
    fn trim_drops_the_oldest() {
        let d = tmp("trim");
        let old = sha256::sha256(b"old");
        put(&d, &old, &[0u8; 100]).unwrap();
        let p = path_of(&d, &old);
        let f = std::fs::OpenOptions::new().append(true).open(&p).unwrap();
        f.set_modified(std::time::UNIX_EPOCH + Duration::from_secs(1_000)).unwrap();
        put(&d, &sha256::sha256(b"new"), &[0u8; 100]).unwrap();
        trim(&d, 150);
        assert!(!p.exists());
        assert!(path_of(&d, &sha256::sha256(b"new")).exists());
        let _ = std::fs::remove_dir_all(&d);
    }
}
