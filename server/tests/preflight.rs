use mlua::{Lua, Table, Value};
use std::{
    fs,
    net::{TcpListener, UdpSocket},
    path::{Path, PathBuf},
    process::Command,
};

struct Fixture(PathBuf);
impl Fixture {
    fn new(name: &str) -> Self {
        let root = std::env::temp_dir().join(format!("vimp-check-{}-{name}", std::process::id()));
        fs::create_dir(&root).unwrap();
        Self(root)
    }
}
impl Drop for Fixture {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn check(lua: &Lua, dir: &Path, args: &[&str], expected: i32) -> Table {
    let out = Command::new(env!("CARGO_BIN_EXE_vimp-server"))
        .current_dir(dir)
        .arg("check")
        .arg("--json")
        .args(args)
        .output()
        .unwrap();
    assert_eq!(out.status.code(), Some(expected), "{out:?}");
    assert!(out.stderr.is_empty(), "{:?}", out.stderr);
    let stdout = String::from_utf8(out.stdout).unwrap();
    assert_eq!(stdout.lines().count(), 1, "{stdout}");
    assert!(!stdout.contains("DO_NOT_PRINT"), "{stdout}");
    match vimp_server::luaval::json_decode(lua, &stdout).unwrap() {
        Value::Table(t) => t,
        _ => panic!("expected one JSON object"),
    }
}

fn status(t: &Table, key: &str) -> String {
    t.get::<Table>(key).unwrap().get("status").unwrap()
}

#[test]
fn effective_config_resources_no_start_or_secrets() {
    let lua = Lua::new();
    let f = Fixture::new("resources");
    let root = &f.0;
    fs::create_dir(root.join("cfg")).unwrap();
    for name in ["a", "b"] {
        fs::create_dir_all(root.join("chosen/[group]").join(name)).unwrap();
    }
    fs::write(root.join("cfg/server.cfg"), "exec settings.cfg\nensure a\n").unwrap();
    fs::write(root.join("cfg/settings.cfg"), "set vimp_resources absent\nsv_maxclients 50\nsv_password DO_NOT_PRINT\nendpoint_add_udp 127.0.0.1:0\nset sv_master 1\nset sv_masterUrl DO_NOT_PRINT\n").unwrap();
    fs::write(
        root.join("chosen/[group]/a/fxmanifest.lua"),
        "print('DO_NOT_PRINT')\nwarn('DO_NOT_PRINT')\ndependency 'b'\nserver_script 'server.lua'\n",
    )
    .unwrap();
    fs::write(
        root.join("chosen/[group]/a/server.lua"),
        "error('server scripts must not run')",
    )
    .unwrap();
    fs::write(
        root.join("chosen/[group]/b/fxmanifest.lua"),
        "fx_version 'cerulean'\n",
    )
    .unwrap();
    let t = check(
        &lua,
        root,
        &[
            "--cfg",
            "cfg/server.cfg",
            "--max",
            "12",
            "--resources",
            "chosen",
        ],
        0,
    );
    assert_eq!(status(&t, "config"), "loaded");
    assert_eq!(
        t.get::<Table>("config")
            .unwrap()
            .get::<usize>("max_players")
            .unwrap(),
        12
    );
    let names: Vec<String> = t
        .get::<Table>("resolved_resources")
        .unwrap()
        .sequence_values()
        .map(Result::unwrap)
        .collect();
    assert_eq!(names, ["b", "a"]);
    assert_eq!(status(&t, "tcp"), "bindable");
    assert_eq!(status(&t, "udp"), "bindable");
    assert_eq!(fs::read_dir(root).unwrap().count(), 2);
    assert_eq!(fs::read_dir(root.join("cfg")).unwrap().count(), 2); // no logs, keys, bans, DB
}

#[test]
fn bad_config_and_manifests_fail_without_disclosing_values() {
    let lua = Lua::new();
    let f = Fixture::new("errors");
    fs::write(f.0.join("server.cfg"), "exec does-not-exist.cfg").unwrap();
    let t = check(
        &lua,
        &f.0,
        &["--cfg", "server.cfg", "--bind", "127.0.0.1:0"],
        1,
    );
    assert_eq!(status(&t, "config"), "unreadable");
    fs::create_dir_all(f.0.join("resources/a")).unwrap();
    fs::write(
        f.0.join("resources/a/fxmanifest.lua"),
        "dependency 'a'\ndependency 'missing'\nserver_script 'absent.lua'\nerror('DO_NOT_PRINT')",
    )
    .unwrap();
    fs::write(f.0.join("server.cfg"), "ensure a").unwrap();
    let t = check(
        &lua,
        &f.0,
        &["--cfg", "server.cfg", "--bind", "127.0.0.1:0"],
        1,
    );
    let codes: Vec<String> = t
        .get::<Table>("problems")
        .unwrap()
        .sequence_values::<Table>()
        .map(|r| r.unwrap().get("code").unwrap())
        .collect();
    for code in [
        "invalid_manifest",
        "resource_not_found",
        "missing_declared_file",
        "dependency_cycle",
    ] {
        assert!(codes.iter().any(|s| s == code), "{codes:?}");
    }
}

#[test]
fn distinguishes_udp_and_tcp_bind_conflicts_and_releases_sockets() {
    let lua = Lua::new();
    let f = Fixture::new("ports");
    let udp = UdpSocket::bind("127.0.0.1:0").unwrap();
    let addr = udp.local_addr().unwrap().to_string();
    let parsed = check(&lua, &f.0, &["--bind", &addr], 1);
    assert_eq!(status(&parsed, "udp"), "address_in_use");
    assert_eq!(status(&parsed, "tcp"), "bindable");
    let tcp = TcpListener::bind(&addr).unwrap();
    drop(udp);
    let parsed = check(&lua, &f.0, &["--bind", &addr], 1);
    assert_eq!(status(&parsed, "tcp"), "address_in_use");
    assert_eq!(status(&parsed, "udp"), "bindable");
    drop(tcp);
    let parsed = check(&lua, &f.0, &["--bind", &addr], 0);
    assert_eq!(status(&parsed, "config"), "defaults");
    assert_eq!(
        parsed.get::<String>("public_reachability").unwrap(),
        "not_tested"
    );
}

#[test]
fn opt_in_health_bind_probe_detects_external_and_public_listener_collisions() {
    let lua = Lua::new();
    let f = Fixture::new("health");
    let reserved = TcpListener::bind("127.0.0.1:0").unwrap();
    let addr = reserved.local_addr().unwrap();
    let port = addr.port().to_string();
    let public = addr.to_string();

    let legacy = check(&lua, &f.0, &["--bind", "127.0.0.1:0"], 0);
    assert!(matches!(legacy.get::<Value>("health").unwrap(), Value::Nil));

    let busy = check(
        &lua,
        &f.0,
        &["--bind", "127.0.0.1:0", "--health-port", &port],
        1,
    );
    assert_eq!(status(&busy, "tcp"), "bindable");
    assert_eq!(status(&busy, "health"), "address_in_use");
    drop(reserved);

    let collision = check(&lua, &f.0, &["--bind", &public, "--health-port", &port], 1);
    assert_eq!(status(&collision, "tcp"), "bindable");
    assert_eq!(status(&collision, "health"), "address_in_use");

    let free = check(
        &lua,
        &f.0,
        &["--bind", "127.0.0.1:0", "--health-port", &port],
        0,
    );
    assert_eq!(status(&free, "health"), "bindable");
    assert_eq!(
        free.get::<Table>("health")
            .unwrap()
            .get::<String>("local_address")
            .unwrap(),
        public
    );
    assert!(
        TcpListener::bind(addr).is_ok(),
        "preflight never retains the listener"
    );
    assert_eq!(fs::read_dir(&f.0).unwrap().count(), 0);
}

#[test]
fn malformed_cli_is_usage_not_a_report() {
    let out = Command::new(env!("CARGO_BIN_EXE_vimp-server"))
        .args(["check", "--json", "--cfg"])
        .output()
        .unwrap();
    assert_eq!(out.status.code(), Some(2));
    assert!(out.stdout.is_empty());
    assert!(!out.stderr.is_empty());
}

fn write(root: &Path, rel: &str, text: &str) {
    let p = root.join(rel);
    fs::create_dir_all(p.parent().unwrap()).unwrap();
    fs::write(p, text).unwrap();
}

fn codes(t: &Table) -> Vec<String> {
    t.get::<Table>("resource_doctor")
        .unwrap()
        .get::<Table>("findings")
        .unwrap()
        .sequence_values::<Table>()
        .map(|r| r.unwrap().get("code").unwrap())
        .collect()
}

#[test]
fn doctor_finds_literal_conflicts_without_running_scripts_or_printing_symbols() {
    let lua = Lua::new();
    let f = Fixture::new("doctor");
    let root = &f.0;
    write(root, "server.cfg", "ensure a\nensure b");
    write(
        root,
        "resources/a/fxmanifest.lua",
        "server_script 'a.lua'\nclient_script 'client.lua'\nserver_export 'Listed'\n",
    );
    write(
        root,
        "resources/a/a.lua",
        r#"
error('DO_NOT_PRINT this file never runs')
RegisterCommand('DO_NOT_PRINT', function() end)
-- RegisterCommand('STRAY', function() end)
--[=[
exports('same', function() end)
]=]
local s = [=[RegisterCommand('STRAY', function() end)]=]
exports('same', function() end)
exports('same', function() end)
"#,
    );
    write(
        root,
        "resources/a/client.lua",
        "RegisterCommand('do_not_print', function() end)",
    );
    write(root, "resources/b/fxmanifest.lua", "server_script 'b.lua'");
    write(
        root,
        "resources/b/b.lua",
        r#"
RegisterCommand('do_not_print', function() end)
RegisterCommand(build_name(), function() end)
RegisterCommand('STRAY', function() end)
exports('same', function() end)
exports.a:Listed()
exports['a']:same()
exports.a:UnverifiedExport()
exports[lateProvider]:dynamicCall()
exports.missing:Call()
"#,
    );
    let args = ["--cfg", "server.cfg", "--bind", "127.0.0.1:0"];
    let unchanged = check(&lua, root, &args, 0);
    assert!(matches!(
        unchanged.get::<Value>("resource_doctor").unwrap(),
        Value::Nil
    ));
    let t = check(&lua, root, &[&args[..], &["--resource-doctor"]].concat(), 0);
    let doctor: Table = t.get("resource_doctor").unwrap();
    let r = codes(&t);
    assert_eq!(
        r,
        [
            "repeated_export_declaration",
            "possible_command_collision",
            "literal_export_not_verified",
            "literal_export_provider_not_resolved",
        ]
    );
    assert_eq!(doctor.get::<usize>("scanned_script_sides").unwrap(), 3);
    assert_eq!(doctor.get::<usize>("unresolved_dynamic_sites").unwrap(), 2);
    let collision = doctor
        .get::<Table>("findings")
        .unwrap()
        .get::<Table>(2)
        .unwrap();
    let site: Table = collision.get("location").unwrap();
    let other: Table = collision.get("other").unwrap();
    assert_eq!(site.get::<String>("file").unwrap(), "b.lua");
    assert_eq!(site.get::<usize>("line").unwrap(), 2);
    assert_eq!(site.get::<String>("side").unwrap(), "server");
    assert_eq!(other.get::<String>("resource").unwrap(), "a");
    assert_eq!(other.get::<usize>("line").unwrap(), 3);
    assert_eq!(fs::read_dir(root).unwrap().count(), 2);
}

#[test]
fn doctor_fails_packaging_errors_and_separates_advisory_dependencies() {
    let lua = Lua::new();
    let f = Fixture::new("doctor-pack");
    let root = &f.0;
    write(root, "server.cfg", "ensure a\nensure b");
    write(
        root,
        "resources/a/fxmanifest.lua",
        "server_scripts {'@b/real.lua', '@b/missing.lua'}",
    );
    write(
        root,
        "resources/b/fxmanifest.lua",
        "files {'Ui.css','ui.css','img/*.png'}",
    );
    write(root, "resources/b/Ui.css", "color: red");
    write(root, "resources/b/ui.css", "color: blue");
    write(
        root,
        "resources/b/real.lua",
        "error('DO_NOT_PRINT this external script is not run')",
    );
    let t = check(
        &lua,
        root,
        &[
            "--cfg",
            "server.cfg",
            "--bind",
            "127.0.0.1:0",
            "--resource-doctor",
        ],
        1,
    );
    assert_eq!(
        codes(&t),
        [
            "shared_script_without_direct_dependency",
            "shared_script_missing",
            "package_case_collision",
            "unmatched_manifest_glob",
        ]
    );
    assert!(!t.get::<bool>("ok").unwrap());
}

#[cfg(unix)]
#[test]
fn doctor_does_not_scan_a_declared_file_outside_its_resource() {
    let lua = Lua::new();
    let f = Fixture::new("doctor-boundary");
    let root = &f.0;
    write(root, "server.cfg", "ensure a");
    write(
        root,
        "resources/a/fxmanifest.lua",
        "client_script 'linked.lua'",
    );
    write(
        root,
        "outside.lua",
        "RegisterCommand('DO_NOT_PRINT', function() end)",
    );
    std::os::unix::fs::symlink(
        root.join("outside.lua"),
        root.join("resources/a/linked.lua"),
    )
    .unwrap();
    let t = check(
        &lua,
        root,
        &[
            "--cfg",
            "server.cfg",
            "--bind",
            "127.0.0.1:0",
            "--resource-doctor",
        ],
        1,
    );
    let d: Table = t.get("resource_doctor").unwrap();
    assert_eq!(codes(&t), ["package_path_not_regular_or_outside_resource"]);
    assert_eq!(d.get::<usize>("scanned_script_sides").unwrap(), 0);
    assert_eq!(d.get::<usize>("skipped_script_sides").unwrap(), 1);
}

#[test]
fn doctor_reports_unshipped_client_includes_and_bounds_lua_scan() {
    let lua = Lua::new();
    let f = Fixture::new("doctor-client");
    let root = &f.0;
    write(root, "server.cfg", "ensure a\nensure b");
    write(
        root,
        "resources/a/fxmanifest.lua",
        "dependency 'b'\nshared_script '@b/local.lua'\nserver_scripts {'huge.lua','env.js'}",
    );
    write(root, "resources/a/huge.lua", &" ".repeat(512 * 1024 + 1));
    write(
        root,
        "resources/a/env.js",
        "throw new Error('DO_NOT_PRINT');",
    );
    write(root, "resources/b/fxmanifest.lua", "files {'local.lua'}");
    write(root, "resources/b/local.lua", "error('DO_NOT_PRINT')");
    let t = check(
        &lua,
        root,
        &[
            "--cfg",
            "server.cfg",
            "--bind",
            "127.0.0.1:0",
            "--resource-doctor",
        ],
        1,
    );
    let d: Table = t.get("resource_doctor").unwrap();
    assert_eq!(codes(&t), ["client_shared_script_not_packaged"]);
    assert_eq!(d.get::<usize>("scanned_script_sides").unwrap(), 0);
    assert_eq!(d.get::<usize>("skipped_script_sides").unwrap(), 4);
}
