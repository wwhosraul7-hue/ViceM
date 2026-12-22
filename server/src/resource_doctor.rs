//! Advisory Lua resource analysis. Script bodies are read as text, never executed.
use std::{
    collections::{BTreeMap, BTreeSet},
    fs::File,
    io::Read,
    path::{Component, Path, PathBuf},
};
use vimp_server::{
    http::esc,
    resources::{expand, Resource},
};

const FILE_BYTES: u64 = 512 * 1024;
const TOTAL_BYTES: u64 = 16 * 1024 * 1024;
const FINDINGS: usize = 256;
const OBSERVATIONS: usize = 32_768;
const GLOBS: usize = 128;

#[derive(Clone)]
struct Site {
    resource: String,
    file: Option<String>,
    line: Option<usize>,
    side: &'static str,
}

impl Site {
    fn new(r: &Resource, file: Option<&str>, line: Option<usize>, side: &'static str) -> Self {
        Self {
            resource: r.name.clone(),
            file: file.map(str::to_owned),
            line,
            side,
        }
    }
    fn manifest(r: &Resource, side: &'static str) -> Self {
        let name = if r.dir.join("fxmanifest.lua").is_file() {
            "fxmanifest.lua"
        } else {
            "__resource.lua"
        };
        Self::new(r, Some(name), None, side)
    }

    fn json(&self) -> String {
        format!(
            r#"{{"resource":{},"file":{},"line":{},"side":{}}}"#,
            esc(&self.resource),
            self.file.as_deref().map_or("null".into(), esc),
            self.line.map_or("null".into(), |n| n.to_string()),
            esc(self.side)
        )
    }
}

struct Finding {
    code: &'static str,
    error: bool,
    site: Site,
    other: Option<Site>,
}

#[derive(Default)]
pub(super) struct Report {
    findings: Vec<Finding>,
    errors: usize,
    scanned: usize,
    unknown: usize,
    skipped: usize,
    truncated: bool,
}

