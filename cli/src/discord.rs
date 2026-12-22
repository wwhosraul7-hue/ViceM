//! Discord Rich Presence: while the launcher is open, the player's Discord profile says they are on VI:MP, and while
//! they play, on which server, with a Join button that others can use.
//!
//! Discord's desktop app listens on a local named pipe, `\\.\pipe\discord-ipc-0` (up to `-9`). A frame there is
//! a little-endian u32 opcode, a little-endian u32 length and that many bytes of JSON. The launcher says HANDSHAKE
//! (opcode 0) with the application id, Discord answers READY, and each SET_ACTIVITY (opcode 1) replaces what the
//! profile shows. Closing the pipe takes the presence away. No account, token or secret is involved: the pipe only
//! exists on the player's own machine, and the application id is public.
//!
//! What is shown (Presence):
//! - the launcher open: "In the launcher";
//! - playing (a game the window started runs): the server's name, its players when known, how long, and a "Join"
//!   button to `https://vimp.app/join/<host>:<port>`, a page that opens `vimp://connect/<host>:<port>` (link.rs).
//!   Discord shows buttons to others only, never to the player themself. A server on a private or local address
//!   gets no button: nobody else could reach it.
//! - hosting from the Host server screen: "Hosting a server" and its name.
//!
//! Config `discord`: on (the default, no key), `private` (VI:MP, but never which server) or `off` (nothing is
//! sent and the pipe stays closed). `discord_app` replaces the application id (for tests or another app).

use std::net::Ipv4Addr;

/// VI:MP's Discord application (the one resources.vimp.app signs in with). Its name is what Discord shows as
/// "Playing ...". Public: it is in every Discord link that signs in with it.
pub const APP_ID: &str = "1581710184504361142";
/// The picture beside the presence: an https address Discord fetches itself (no art assets to upload).
pub const ICON: &str = "https://wwhosraul7-hue.github.io/ViceM/og-image.png";
/// ViceM official website shown on the Discord Rich Presence button.
pub const VICEM_URL: &str = "https://wwhosraul7-hue.github.io/ViceM/";
/// The page the Join button opens.
pub const JOIN_PAGE: &str = "https://vimp.app/join/";

/// What the profile shows.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Presence {
    /// The launcher is open and the player is not in a game.
    Launcher { since: u64 },
    /// In a game the launcher started.
    Playing {
        /// `host:port`, as the player joined it.
        addr: String,
        /// The server's name (what the list showed), if known.
        name: Option<String>,
        /// Players and room, when the server answered.
        players: Option<(u32, u32)>,
        since: u64,
        /// `private`: only "Playing", never the server.
        hide_server: bool,
    },
    /// Running a server from the Host server screen (and not playing).
    Hosting { name: String, since: u64, hide_server: bool },
}

/// A string as JSON.
fn js(s: &str) -> String {
    let mut out = String::with_capacity(s.len() + 2);
    out.push('"');
    for c in s.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            c if (c as u32) < 0x20 => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out.push('"');
    out
}

/// Discord takes 2 to 128 characters for details and state: shorter is padded, longer cut.
fn text(s: &str) -> String {
    let s: String = s.chars().filter(|c| !c.is_control()).collect::<String>().trim().chars().take(128).collect();
    if s.chars().count() < 2 {
        format!("{s:<2}")
    } else {
        s
    }
}

/// The Join button's address for a server, or None when others could not reach it (a private, local or odd
/// address). Only what link.rs accepts in a `vimp://` link goes in, so the page and the launcher read the same.
pub fn join_url(addr: &str) -> Option<String> {
    let addr = crate::link::server(&format!("vimp://{addr}"))?;
    let (host, _) = addr.rsplit_once(':')?;
    if let Ok(ip) = host.parse::<Ipv4Addr>() {
        if ip.is_private() || ip.is_loopback() || ip.is_link_local() || ip.is_unspecified() || ip.is_broadcast() || (ip.octets()[0] == 100 && (64..128).contains(&ip.octets()[1])) {
            return None;
        }
    } else if host == "localhost" || host.ends_with(".localhost") || host.ends_with(".local") || host.ends_with(".lan") || !host.contains('.') {
        return None;
    }
    Some(format!("{JOIN_PAGE}{addr}"))
}

