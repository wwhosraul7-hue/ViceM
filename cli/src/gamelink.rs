//! The player's Discord account, proven to the servers they join (docs/DISCORD.md).
//!
//! Linking, once per PC (Settings > Discord account): the launcher listens on a port of 127.0.0.1 and opens
//! `<hub>/auth/game?port=&state=` in the browser. The player signs in with Discord there and presses Link; the hub
//! sends the browser back to `http://127.0.0.1:<port>/vimp-link?token=&state=&name=`, and the token is kept in
//! `%LOCALAPPDATA%\VIMP\discord-link.txt` (with the Discord name, to show).
//!
//! Joining: before the game starts, `pass_for` trades the token for a pass made for that server's address only, and
//! the game says it at the end of HELLO (VIMP_DISCORD_PASS). The server asks the hub whose it is. A pass only works
//! from the address it was made for, so a server that got one cannot use it anywhere else.
//!
//! Std only: Windows' own curl.exe talks to the hub, as for updates.

use std::io::{Read, Write};
use std::net::TcpListener;
use std::path::PathBuf;
use std::time::{Duration, Instant};

use crate::update::{self, Json};

/// How long the browser has to come back.
const LINK_WAIT: Duration = Duration::from_secs(300);

fn file() -> Option<PathBuf> {
    std::env::var_os("LOCALAPPDATA").map(|d| PathBuf::from(d).join("VIMP").join("discord-link.txt"))
}

fn hex64(s: &str) -> bool {
    s.len() == 64 && s.bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}

/// The token and the Discord name this PC is linked with, if it is.
pub fn linked() -> Option<(String, String)> {
    let text = std::fs::read_to_string(file()?).ok()?;
    let mut lines = text.lines();
    let token = lines.next()?.trim().to_string();
    let name = lines.next().unwrap_or("").trim().to_string();
    hex64(&token).then_some((token, name))
}

fn keep(token: &str, name: &str) -> Result<(), String> {
    let f = file().ok_or("no LOCALAPPDATA")?;
    if let Some(d) = f.parent() {
        let _ = std::fs::create_dir_all(d);
    }
    std::fs::write(&f, format!("{token}\n{name}\n")).map_err(|e| format!("could not keep the link in {}: {e}", f.display()))
}

fn forget() {
    if let Some(f) = file() {
        let _ = std::fs::remove_file(f);
    }
}

/// 32 hex digits nobody can guess (std's hash keys are seeded from the system's random numbers).
fn state() -> String {
    use std::hash::{BuildHasher, Hasher};
    let mut out = String::new();
    for i in 0..2u64 {
        let mut h = std::collections::hash_map::RandomState::new().build_hasher();
        h.write_u64(i);
        h.write_u128(Instant::now().elapsed().as_nanos());
        h.write_u32(std::process::id());
        out.push_str(&format!("{:016x}", h.finish()));
    }
    out
}

/// One query value of a request line ("GET /vimp-link?a=1&b=2 HTTP/1.1").
fn query(line: &str, key: &str) -> Option<String> {
    let path = line.split_whitespace().nth(1)?;
    let q = path.split_once('?')?.1;
    q.split('&').find_map(|kv| kv.split_once('=').filter(|(k, _)| *k == key).map(|(_, v)| unescape(v)))
}

fn unescape(s: &str) -> String {
    let b = s.as_bytes();
    let mut out = Vec::new();
    let mut i = 0;
    while i < b.len() {
        match b[i] {
            b'+' => out.push(b' '),
            b'%' if i + 2 < b.len() => {
                match u8::from_str_radix(std::str::from_utf8(&b[i + 1..i + 3]).unwrap_or("x"), 16) {
                    Ok(v) => {
                        out.push(v);
                        i += 2;
                    }
                    Err(_) => out.push(b'%'),
                }
            }
            c => out.push(c),
        }
        i += 1;
    }
    String::from_utf8_lossy(&out).into_owned()
}

const DONE_PAGE: &str = "<!doctype html><meta charset=utf-8><title>VI:MP</title><body style=\"font-family:system-ui;background:#0f0f14;\
color:#eee;display:grid;place-items:center;height:100vh;margin:0\"><div><h1>VI:MP is linked to Discord</h1><p>You can close this tab \
and go back to the launcher.</p></div>";