impl Report {
    fn add(&mut self, code: &'static str, error: bool, site: Site, other: Option<Site>) {
        self.errors += usize::from(error);
        if self.findings.len() < FINDINGS {
            self.findings.push(Finding {
                code,
                error,
                site,
                other,
            });
        } else {
            self.truncated = true;
        }
    }
    pub(super) fn failed(&self) -> bool {
        self.errors > 0
    }
    pub(super) fn json(&self) -> String {
        let items: Vec<_> = self
            .findings
            .iter()
            .map(|f| {
                format!(
                    r#"{{"code":{},"severity":{},"location":{},"other":{}}}"#,
                    esc(f.code),
                    esc(if f.error { "error" } else { "advisory" }),
                    f.site.json(),
                    f.other.as_ref().map_or("null".into(), Site::json)
                )
            })
            .collect();
        format!(
            r#"{{"scanned_script_sides":{},"unresolved_dynamic_sites":{},"skipped_script_sides":{},"truncated":{},"findings":[{}]}}"#,
            self.scanned,
            self.unknown,
            self.skipped,
            self.truncated,
            items.join(",")
        )
    }
    pub(super) fn print(&self) {
        println!("Resource Doctor: {} Lua script/side scans; {} dynamic sites, {} skipped, {} package errors.",
            self.scanned, self.unknown, self.skipped, self.errors);
        for f in &self.findings {
            // JSON quoting also keeps embedded control characters out of a terminal line.
            println!(
                "{}: {} {}",
                if f.error { "Error" } else { "Advisory" },
                f.code,
                f.site.json()
            );
            if let Some(other) = &f.other {
                println!("  Also at {}", other.json());
            }
        }
        if self.truncated {
            println!("Additional findings omitted (report limit).");
        }
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Kind<'a> {
    Id(&'a str),
    Str(Option<&'a str>),
    P(u8),
}
#[derive(Clone, Copy)]
struct Token<'a> {
    kind: Kind<'a>,
    line: usize,
}

fn long_open(b: &[u8], at: usize) -> Option<(usize, usize)> {
    if b.get(at) != Some(&b'[') {
        return None;
    }
    let mut j = at + 1;
    while b.get(j) == Some(&b'=') {
        j += 1;
    }
    (b.get(j) == Some(&b'[')).then_some((j - at - 1, j + 1))
}

fn skip_long(b: &[u8], mut i: usize, n: usize, line: &mut usize) -> usize {
    while i < b.len() {
        if b[i] == b']'
            && i + n + 1 < b.len()
            && b[i + n + 1] == b']'
            && b[i + 1..i + n + 1].iter().all(|&c| c == b'=')
        {
            return i + n + 2;
        }
        if b[i] == b'\n' {
            *line += 1;
        }
        i += 1;
    }
    i
}

fn lex(s: &str) -> Vec<Token<'_>> {
    let b = s.as_bytes();
    let (mut i, mut line) = (0, 1);
    let mut out = Vec::new();
    while i < b.len() {
        let c = b[i];
        if c.is_ascii_whitespace() {
            if c == b'\n' {
                line += 1;
            }
            i += 1;
            continue;
        }
        if c == b'-' && b.get(i + 1) == Some(&b'-') {
            i += 2;
            if let Some((n, rest)) = long_open(b, i) {
                i = skip_long(b, rest, n, &mut line);
            } else {
                while i < b.len() && b[i] != b'\n' {
                    i += 1;
                }
            }
            continue;
        }
        let at = line;
        let kind = if matches!(c, b'\'' | b'"' | b'`') {
            i += 1;
            let start = i;
            let mut literal = c != b'`';
            while i < b.len() && b[i] != c {
                if b[i] == b'\\' {
                    literal = false;
                    i += 1;
                    if i == b.len() {
                        break;
                    }
                }
                if b[i] == b'\n' {
                    line += 1;
                    literal = false;
                }
                i += 1;
            }
            let val = (literal && i < b.len()).then(|| &s[start..i]);
            if i < b.len() {
                i += 1;
            }
            Kind::Str(val)
        } else if let Some((n, rest)) = long_open(b, i) {
            i = skip_long(b, rest, n, &mut line);
            Kind::Str(None)
        } else if c.is_ascii_alphabetic() || c == b'_' {
            let start = i;
            i += 1;
            while b
                .get(i)
                .is_some_and(|&x| x.is_ascii_alphanumeric() || x == b'_')
            {
                i += 1;
            }
            Kind::Id(&s[start..i])
        } else {
            i += 1;
            Kind::P(c)
        };
        out.push(Token { kind, line: at });
    }
    out
}

fn symbol(s: &str) -> bool {
    !s.is_empty()
        && s.len() <= 96
        && s.bytes()
            .all(|c| c.is_ascii_alphanumeric() || b"_.:-".contains(&c))
}

enum Observation<'a> {
    Command(&'a str),
    Export(&'a str),
    Use(&'a str, &'a str),
    Unknown,
}
fn observations(s: &str) -> Vec<(usize, Observation<'_>)> {
    use Kind::{Id, Str, P};
    let ts = lex(s);
    let at = |i: usize| ts.get(i).map(|t| t.kind);
    let mut found = Vec::new();
    for (i, tok) in ts.iter().enumerate() {
        if matches!(
            i.checked_sub(1).and_then(at),
            Some(P(b'.' | b':') | Id("function"))
        ) {
            continue;
        }
        let obs = match tok.kind {
            Id(id @ ("RegisterCommand" | "exports")) if at(i + 1) == Some(P(b'(')) => {
                match (at(i + 2), at(i + 3)) {
                    (Some(Str(Some(name))), Some(P(b','))) if symbol(name) => {
                        if id == "exports" {
                            Observation::Export(name)
                        } else {
                            Observation::Command(name)
                        }
                    }
                    _ => Observation::Unknown,
                }
            }
            Id("exports") if matches!(at(i + 1), Some(P(b'.' | b'['))) => {
                let (res, rest) = match (at(i + 1), at(i + 2), at(i + 3)) {
                    (Some(P(b'.')), Some(Id(res)), _) => (res, i + 3),
                    (Some(P(b'[')), Some(Str(Some(res))), Some(P(b']'))) => (res, i + 4),
                    _ => {
                        found.push((tok.line, Observation::Unknown));
                        continue;
                    }
                };
                match (at(rest), at(rest + 1), at(rest + 2)) {
                    (Some(P(b'.' | b':')), Some(Id(name)), Some(P(b'(')))
                        if symbol(res) && symbol(name) =>
                    {
                        Observation::Use(res, name)
                    }
                    _ => Observation::Unknown,
                }
            }
            _ => continue,
        };
        found.push((tok.line, obs));
    }
    found
}

// Only relative, normal paths, including on operating systems that interpret backslashes differently.
fn safe_name(p: &str) -> bool {
    !p.is_empty()
        && p.len() <= 512
        && !p
            .bytes()
            .any(|b| b.is_ascii_control() || b":\\*?".contains(&b))
        && p.split('/').all(|part| !matches!(part, "" | "." | ".."))
        && Path::new(p)
            .components()
            .all(|c| matches!(c, Component::Normal(_)))
}

fn safe_file(root: &Path, rel: &str) -> Option<PathBuf> {
    if !safe_name(rel) {
        return None;
    }
    let p = root.join(rel).canonicalize().ok()?;
    (p.starts_with(root) && p.is_file()).then_some(p)
}

fn source(file: &Path, bytes: &mut u64) -> Option<String> {
    let mut data = Vec::new();
    let limit = (*bytes).min(FILE_BYTES);
    if limit == 0 {
        return None;
    }
    File::open(file)
        .ok()?
        .take(limit + 1)
        .read_to_end(&mut data)
        .ok()?;
    *bytes = bytes.saturating_sub(data.len() as u64);
    if data.len() as u64 > limit {
        return None;
    }
    String::from_utf8(data).ok()
}

pub(super) fn inspect(root: &Path, resources: &[Resource]) -> Report {
    let mut report = Report::default();
    let mut bytes = TOTAL_BYTES;
    let mut observation_budget = OBSERVATIONS;
    let mut glob_budget = GLOBS;
    let root = root.canonicalize().ok();
    let mut dirs = BTreeMap::new();
    for r in resources {
        let dir = r
            .dir
            .canonicalize()
            .ok()
            .filter(|dir| root.as_ref().is_some_and(|root| dir.starts_with(root)));
        if let Some(dir) = dir {
            dirs.insert(r.name.as_str(), dir);
        }
    }
    // Commands are server- or client-global, case-insensitive. Exports are scoped by resource and side.
    let mut commands = BTreeMap::new();
    let mut exports = BTreeMap::new();
    let mut uses = Vec::new();
    for r in resources {
        let Some(dir) = dirs.get(r.name.as_str()) else {
            report.add(
                "resource_outside_root",
                true,
                Site::manifest(r, "package"),
                None,
            );
            continue;
        };
        let mut paths = BTreeMap::new();
        for rel in r.client_files() {
            let site = || Site::new(r, safe_name(&rel).then_some(rel.as_str()), None, "package");
            if !safe_name(&rel) {
                report.add("invalid_package_path", true, site(), None);
                continue;
            }
            if dir.join(&rel).exists() && safe_file(dir, &rel).is_none() {
                report.add(
                    "package_path_not_regular_or_outside_resource",
                    true,
                    site(),
                    None,
                );
            }
            if let Some(previous) = paths.insert(rel.to_ascii_lowercase(), site()) {
                report.add("package_case_collision", true, site(), Some(previous));
            }
        }
        for pattern in r
            .manifest
            .files()
            .into_iter()
            .chain(r.manifest.maps())
            .chain(r.manifest.shared_scripts())
            .chain(r.manifest.client_scripts())
            .chain(r.manifest.server_scripts())
        {
            if pattern.contains(['*', '?']) && !pattern.starts_with('@') {
                if glob_budget == 0 {
                    report.truncated = true;
                    break;
                }
                glob_budget -= 1;
                if expand(dir, &[pattern]).is_empty() {
                    report.add(
                        "unmatched_manifest_glob",
                        false,
                        Site::manifest(r, "package"),
                        None,
                    );
                }
            }
        }
        let dependencies: BTreeSet<_> = r.manifest.dependencies().into_iter().collect();
        for (side, files, manifest_export) in [
            ("server", r.server_files(), "server_export"),
            ("client", r.client_scripts(), "export"),
        ] {
            for name in r.manifest.all(&[manifest_export]) {
                if observation_budget == 0 {
                    report.truncated = true;
                    break;
                }
                observation_budget -= 1;
                let site = Site::manifest(r, side);
                if !symbol(&name) {
                    report.unknown += 1;
                    continue;
                }
                if let Some(other) = exports.insert((r.name.clone(), side, name), site.clone()) {
                    report.add("repeated_export_declaration", false, site, Some(other));
                }
            }
            for rel in files {
                if let Some(reference) = rel.strip_prefix('@') {
                    let site = Site::manifest(r, side);
                    let Some((provider, file)) = reference.split_once('/') else {
                        report.add("invalid_shared_script_reference", true, site, None);
                        continue;
                    };
                    if !symbol(provider) || !safe_name(file) {
                        report.add("invalid_shared_script_reference", true, site, None);
                    } else if side == "client" {
                        // client_files excludes these paths; runStart only looks in this resource's package.
                        report.add("client_shared_script_not_packaged", true, site, None);
                    } else if let Some(provider_dir) = dirs.get(provider) {
                        if safe_file(provider_dir, file).is_none() {
                            report.add("shared_script_missing", true, site, None);
                        } else if provider != r.name && !dependencies.contains(provider) {
                            report.add(
                                "shared_script_without_direct_dependency",
                                false,
                                site,
                                None,
                            );
                        }
                    } else {
                        report.add("shared_script_provider_not_resolved", false, site, None);
                    }
                    // Do not parse a provider's script as if it was a declaration in the provider or caller.
                    report.skipped += 1;
                    continue;
                }
                if !rel.to_ascii_lowercase().ends_with(".lua") {
                    report.skipped += 1;
                    continue;
                }
                if observation_budget == 0 {
                    report.truncated = true;
                    report.skipped += 1;
                    continue;
                }
                let Some(src) = safe_file(dir, &rel).and_then(|f| source(&f, &mut bytes)) else {
                    report.truncated |= bytes == 0;
                    report.skipped += 1;
                    continue;
                };
                report.scanned += 1;
                for (n, obs) in observations(&src) {
                    if observation_budget == 0 {
                        report.truncated = true;
                        break;
                    }
                    observation_budget -= 1;
                    let site = || Site::new(r, Some(&rel), Some(n), side);
                    match obs {
                        Observation::Unknown => report.unknown += 1,
                        Observation::Command(name) => {
                            let key = (side, name.to_ascii_lowercase());
                            if let Some(other) = commands.insert(key, site()) {
                                report.add(
                                    "possible_command_collision",
                                    false,
                                    site(),
                                    Some(other),
                                );
                            }
                        }
                        Observation::Export(name) => {
                            let key = (r.name.clone(), side, name.to_owned());
                            if let Some(other) = exports.insert(key, site()) {
                                report.add(
                                    "repeated_export_declaration",
                                    false,
                                    site(),
                                    Some(other),
                                );
                            }
                        }
                        Observation::Use(provider, name) => {
                            // Store only what comparison requires; never emit the extracted literals.
                            uses.push((provider.to_owned(), name.to_owned(), site()));
                        }
                    }
                }
            }
        }
    }
    for (provider, name, site) in uses {
        if !dirs.contains_key(provider.as_str()) {
            report.add("literal_export_provider_not_resolved", false, site, None);
        } else if !exports.contains_key(&(provider, site.side, name)) {
            report.add("literal_export_not_verified", false, site, None);
        }
    }
    report
}