/// The SET_ACTIVITY activity for a presence.
pub fn activity_json(p: &Presence) -> String {
    let assets = format!("\"assets\":{{\"large_image\":{},\"large_text\":\"ViceM Spatial\"}}", js(ICON));
    let vicem_btn = format!("{{\"label\":\"Get ViceM\",\"url\":{}}}", js(VICEM_URL));
    match p {
        Presence::Launcher { since } => {
            format!(
                "{{\"type\":0,\"details\":{},\"state\":{},\"timestamps\":{{\"start\":{since}}},{assets},\"buttons\":[{vicem_btn}]}}",
                js(&text("Browsing GTA VI Servers")),
                js(&text("ViceM Spatial Launcher"))
            )
        }
        Presence::Playing { hide_server: true, since, .. } => {
            format!(
                "{{\"type\":0,\"details\":{},\"state\":{},\"timestamps\":{{\"start\":{since}}},{assets},\"buttons\":[{vicem_btn}]}}",
                js(&text("Playing GTA VI")),
                js(&text("ViceM Spatial"))
            )
        }
        Presence::Playing { addr, name, players, since, hide_server: false } => {
            let name = name.as_deref().map(str::trim).filter(|n| !n.is_empty()).unwrap_or(addr);
            let details = format!("Playing on {name}");
            let state = match players.filter(|(_, max)| *max > 0) {
                Some((n, max)) => format!("{n}/{max} players · ViceM"),
                None => String::from("Playing on ViceM"),
            };
            let mut out = format!(
                "{{\"type\":0,\"details\":{},\"state\":{},\"timestamps\":{{\"start\":{since}}},{assets}",
                js(&text(&details)),
                js(&text(&state))
            );
            if let Some((n, max)) = players.filter(|(n, max)| *max > 0 && *n <= *max && *n > 0) {
                out.push_str(&format!(",\"party\":{{\"id\":{},\"size\":[{n},{max}]}}", js(&format!("vicem:{addr}"))));
            }
            if let Some(url) = join_url(addr) {
                out.push_str(&format!(",\"buttons\":[{{\"label\":\"Join Server\",\"url\":{}}},{vicem_btn}]", js(&url)));
            } else {
                out.push_str(&format!(",\"buttons\":[{vicem_btn}]"));
            }
            out.push('}');
            out
        }
        Presence::Hosting { name, since, hide_server } => {
            let state = if *hide_server { String::new() } else { format!(",\"state\":{}", js(&text(name))) };
            format!(
                "{{\"type\":0,\"details\":{}{state},\"timestamps\":{{\"start\":{since}}},{assets},\"buttons\":[{vicem_btn}]}}",
                js(&text("Hosting on ViceM"))
            )
        }
    }
}

/// One frame on the pipe: opcode, length, JSON.
pub fn frame(op: u32, json: &str) -> Vec<u8> {
    let mut out = Vec::with_capacity(8 + json.len());
    out.extend_from_slice(&op.to_le_bytes());
    out.extend_from_slice(&(json.len() as u32).to_le_bytes());
    out.extend_from_slice(json.as_bytes());
    out
}

/// The opcode and length of a frame's 8-byte header.
pub fn header(h: [u8; 8]) -> (u32, u32) {
    (u32::from_le_bytes([h[0], h[1], h[2], h[3]]), u32::from_le_bytes([h[4], h[5], h[6], h[7]]))
}

/// The SET_ACTIVITY command for this process (activity None: clear).
pub fn set_activity(pid: u32, activity: Option<&str>, nonce: u64) -> String {
    format!(
        "{{\"cmd\":\"SET_ACTIVITY\",\"args\":{{\"pid\":{pid},\"activity\":{}}},\"nonce\":\"{nonce}\"}}",
        activity.unwrap_or("null")
    )
}

/// The `discord` setting: on, private or off.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mode {
    On,
    Private,
    Off,
}

impl Mode {
    pub fn parse(v: Option<&str>) -> Mode {
        match v.map(str::trim) {
            Some("off") => Mode::Off,
            Some("private") => Mode::Private,
            _ => Mode::On,
        }
    }
}

#[cfg(windows)]
pub use win::Client;

#[cfg(not(windows))]
pub struct Client;

