//! Start the actual server binary: the observer lives on a separate listener and only returns aggregate state.

use std::fs;
use std::io::{Read, Write};
use std::net::{TcpListener, TcpStream, UdpSocket};
use std::path::PathBuf;
use std::process::{Child, Command, Stdio};
use std::thread;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

struct Server {
    process: Child,
    root: PathBuf,
}

impl Drop for Server {
    fn drop(&mut self) {
        let _ = self.process.kill();
        let _ = self.process.wait();
        let _ = fs::remove_dir_all(&self.root);
    }
}

fn response(port: u16, request: &str) -> std::io::Result<String> {
    let mut conn = TcpStream::connect(("127.0.0.1", port))?;
    conn.set_read_timeout(Some(Duration::from_millis(500)))?;
    write!(conn, "{request} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\n\r\n")?;
    let mut out = String::new();
    conn.read_to_string(&mut out)?;
    Ok(out)
}

fn wait_for(port: u16, request: &str, condition: impl Fn(&str) -> bool) -> String {
    let until = Instant::now() + Duration::from_secs(6);
    loop {
        let got = response(port, request);
        if let Ok(s) = got.as_deref() {
            if condition(s) { return s.to_string() }
        }
        assert!(Instant::now() < until, "{request}: {got:?}");
        thread::sleep(Duration::from_millis(40));
    }
}

#[test]
fn real_server_observer_is_read_only_and_aggregates_the_running_runtime() {
    let (udp, game_tcp) = loop {
        let udp = UdpSocket::bind(("127.0.0.1", 0)).unwrap();
        if let Ok(tcp) = TcpListener::bind(udp.local_addr().unwrap()) {
            break (udp, tcp);
        }
    };
    let health_tcp = TcpListener::bind(("127.0.0.1", 0)).unwrap();
    let game_port = game_tcp.local_addr().unwrap().port();
    let health_port = health_tcp.local_addr().unwrap().port();
    let unique = SystemTime::now().duration_since(UNIX_EPOCH).unwrap().as_nanos();
    let root = std::env::temp_dir().join(format!("vimp-health-{}-{unique}", std::process::id()));
    let name = "observer-private-resource-sentinel";
    let res = root.join("resources").join(name);
    fs::create_dir_all(&res).unwrap();
    fs::write(res.join("fxmanifest.lua"), "fx_version 'cerulean'\nserver_script 'main.lua'").unwrap();
    fs::write(res.join("main.lua"), "CreateThread(function() while true do Wait(0) end end)").unwrap();
    fs::write(root.join("server.cfg"), format!("sv_master 0\nset sv_password observer-password-sentinel\nsets sv_hostname observer-hostname-sentinel\nensure {name}\n")).unwrap();
    drop((udp, game_tcp, health_tcp));
    let process = Command::new(env!("CARGO_BIN_EXE_vimp-server"))
        .current_dir(&root)
        .args(["--bind", &format!("127.0.0.1:{game_port}"), "--health-port", &health_port.to_string(), "--cfg", "server.cfg"])
        .stdin(Stdio::piped()).stdout(Stdio::null()).stderr(Stdio::null()).spawn().unwrap();
    let mut server = Server { process, root };
    let health = wait_for(health_port, "GET /healthz", |s| s.starts_with("HTTP/1.1 200"));
    assert!(health.contains("\"resources\":1"), "{health}");
    for secret in [name, "observer-password-sentinel", "observer-hostname-sentinel", "main.lua"] {
        assert!(!health.contains(secret), "{health}");
    }
    let info = wait_for(game_port, "GET /info.json", |s| s.starts_with("HTTP/1.1 200"));
    assert!(info.contains(name) && info.contains("observer-hostname-sentinel"), "{info}");
    assert!(response(game_port, "GET /healthz").unwrap().starts_with("HTTP/1.1 404"));
    assert!(response(health_port, "GET /players.json").unwrap().starts_with("HTTP/1.1 404"));

    let stdin = server.process.stdin.as_mut().unwrap();
    stdin.write_all(b"profiler record 160\n").unwrap();
    stdin.flush().unwrap();
    wait_for(health_port, "GET /healthz", |s| s.contains("\"profiler_recording\":true"));
    assert!(response(health_port, "POST /healthz").unwrap().starts_with("HTTP/1.1 404"));
}