/// Links this PC: opens the browser and waits (LINK_WAIT at most) for it to come back. The Discord name.
pub fn link(hub: &str, open_in_browser: impl FnOnce(&str) -> bool) -> Result<String, String> {
    let listener = TcpListener::bind("127.0.0.1:0").map_err(|e| format!("could not listen on this PC ({e})"))?;
    let port = listener.local_addr().map_err(|e| e.to_string())?.port();
    listener.set_nonblocking(true).map_err(|e| e.to_string())?;
    let st = state();
    let url = format!("{hub}/auth/game?port={port}&state={st}");
    if !open_in_browser(&url) {
        return Err(format!("could not open {url}"));
    }
    let until = Instant::now() + LINK_WAIT;
    while Instant::now() < until {
        let mut s = match listener.accept() {
            Ok((s, _)) => s,
            Err(e) if e.kind() == std::io::ErrorKind::WouldBlock => {
                std::thread::sleep(Duration::from_millis(100));
                continue;
            }
            Err(e) => return Err(e.to_string()),
        };
        let _ = s.set_nonblocking(false);
        let _ = s.set_read_timeout(Some(Duration::from_secs(5)));
        let mut buf = vec![0u8; 4096];
        let n = s.read(&mut buf).unwrap_or(0);
        let req = String::from_utf8_lossy(&buf[..n]).to_string();
        let line = req.lines().next().unwrap_or("");
        let ours = line.starts_with("GET /vimp-link?") && query(line, "state").as_deref() == Some(st.as_str());
        let token = query(line, "token").filter(|t| hex64(t));
        let (Some(token), true) = (token, ours) else {
            let _ = s.write_all(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            continue;
        };
        let name: String = query(line, "name").unwrap_or_default().chars().filter(|c| !c.is_control()).take(48).collect();
        let _ = s.write_all(
            format!(
                "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{DONE_PAGE}",
                DONE_PAGE.len()
            )
            .as_bytes(),
        );
        keep(&token, &name)?;
        return Ok(name);
    }
    Err("the browser did not come back in 5 minutes: try again".into())
}

fn post(hub: &str, path: &str, body: &str) -> Option<(u16, String)> {
    let local = hub.starts_with("http://127.0.0.1") || hub.starts_with("http://localhost");
    let proto = if local { "=http,https" } else { "=https" };
    let out = update::tool("curl")
        .args(["-sS", "-4", "--max-time", "6", "--proto", proto, "-X", "POST", "-H", "Content-Type: application/json", "-A"])
        .arg(format!("VI-MP-launcher/{}", update::current()))
        .args(["--data-binary", "@-", "-w", "\n%{http_code}", "--url"])
        .arg(format!("{hub}{path}"))
        .stdin(std::process::Stdio::piped())
        .stdout(std::process::Stdio::piped())
        .stderr(std::process::Stdio::null())
        .spawn()
        .ok()
        .and_then(|mut c| {
            if let Some(mut i) = c.stdin.take() {
                let _ = i.write_all(body.as_bytes());
            }
            c.wait_with_output().ok()
        })?;
    let text = String::from_utf8_lossy(&out.stdout).to_string();
    let (body, code) = text.rsplit_once('\n')?;
    Some((code.trim().parse().ok()?, body.to_string()))
}

/// VIMP_DISCORD_PASS for the game ("<server>|<pass>"), when this PC is linked and the hub made one for `server`.
pub fn pass_for(hub: &str, server: &str) -> Option<String> {
    let (token, name) = linked()?;
    let esc = |s: &str| s.replace('\\', "\\\\").replace('"', "\\\"");
    let (code, body) = post(hub, "/api/game/pass", &format!("{{\"token\":\"{token}\",\"server\":\"{}\"}}", esc(server.trim())))?;
    if code == 401 {
        // The hub does not know this link any more (unlinked from another place): forget it.
        forget();
        return None;
    }
    let j = Json::parse(&body)?;
    let pass = j.str("pass").filter(|p| hex64(p))?.to_string();
    if let Some(n) = j.get("user").and_then(|u| u.str("name")).filter(|n| *n != name) {
        let _ = keep(&token, n);
    }
    Some(format!("{}|{pass}", server.trim()))
}

/// Unlinks this PC, here and at the hub.
pub fn unlink(hub: &str) {
    if let Some((token, _)) = linked() {
        let _ = post(hub, "/api/game/unlink", &format!("{{\"token\":\"{token}\"}}"));
    }
    forget();
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_the_way_back() {
        let line = "GET /vimp-link?token=ab&state=cd&name=Ana%20M%C3%A1rquez+x HTTP/1.1";
        assert_eq!(query(line, "token").as_deref(), Some("ab"));
        assert_eq!(query(line, "name").as_deref(), Some("Ana Márquez x"));
        assert_eq!(query(line, "nope"), None);
        assert_eq!(unescape("100%"), "100%");
        assert_eq!(unescape("%zz"), "%zz");
        let a = state();
        assert!(a.len() == 32 && a != state());
        assert!(hex64(&"ab".repeat(32)) && !hex64(&"AB".repeat(32)) && !hex64("ab"));
    }
}