#[cfg(not(windows))]
impl Client {
    pub fn connect(_app_id: &str) -> Result<Client, String> {
        Err("Discord local IPC pipe is only available on Windows".into())
    }
    pub fn set(&mut self, _activity: Option<&str>) -> Result<(), String> {
        Ok(())
    }
}

#[cfg(windows)]
mod win {
    use super::{frame, header, set_activity};
    use std::fs::File;
    use std::io::{Read, Write};

    /// Opcodes.
    const HANDSHAKE: u32 = 0;
    const FRAME: u32 = 1;
    const CLOSE: u32 = 2;

    /// A connection to Discord's desktop app.
    pub struct Client {
        pipe: File,
        nonce: u64,
    }

    impl Client {
        /// Opens the first pipe Discord listens on and says hello. Err when Discord is not running (or not
        /// logged in, or refuses the application).
        pub fn connect(app_id: &str) -> Result<Client, String> {
            let mut last = String::from("Discord is not running");
            for i in 0..10 {
                let path = format!(r"\\.\pipe\discord-ipc-{i}");
                let pipe = match std::fs::OpenOptions::new().read(true).write(true).open(&path) {
                    Ok(p) => p,
                    Err(e) => {
                        if e.kind() != std::io::ErrorKind::NotFound {
                            last = format!("{path}: {e}");
                        }
                        continue;
                    }
                };
                let mut c = Client { pipe, nonce: 0 };
                c.send(HANDSHAKE, &format!("{{\"v\":1,\"client_id\":\"{}\"}}", app_id.trim()))?;
                let (op, body) = c.read()?;
                if op == FRAME && body.contains("\"READY\"") {
                    return Ok(c);
                }
                last = format!("Discord refused: {}", body.chars().take(200).collect::<String>());
            }
            Err(last)
        }

        fn send(&mut self, op: u32, json: &str) -> Result<(), String> {
            self.pipe.write_all(&frame(op, json)).map_err(|e| format!("Discord: {e}"))
        }

        fn read(&mut self) -> Result<(u32, String), String> {
            let mut h = [0u8; 8];
            self.pipe.read_exact(&mut h).map_err(|e| format!("Discord: {e}"))?;
            let (op, len) = header(h);
            if len > 64 * 1024 {
                return Err(format!("Discord: a frame of {len} bytes"));
            }
            let mut body = vec![0u8; len as usize];
            self.pipe.read_exact(&mut body).map_err(|e| format!("Discord: {e}"))?;
            if op == CLOSE {
                return Err(format!("Discord closed: {}", String::from_utf8_lossy(&body)));
            }
            Ok((op, String::from_utf8_lossy(&body).into_owned()))
        }

