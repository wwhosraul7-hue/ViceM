use std::net::UdpSocket;
use std::process::Command;
use vimp_proto::Msg;

fn bot() -> Command {
    Command::new(env!("CARGO_BIN_EXE_vimp-bot"))
}

#[test]
fn lists_legacy_and_optional_lanes() {
    let output = bot().arg("--list-lanes").output().unwrap();
    assert!(output.status.success());
    let stdout = String::from_utf8(output.stdout).unwrap();
    assert_eq!(stdout.lines().count(), 29);
    for name in ["walk", "shoot", "turn", "reload", "teleport", "ambulance", "doors", "dirt", "tyrewindow", "park"] {
        assert!(stdout.lines().any(|line| line == name));
    }
}

#[test]
fn rejects_ambiguous_selection_before_networking() {
    for args in [
        ["--synctest", "--count", "1"],
        ["--lanes", "shoot", "--scripts"],
        ["--synctest", "--lanes", "nonexistent"],
        ["--synctest", "--lanes", "melee"],
    ] {
        let output = bot().args(args).output().unwrap();
        assert_eq!(output.status.code(), Some(2), "{args:?}");
    }
}

#[test]
fn shoot_selection_joins_with_exactly_one_bot_name() {
    let socket = UdpSocket::bind("127.0.0.1:0").unwrap();
    let mut child = bot().args([
        "--server", &socket.local_addr().unwrap().to_string(),
        "--lanes", "shoot", "--synctest", "--seconds", "1",
    ]).spawn().unwrap();
    assert!(child.wait().unwrap().success());
    socket.set_nonblocking(true).unwrap();
    let mut names = std::collections::BTreeSet::new();
    let mut buf = [0; 1200];
    while let Ok((n, _)) = socket.recv_from(&mut buf) {
        if let Some(Msg::Hello { name, .. }) = Msg::decode(&buf[..n]) {
            names.insert(name);
        }
    }
    assert_eq!(names, ["sync-shoot".to_owned()].into_iter().collect());
}
