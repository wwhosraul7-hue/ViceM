//! Read-only deployment preflight. This runs before any normal host startup side effects.
use super::{resource_root, Config, Opts};
use std::net::{SocketAddr, TcpListener, UdpSocket};
use std::path::Path;
use vimp_server::{http::esc, observability, resources};

struct Probe {
    address: Option<SocketAddr>,
    error: Option<std::io::ErrorKind>,
}

impl Probe {
    fn from(result: std::io::Result<SocketAddr>) -> Self {
        match result {
            Ok(address) => Self {
                address: Some(address),
                error: None,
            },
            Err(error) => Self {
                address: None,
                error: Some(error.kind()),
            },
        }
    }

    fn status(&self) -> &'static str {
        use std::io::ErrorKind::*;
        match self.error {
            None => "bindable",
            Some(AddrInUse) => "address_in_use",
            Some(PermissionDenied) => "permission_denied",
            Some(AddrNotAvailable) => "address_not_available",
            Some(_) => "bind_failed",
        }
    }

    fn json(&self) -> String {
        let address = self
            .address
            .map(|a| esc(&a.to_string()))
            .unwrap_or_else(|| "null".into());
        format!(
            r#"{{"status":{},"local_address":{address}}}"#,
            esc(self.status())
        )
    }
}

pub(super) fn run(bind: &str, cfg: &Config, opts: &Opts, notices: usize) -> i32 {
    let mut problems: Vec<(Option<String>, &'static str)> = Vec::new();
    let mut resolved = Vec::new();
    let mut root = None;
    let mut doctor = opts
        .resource_doctor
        .then(super::resource_doctor::Report::default);
    let config_status = match (opts.cfg_path.as_deref(), opts.cfg.as_ref()) {
        (None, _) => "defaults",
        (Some(_), None) => {
            problems.push((None, "cfg_or_include_unreadable"));
            "unreadable"
        }
        (Some(path), Some(parsed)) => {
            let dir = resource_root(opts, Path::new(path));
            if (!parsed.start.is_empty() || opts.resources.is_some()) && !dir.is_dir() {
                problems.push((None, "resources_directory_missing"));
            }
            let loaded = resources::inspect(parsed, &dir, &mut |resource, code| {
                let problem = (Some(resource.to_owned()), code);
                if !problems.contains(&problem) {
                    problems.push(problem);
                }
            });
            if opts.resource_doctor {
                doctor = Some(super::resource_doctor::inspect(&dir, &loaded.resources));
            }
            resolved = loaded.resources.into_iter().map(|r| r.name).collect();
            root = Some(dir);
            "loaded"
        }
    };

    // Same bind semantics as startup. Inspect only the local sockets and drop them immediately:
    // never accept TCP, read UDP, contact the masterlist, or reserve a port until the real start.
    let udp = Probe::from(UdpSocket::bind(bind).and_then(|s| s.local_addr()));
    let public_listener = TcpListener::bind(bind);
    // Keep the public TCP listener bound until after the loopback bind, as at runtime.
    let health = opts
        .health_port
        .map(|port| Probe::from(observability::probe_bind(port)));
    let tcp = Probe::from(public_listener.and_then(|s| s.local_addr()));
    let ok = problems.is_empty()
        && !doctor.as_ref().is_some_and(|d| d.failed())
        && udp.error.is_none()
        && tcp.error.is_none()
        && health.as_ref().is_none_or(|p| p.error.is_none());
    // Echo only a validated numeric endpoint; malformed values may contain arbitrary text.
    let endpoint = bind.parse::<SocketAddr>().ok();
    if opts.json {
        let optional = |s: Option<&str>| s.map(esc).unwrap_or_else(|| "null".into());
        let problem_json: Vec<_> = problems
            .iter()
            .map(|(r, code)| {
                format!(
                    r#"{{"code":{},"resource":{}}}"#,
                    esc(code),
                    optional(r.as_deref())
                )
            })
            .collect();
        let health_json = health
            .as_ref()
            .map_or_else(String::new, |p| format!(r#","health":{}"#, p.json()));
        println!(
            concat!(
                r#"{{"schema_version":1,"ok":{},"config":{{"status":{},"path":{},"notices":{},"max_players":{},"tick_hz":{}}},"#,
                r#""configured_socket_address":{},"resource_root":{},"resolved_resources":[{}],"problems":[{}],"#,
                r#""udp":{},"tcp":{}{},"public_reachability":"not_tested"{}}}"#
            ),
            ok,
            esc(config_status),
            optional(opts.cfg_path.as_deref()),
            notices,
            cfg.max,
            cfg.tick_hz,
            optional(endpoint.map(|a| a.to_string()).as_deref()),
            optional(root.as_deref().map(|p| p.to_string_lossy()).as_deref()),
            resolved
                .iter()
                .map(|r| esc(r))
                .collect::<Vec<_>>()
                .join(","),
            problem_json.join(","),
            udp.json(),
            tcp.json(),
            health_json,
            doctor.as_ref().map_or(String::new(), |d| format!(
                r#","resource_doctor":{}"#,
                d.json()
            ))
        );
    } else {
        println!(
            "Preflight: {} (local only; public reachability not tested).",
            if ok { "passed" } else { "failed" }
        );
        println!(
            "Config: {config_status}; {} player slots, {} Hz, {notices} config notice(s).",
            cfg.max, cfg.tick_hz
        );
        if let Some(addr) = endpoint {
            println!("Configured endpoint: {addr}");
        }
        if let Some(dir) = root {
            println!(
                "Resources: {} resolved in {}",
                resolved.len(),
                dir.display()
            );
        }
        for (resource, code) in problems {
            println!(
                "Problem: {code}{}",
                resource.map(|r| format!(" ({r})")).unwrap_or_default()
            );
        }
        if let Some(doctor) = &doctor {
            doctor.print();
        }
        for (protocol, p) in [
            ("UDP", Some(udp)),
            ("TCP", Some(tcp)),
            ("Health TCP", health),
        ] {
            let Some(p) = p else { continue };
            println!(
                "{protocol}: {}{}",
                p.status(),
                p.address.map(|a| format!(" ({a})")).unwrap_or_default()
            );
        }
    }
    if ok {
        0
    } else {
        1
    }
}