        /// Shows an activity (None: shows nothing). Err when Discord went away or refused it.
        pub fn set(&mut self, activity: Option<&str>) -> Result<(), String> {
            self.nonce += 1;
            self.send(FRAME, &set_activity(std::process::id(), activity, self.nonce))?;
            // Discord answers every command; an error comes back as evt ERROR.
            loop {
                let (_, body) = self.read()?;
                if body.contains(&format!("\"nonce\":\"{}\"", self.nonce)) {
                    return if body.contains("\"evt\":\"ERROR\"") {
                        Err(format!("Discord: {}", body.chars().take(300).collect::<String>()))
                    } else {
                        Ok(())
                    };
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn frames_are_opcode_length_json() {
        let f = frame(1, "{}");
        assert_eq!(f, [1, 0, 0, 0, 2, 0, 0, 0, b'{', b'}']);
        assert_eq!(header([1, 0, 0, 0, 2, 1, 0, 0]), (1, 258));
    }

    #[test]
    fn join_only_for_servers_others_can_reach() {
        assert_eq!(join_url("201.188.198.177:7788").as_deref(), Some("https://vimp.app/join/201.188.198.177:7788"));
        assert_eq!(join_url("Play.Example.com").as_deref(), Some("https://vimp.app/join/play.example.com:7788"));
        for addr in ["192.168.1.186:7789", "10.0.0.2:7788", "172.16.4.1:7788", "127.0.0.1:7788", "100.64.1.2:7788", "localhost:7788", "mypc:7788", "box.lan:7788"] {
            assert_eq!(join_url(addr), None, "{addr}");
        }
        // What a vimp:// link would refuse never becomes a button.
        for addr in ["a b:7788", "1.2.3.4:0", "1.2.3.4:7788/x", "\"--x\":1", ""] {
            assert_eq!(join_url(addr), None, "{addr}");
        }
    }

    #[test]
    fn playing_shows_the_server_its_players_and_a_join_button() {
        let p = Presence::Playing {
            addr: "201.188.198.177:7788".into(),
            name: Some("VI:MP \"Public\" #1".into()),
            players: Some((4, 32)),
            since: 1_800_000_000,
            hide_server: false,
        };
        assert_eq!(
            activity_json(&p),
            "{\"type\":0,\"details\":\"Playing on VI:MP \\\"Public\\\" #1\",\"state\":\"4/32 players · ViceM\",\"timestamps\":{\"start\":1800000000},\
             \"assets\":{\"large_image\":\"https://wwhosraul7-hue.github.io/ViceM/og-image.png\",\"large_text\":\"ViceM Spatial\"},\
             \"party\":{\"id\":\"vicem:201.188.198.177:7788\",\"size\":[4,32]},\
             \"buttons\":[{\"label\":\"Join Server\",\"url\":\"https://vimp.app/join/201.188.198.177:7788\"},{\"label\":\"Get ViceM\",\"url\":\"https://wwhosraul7-hue.github.io/ViceM/\"}]}"
        );
    }

    #[test]
    fn launcher_presence_shows_vicem_spatial_and_button() {
        let j = activity_json(&Presence::Launcher { since: 1_800_000_000 });
        assert!(j.contains("\"details\":\"Browsing GTA VI Servers\""), "{j}");
        assert!(j.contains("\"state\":\"ViceM Spatial Launcher\""), "{j}");
        assert!(j.contains("https://wwhosraul7-hue.github.io/ViceM/"), "{j}");
    }

    #[test]
    fn private_and_lan_servers_are_not_given_away() {
        let lan = Presence::Playing { addr: "192.168.1.186:7789".into(), name: None, players: Some((0, 32)), since: 1, hide_server: false };
        let j = activity_json(&lan);
        assert!(j.contains("\"details\":\"Playing on 192.168.1.186:7789\"") && !j.contains("Join Server") && !j.contains("party"), "{j}");
        let hidden = Presence::Playing { addr: "201.188.198.177:7788".into(), name: Some("Secret".into()), players: Some((3, 8)), since: 1, hide_server: true };
        let j = activity_json(&hidden);
        assert!(!j.contains("Secret") && !j.contains("201.188") && !j.contains("Join Server"), "{j}");
        let host = Presence::Hosting { name: "Alex's server".into(), since: 1, hide_server: true };
        assert!(!activity_json(&host).contains("Alex"));
    }

    /// Against the Discord app on this machine: `cargo test --release -p vimp -- --ignored discord_live`. Shows a
    /// playing presence for 15 seconds (VIMP_DISCORD_SECONDS), then clears it.
    #[cfg(windows)]
    #[test]
    #[ignore]
    fn discord_live() {
        let mut c = Client::connect(APP_ID).expect("Discord running and logged in");
        let p = Presence::Playing {
            addr: "201.188.198.177:7788".into(),
            name: Some("VI:MP Public Server #1 (Stable)".into()),
            players: Some((4, 32)),
            since: std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap().as_secs(),
            hide_server: false,
        };
        c.set(Some(&activity_json(&p))).expect("Discord takes the activity");
        let secs = std::env::var("VIMP_DISCORD_SECONDS").ok().and_then(|s| s.parse().ok()).unwrap_or(15u64).min(3600);
        std::thread::sleep(std::time::Duration::from_secs(secs));
        c.set(None).expect("cleared");
    }

    #[test]
    fn texts_fit_discords_limits() {
        assert_eq!(text("x"), "x ");
        assert_eq!(text(&"a".repeat(300)).chars().count(), 128);
        assert_eq!(text("line\nbreak"), "linebreak");
    }

    #[test]
    fn the_setting_reads_on_private_off() {
        assert_eq!(Mode::parse(None), Mode::On);
        assert_eq!(Mode::parse(Some("on")), Mode::On);
        assert_eq!(Mode::parse(Some("private")), Mode::Private);
        assert_eq!(Mode::parse(Some("off")), Mode::Off);
        assert_eq!(set_activity(7, None, 3), "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":7,\"activity\":null},\"nonce\":\"3\"}");
    }
}
