//! resources.vimp.app from the window (the Resources tab): its catalog, and installing a resource in one click.
//!
//! The catalog (`GET <hub>/api/catalog`, docs in the VI-MP/resources repo, docs/API.md) lists every resource with
//! an approved version: its newest version, the zip's SHA-256 and size, and what it needs. Installing one:
//!
//! 1. downloads `<hub>/dl/<name>/<version>.zip` (an address made here from the name and the version, never one the
//!    catalog gives), 25 MB at most;
//! 2. checks its SHA-256 against the catalog's, and its entries as the hub did when it took it (one folder named
//!    as the resource, no programs, no Lua in a personal one: `check`), before anything is unzipped;
//! 3. unzips it in a work folder, checks what came out (no links), and copies the folder into place: a server
//!    resource into the hosted server's resources folder (the window then `ensure`s it in server.cfg, its
//!    dependencies first), a personal one (page, theme) into the `personal` folder beside config.ini.
//!
//! A folder the hub installed has a `.vimp-hub.json` (`MARKER`). One that does not is the user's own: it is never
//! replaced. A hub folder that is updated or removed goes to a backups folder, not away.
//!
//! Pictures: the catalog may give a resource's `cover`, and its page (`GET <hub>/api/resources/<name>`, `info`) its
//! README and `screenshots`. Each is taken only as `/media/<name>/<version>/<cover or shot-N>.<png, jpg or webp>`
//! (`picture_path`), so the window shows them from the hub itself and from nowhere else.
//!
//! Std only: Windows' own curl.exe downloads and tar.exe unzips, as for updates.

use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

use crate::update::{self, Json};

pub const URL: &str = "https://resources.vimp.app";
pub const MARKER: &str = ".vimp-hub.json";
const MAX_ZIP: u64 = 25 * 1024 * 1024;
const MAX_UNPACKED: u64 = 100 * 1024 * 1024;
const MAX_FILES: usize = 2000;
const MAX_PATH: usize = 200;
const MAX_DEPTH: usize = 12;
/// More than this many resources in the catalog: the rest are not shown.
const MAX_LISTED: usize = 2000;

const FORBIDDEN: [&str; 14] = ["exe", "dll", "asi", "sys", "bat", "cmd", "ps1", "vbs", "scr", "msi", "com", "jar", "so", "dylib"];
const PAGE_OK: [&str; 21] = [
    "html", "htm", "css", "js", "mjs", "json", "png", "jpg", "jpeg", "webp", "gif", "svg", "ttf", "otf", "woff", "woff2", "ogg", "mp3", "wav",
    "txt", "md",
];
const THEME_OK: [&str; 12] = ["json", "png", "jpg", "jpeg", "webp", "svg", "ttf", "otf", "woff", "woff2", "txt", "md"];

/// The hub's address: `resources_hub` in config.ini's [vimp] (a test hub), else URL. No trailing slash.
pub fn base(configured: Option<String>) -> String {
    configured.map(|u| u.trim().trim_end_matches('/').to_string()).filter(|u| !u.is_empty()).unwrap_or_else(|| URL.to_string())
}

/// Plain http only for a hub on this PC (tools/dev.mjs in VI-MP/resources); anywhere else, https.
fn local(base: &str) -> bool {
    ["http://127.0.0.1", "http://localhost"].iter().any(|p| base == *p || base.strip_prefix(p).is_some_and(|r| r.starts_with(':')))
}

/// An address the window may open in the browser: the hub itself, or one resource's page on it.
pub fn page_url(base: &str, name: Option<&str>) -> Option<String> {
    if !(base.starts_with("https://") || local(base)) || base.contains(['"', ' ', '#', '?']) {
        return None;
    }
    match name {
        None => Some(base.to_string()),
        Some(n) if valid_name(n) => Some(format!("{base}/#/r/{n}")),
        Some(_) => None,
    }
}

fn curl(base: &str, url: &str) -> std::process::Command {
    let proto = if local(base) { "=http,https" } else { "=https" };
    let mut c = update::tool("curl");
    c.args(["-fsSL", "--proto", proto, "--proto-redir", proto, "-A"]).arg(format!("VI-MP-launcher/{}", update::current())).arg(url);
    c
}

// ---- the catalog --------------------------------------------------------------------------------------

#[derive(Debug, Clone, PartialEq, Default)]
pub struct Entry {
    /// The folder's name: what a server `ensure`s.
    pub name: String,
    pub title: String,
    /// server, page or theme.
    pub kind: String,
    pub summary: String,
    pub official: bool,
    pub downloads: u64,
    pub tags: Vec<String>,
    pub version: String,
    pub sha256: String,
    pub size: u64,
    /// The oldest VI:MP it runs on ("" when it does not say).
    pub min_vimp: String,
    pub dependencies: Vec<String>,
    /// Its main picture, a path on the hub (`picture_path`), or "".
    pub cover: String,
}

impl Entry {
    /// Only the player who installs it sees it (page, theme).
    pub fn personal(&self) -> bool {
        self.kind != "server"
    }
}

pub fn valid_name(n: &str) -> bool {
    let b = n.as_bytes();
    (2..=48).contains(&b.len())
        && b[0].is_ascii_alphanumeric()
        && !b[0].is_ascii_uppercase()
        && b.iter().all(|c| c.is_ascii_digit() || c.is_ascii_lowercase() || *c == b'-' || *c == b'_')
}

/// MAJOR.MINOR.PATCH, optionally -word or -word.N (as the hub takes them).
pub fn valid_version(v: &str) -> bool {
    let num = |s: &str| !s.is_empty() && s.len() <= 6 && s.bytes().all(|c| c.is_ascii_digit()) && (s == "0" || !s.starts_with('0'));
    let (core, pre) = match v.split_once('-') {
        Some((c, p)) => (c, Some(p)),
        None => (v, None),
    };
    let parts: Vec<&str> = core.split('.').collect();
    if parts.len() != 3 || !parts.iter().all(|p| num(p)) {
        return false;
    }
    match pre {
        None => true,
        Some(p) => {
            let (word, n) = match p.split_once('.') {
                Some((w, n)) => (w, Some(n)),
                None => (p, None),
            };
            !word.is_empty() && word.bytes().all(|c| c.is_ascii_lowercase()) && n.is_none_or(num)
        }
    }
}

/// `/media/<name>/<version>/<file>` when that is what `path` is, for this resource, and `file` is `cover.<ext>`
/// (`shot` false) or `shot-1.<ext>` to `shot-8.<ext>` (`shot` true), ext png, jpg or webp. Anything else is refused.
pub fn picture_path(path: &str, name: &str, shot: bool) -> Option<String> {
    let rest = path.strip_prefix("/media/")?;
    let mut parts = rest.split('/');
    let (n, v, file) = (parts.next()?, parts.next()?, parts.next()?);
    if parts.next().is_some() || n != name || !valid_name(n) || !valid_version(v) {
        return None;
    }
    let (stem, ext) = file.rsplit_once('.')?;
    let stem_ok = if shot {
        stem.strip_prefix("shot-").is_some_and(|d| d.len() == 1 && (b'1'..=b'8').contains(&d.as_bytes()[0]))
    } else {
        stem == "cover"
    };
    (stem_ok && ["png", "jpg", "webp"].contains(&ext)).then(|| path.to_string())
}

/// What a resource's page on the hub adds to its catalog entry, for the window's resource window.
#[derive(Debug, Clone, PartialEq, Default)]
pub struct Info {
    /// Its README (Markdown, as text), "" without one.
    pub readme: String,
    pub screenshots: Vec<String>,
    pub cover: String,
    pub homepage: String,
}

/// Reads `GET <hub>/api/resources/<name>`'s answer.
pub fn parse_info(body: &str, name: &str) -> Result<Info, String> {
    let json = Json::parse(body.trim_start_matches('\u{feff}')).ok_or("the answer is not JSON")?;
    let r = json.get("resource").ok_or("the answer has no \"resource\"")?;
    if r.str("name") != Some(name) {
        return Err("the answer is for another resource".into());
    }
    let homepage = text(r, "homepage", 300);
    Ok(Info {
        readme: r.str("readme").unwrap_or_default().chars().filter(|c| !c.is_control() || matches!(c, '\n' | '\t')).take(65536).collect(),
        screenshots: texts(r, "screenshots", |p| picture_path(p, name, true).is_some()).into_iter().take(8).collect(),
        cover: r.str("cover").and_then(|p| picture_path(p, name, false)).unwrap_or_default(),
        homepage: if homepage.starts_with("https://") && !homepage.contains(['"', ' ', '<', '>']) { homepage } else { String::new() },
    })
}

/// Downloads and reads one resource's page (10 s at most).
pub fn fetch_info(base: &str, name: &str) -> Result<Info, String> {
    if !valid_name(name) {
        return Err("not a resource name".into());
    }
    let out = curl(base, &format!("{base}/api/resources/{name}"))
        .args(["--max-time", "10", "--max-filesize", "1048576"])
        .output()
        .map_err(|e| format!("cannot run curl.exe ({e})"))?;
    if !out.status.success() {
        let err = String::from_utf8_lossy(&out.stderr).trim().trim_start_matches("curl: ").to_string();
        return Err(if err.is_empty() { "no answer".into() } else { err });
    }
    parse_info(&String::from_utf8_lossy(&out.stdout), name)
}

fn text(e: &Json, key: &str, max: usize) -> String {
    e.str(key).unwrap_or_default().chars().filter(|c| !c.is_control()).take(max).collect::<String>().trim().to_string()
}

fn texts(e: &Json, key: &str, keep: impl Fn(&str) -> bool) -> Vec<String> {
    match e.get(key) {
        Some(Json::Arr(a)) => a.iter().filter_map(|v| if let Json::Str(s) = v { Some(s.clone()) } else { None }).filter(|s| keep(s)).take(32).collect(),
        _ => Vec::new(),
    }
}

fn entry(e: &Json) -> Option<Entry> {
    let name = e.str("name")?.to_string();
    let version = e.str("version")?.to_string();
    let sha256 = e.str("sha256")?.to_ascii_lowercase();
    let kind = e.str("kind")?.to_string();
    if !valid_name(&name) || !valid_version(&version) || sha256.len() != 64 || !sha256.bytes().all(|c| c.is_ascii_hexdigit()) {
        return None;
    }
    if !["server", "page", "theme"].contains(&kind.as_str()) {
        return None;
    }
    let size = e.num("size").filter(|n| n.is_finite() && *n >= 0.0).unwrap_or(0.0) as u64;
    let min_vimp = text(e, "minVimp", 24);
    let title = text(e, "title", 64);
    let cover = e.str("cover").and_then(|p| picture_path(p, &name, false)).unwrap_or_default();
    Some(Entry {
        cover,
        title: if title.is_empty() { name.clone() } else { title },
        summary: text(e, "summary", 300),
        official: e.truthy("official"),
        downloads: e.num("downloads").filter(|n| n.is_finite() && *n >= 0.0).unwrap_or(0.0) as u64,
        tags: texts(e, "tags", |t| !t.is_empty() && t.len() <= 24 && t.bytes().all(|c| c.is_ascii_lowercase() || c.is_ascii_digit() || c == b'-')),
        dependencies: texts(e, "dependencies", valid_name),
        min_vimp: if valid_version(&min_vimp) { min_vimp } else { String::new() },
        name,
        kind,
        version,
        sha256,
        size,
    })
}

/// `{"format":1,"resources":[...]}` into the entries it lists (the ones that make sense; one name once).
pub fn parse(text: &str) -> Result<Vec<Entry>, String> {
    let json = Json::parse(text.trim_start_matches('\u{feff}')).ok_or("the catalog is not JSON")?;
    let Some(Json::Arr(list)) = json.get("resources") else { return Err("the catalog has no \"resources\"".into()) };
    let mut out: Vec<Entry> = Vec::new();
    for e in list.iter().filter_map(entry) {
        if out.len() >= MAX_LISTED {
            break;
        }
        if !out.iter().any(|o| o.name == e.name) {
            out.push(e);
        }
    }
    Ok(out)
}

/// Downloads and reads the catalog (10 s at most).
pub fn fetch(base: &str) -> Result<Vec<Entry>, String> {
    let out = curl(base, &format!("{base}/api/catalog"))
        .args(["--max-time", "10", "--max-filesize", "4194304"])
        .output()
        .map_err(|e| format!("cannot run curl.exe ({e})"))?;
    if !out.status.success() {
        let err = String::from_utf8_lossy(&out.stderr).trim().trim_start_matches("curl: ").to_string();
        return Err(if err.is_empty() { "no answer".into() } else { err });
    }
    parse(&String::from_utf8_lossy(&out.stdout))
}

// ---- the zip, before it is unzipped -----------------------------------------------------------------

#[derive(Debug, Clone, PartialEq)]
pub struct ZipEntry {
    pub name: String,
    /// Its size unzipped, as the zip says.
    pub size: u64,
    pub dir: bool,
    /// A symbolic link (a Unix one: the only kind a zip holds).
    pub link: bool,
}

fn u16_at(b: &[u8], i: usize) -> Option<u64> {
    Some(u16::from_le_bytes(b.get(i..i + 2)?.try_into().ok()?) as u64)
}
fn u32_at(b: &[u8], i: usize) -> Option<u64> {
    Some(u32::from_le_bytes(b.get(i..i + 4)?.try_into().ok()?) as u64)
}

/// The zip's entries, from its central directory.
pub fn zip_entries(b: &[u8]) -> Result<Vec<ZipEntry>, String> {
    let bad = || "not a zip, or a damaged one".to_string();
    if b.len() < 22 {
        return Err(bad());
    }
    let lowest = b.len().saturating_sub(22 + 0xffff);
    let end = (lowest..=b.len() - 22).rev().find(|&i| b[i..i + 4] == [0x50, 0x4b, 0x05, 0x06]).ok_or_else(bad)?;
    let count = u16_at(b, end + 10).ok_or_else(bad)?;
    let cd_size = u32_at(b, end + 12).ok_or_else(bad)?;
    let cd_at = u32_at(b, end + 16).ok_or_else(bad)?;
    if count == 0xffff || cd_at == 0xffff_ffff || cd_size == 0xffff_ffff {
        return Err("ZIP64 zips are not taken".into());
    }
    let mut out = Vec::new();
    let mut i = cd_at as usize;
    for _ in 0..count {
        if u32_at(b, i) != Some(0x0201_4b50) {
            return Err(bad());
        }
        let host = *b.get(i + 5).ok_or_else(bad)?;
        let flags = u16_at(b, i + 8).ok_or_else(bad)?;
        let size = u32_at(b, i + 24).ok_or_else(bad)?;
        let name_len = u16_at(b, i + 28).ok_or_else(bad)? as usize;
        let skip = (u16_at(b, i + 30).ok_or_else(bad)? + u16_at(b, i + 32).ok_or_else(bad)?) as usize;
        let attr = u32_at(b, i + 38).ok_or_else(bad)?;
        let raw = b.get(i + 46..i + 46 + name_len).ok_or_else(bad)?;
        if flags & 1 != 0 {
            return Err("encrypted zips are not taken".into());
        }
        let name = String::from_utf8(raw.to_vec()).map_err(|_| "a file name in the zip is not UTF-8".to_string())?;
        out.push(ZipEntry {
            dir: name.ends_with('/'),
            link: host == 3 && (attr >> 16) & 0o170000 == 0o120000,
            name,
            size,
        });
        i += 46 + name_len + skip;
    }
    Ok(out)
}

fn ext(path: &str) -> String {
    let base = path.rsplit('/').next().unwrap_or(path);
    match base.rfind('.') {
        Some(d) if d > 0 => base[d + 1..].to_ascii_lowercase(),
        _ => String::new(),
    }
}

/// What is wrong with the zip's entries for this resource (nothing: it may be unzipped). The same rules as the
/// hub's (docs/FORMAT.md), checked again here: the zip is only trusted for what the window itself sees in it.
pub fn check(list: &[ZipEntry], e: &Entry) -> Vec<String> {
    let mut problems = Vec::new();
    let top = format!("{}/", e.name);
    let files: Vec<&ZipEntry> = list.iter().filter(|z| !z.dir).collect();
    if files.is_empty() {
        problems.push("the zip is empty".to_string());
    }
    if files.len() > MAX_FILES {
        problems.push(format!("more than {MAX_FILES} files"));
    }
    if files.iter().map(|z| z.size).sum::<u64>() > MAX_UNPACKED {
        problems.push(format!("more than {} MB unzipped", MAX_UNPACKED / 1048576));
    }
    for z in list {
        let n = &z.name;
        let parts: Vec<&str> = n.trim_end_matches('/').split('/').collect();
        if n.len() > MAX_PATH || parts.len() > MAX_DEPTH {
            problems.push(format!("{n}: too long or too deep"));
        } else if n.starts_with('/') || n.contains(['\\', ':']) || n.chars().any(char::is_control) {
            problems.push(format!("{n}: not a plain path"));
        } else if parts.iter().any(|p| p.is_empty() || *p == "." || *p == "..") {
            problems.push(format!("{n}: empty, . or .. in the path"));
        } else if !(n.starts_with(&top) || *n == top) {
            problems.push(format!("{n}: outside the folder {}", e.name));
        } else if z.link {
            problems.push(format!("{n}: links are not allowed"));
        } else if !z.dir {
            let x = ext(n);
            if FORBIDDEN.contains(&x.as_str()) {
                problems.push(format!("{n}: programs and libraries (.{x}) are not allowed"));
            } else if e.kind == "page" && !PAGE_OK.contains(&x.as_str()) {
                problems.push(format!("{n}: a personal page holds no .{x} (no Lua at all)"));
            } else if e.kind == "theme" && !THEME_OK.contains(&x.as_str()) {
                problems.push(format!("{n}: a theme holds no .{x}"));
            }
        }
    }
    let has = |f: &str| list.iter().any(|z| !z.dir && z.name == format!("{top}{f}"));
    if !has("vimp-resource.json") {
        problems.push("vimp-resource.json is missing".to_string());
    }
    if e.kind == "server" && !has("fxmanifest.lua") {
        problems.push("a server resource needs fxmanifest.lua".to_string());
    }
    problems
}

// ---- installing ---------------------------------------------------------------------------------------

/// Where resources go.
pub struct Places {
    /// The hosted server's resources folder.
    pub resources: PathBuf,
    /// The player's own (page, theme).
    pub personal: PathBuf,
    /// Where a hub folder goes when it is updated or removed.
    pub backups: PathBuf,
}

impl Places {
    pub fn dir_for(&self, e: &Entry) -> &Path {
        if e.personal() { &self.personal } else { &self.resources }
    }
}

/// What the hub's marker says of a folder it installed.
#[derive(Debug, Clone, PartialEq)]
pub struct Installed {
    pub name: String,
    pub version: String,
    pub kind: String,
}

/// The hub's marker in `dir` (a resource's folder), if the hub put it there.
pub fn marker(dir: &Path) -> Option<Installed> {
    let text = std::fs::read_to_string(dir.join(MARKER)).ok()?;
    let j = Json::parse(&text)?;
    let name = j.str("name")?.to_string();
    let version = j.str("version")?.to_string();
    (valid_name(&name) && valid_version(&version)).then(|| Installed { name, version, kind: j.str("kind").unwrap_or("server").to_string() })
}

/// The hub's folders in `dir`, by name.
pub fn installed(dir: &Path) -> Vec<Installed> {
    let Ok(rd) = std::fs::read_dir(dir) else { return Vec::new() };
    let mut out: Vec<Installed> = rd.flatten().filter(|d| d.path().is_dir()).filter_map(|d| marker(&d.path())).collect();
    out.sort_by(|a, b| a.name.cmp(&b.name));
    out
}

fn stamp() -> u64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_secs()).unwrap_or(0)
}

/// Copies a folder (files and folders only: anything else stops it).
fn copy_dir(from: &Path, to: &Path) -> Result<(), String> {
    std::fs::create_dir_all(to).map_err(|e| format!("cannot make {}: {e}", to.display()))?;
    for d in std::fs::read_dir(from).map_err(|e| format!("cannot read {}: {e}", from.display()))?.flatten() {
        let p = d.path();
        let t = std::fs::symlink_metadata(&p).map_err(|e| e.to_string())?.file_type();
        if t.is_dir() {
            copy_dir(&p, &to.join(d.file_name()))?;
        } else if t.is_file() {
            std::fs::copy(&p, to.join(d.file_name())).map_err(|e| format!("cannot copy {}: {e}", p.display()))?;
        } else {
            return Err(format!("{}: not a file or a folder", p.display()));
        }
    }
    Ok(())
}

/// Moves a folder out of the way, into `backups` (renamed, or copied then deleted on another drive).
fn back_up(dir: &Path, name: &str, version: &str, backups: &Path) -> Result<PathBuf, String> {
    std::fs::create_dir_all(backups).map_err(|e| format!("cannot make {}: {e}", backups.display()))?;
    let to = backups.join(format!("{name}-{version}-{}", stamp()));
    if std::fs::rename(dir, &to).is_err() {
        copy_dir(dir, &to)?;
        std::fs::remove_dir_all(dir).map_err(|e| format!("cannot take {} away (is a file in it open?): {e}", dir.display()))?;
    }
    Ok(to)
}

fn work_dir(e: &Entry) -> PathBuf {
    std::env::temp_dir().join("vimp-hub").join(format!("{}-{}", e.name, e.version))
}

/// Downloads the zip into `dir` and checks its size and SHA-256 against the catalog's. A file that does not
/// match is deleted.
fn download(base: &str, e: &Entry, dir: &Path) -> Result<PathBuf, String> {
    if e.size > MAX_ZIP {
        return Err(format!("{} is over {} MB", e.name, MAX_ZIP / 1048576));
    }
    let zip = dir.join("resource.zip");
    let out = curl(base, &format!("{base}/dl/{}/{}.zip", e.name, e.version))
        .args(["--max-time", "300", "--max-filesize", &MAX_ZIP.to_string(), "-o"])
        .arg(&zip)
        .output()
        .map_err(|err| format!("cannot run curl.exe ({err})"))?;
    if !out.status.success() {
        let _ = std::fs::remove_file(&zip);
        return Err(format!("the download failed: {}", String::from_utf8_lossy(&out.stderr).trim().trim_start_matches("curl: ")));
    }
    let got = std::fs::metadata(&zip).map(|m| m.len()).unwrap_or(0);
    let sum = update::sha256_file(&zip)?;
    if (e.size > 0 && got != e.size) || !sum.eq_ignore_ascii_case(&e.sha256) {
        let _ = std::fs::remove_file(&zip);
        return Err(format!("{} {} is not the file the hub lists (SHA-256 {sum}): not installed", e.name, e.version));
    }
    Ok(zip)
}

/// What came out of the zip: only the resource's folder, with files and folders in it.
fn check_unzipped(root: &Path, name: &str) -> Result<PathBuf, String> {
    fn walk(dir: &Path) -> Result<(), String> {
        for d in std::fs::read_dir(dir).map_err(|e| e.to_string())?.flatten() {
            let t = std::fs::symlink_metadata(d.path()).map_err(|e| e.to_string())?.file_type();
            if t.is_symlink() || !(t.is_dir() || t.is_file()) {
                return Err(format!("{}: not a file or a folder", d.path().display()));
            }
            if t.is_dir() {
                walk(&d.path())?;
            }
        }
        Ok(())
    }
    let tops: Vec<String> = std::fs::read_dir(root).map_err(|e| e.to_string())?.flatten().map(|d| d.file_name().to_string_lossy().into_owned()).collect();
    if tops != [name.to_string()] {
        return Err(format!("the zip did not unzip into one folder named {name}"));
    }
    let dir = root.join(name);
    walk(&dir)?;
    Ok(dir)
}

/// What an install did.
#[derive(Debug)]
pub struct Done {
    /// The earlier version's folder, kept (an update).
    pub backup: Option<PathBuf>,
}

/// Downloads, checks and puts one resource in its place (`Places::dir_for`). Its dependencies are the caller's.
pub fn install(base: &str, e: &Entry, places: &Places) -> Result<Done, String> {
    if !e.min_vimp.is_empty() && update::compare(&update::current(), &e.min_vimp) == std::cmp::Ordering::Less {
        return Err(format!("{} {} needs VI:MP {} or newer (this is {})", e.name, e.version, e.min_vimp, update::current()));
    }
    let target = places.dir_for(e).join(&e.name);
    let old = if target.exists() {
        Some(marker(&target).ok_or_else(|| {
            format!("{} is already there and the hub did not put it there: rename it or take it away first", target.display())
        })?)
    } else {
        None
    };
    let work = work_dir(e);
    let _ = std::fs::remove_dir_all(&work);
    std::fs::create_dir_all(&work).map_err(|err| format!("cannot make {}: {err}", work.display()))?;
    let result = (|| {
        let zip = download(base, e, &work)?;
        let bytes = std::fs::read(&zip).map_err(|err| format!("cannot read the download: {err}"))?;
        let problems = check(&zip_entries(&bytes)?, e);
        if !problems.is_empty() {
            return Err(format!("{} {} was refused: {}", e.name, e.version, problems.join("; ")));
        }
        let files = work.join("files");
        std::fs::create_dir_all(&files).map_err(|err| err.to_string())?;
        let out = update::tool("tar").arg("-xf").arg(&zip).arg("-C").arg(&files).output().map_err(|err| format!("cannot run tar.exe: {err}"))?;
        if !out.status.success() {
            return Err(format!("cannot unzip it: {}", String::from_utf8_lossy(&out.stderr).trim()));
        }
        let from = check_unzipped(&files, &e.name)?;
        let backup = match &old {
            Some(o) => Some(back_up(&target, &e.name, &o.version, &places.backups)?),
            None => None,
        };
        copy_dir(&from, &target)?;
        let mark = format!(
            "{{\"name\":\"{}\",\"version\":\"{}\",\"kind\":\"{}\",\"sha256\":\"{}\",\"from\":\"{}\",\"installedAt\":{}}}\n",
            e.name,
            e.version,
            e.kind,
            e.sha256,
            base.replace(['"', '\\'], ""),
            stamp()
        );
        std::fs::write(target.join(MARKER), mark).map_err(|err| format!("cannot write {}: {err}", target.join(MARKER).display()))?;
        Ok(Done { backup })
    })();
    let _ = std::fs::remove_dir_all(&work);
    result
}

/// Takes away a folder the hub installed (to the backups folder). Any other folder is left alone.
pub fn remove(dir: &Path, places: &Places) -> Result<PathBuf, String> {
    let m = marker(dir).ok_or_else(|| format!("{} was not installed from the hub: left as it is", dir.display()))?;
    back_up(dir, &m.name, &m.version, &places.backups)
}

/// The order to install `name` in: what it needs first (that the catalog has), then itself. A dependency that
/// needs it back is only listed once.
pub fn with_dependencies<'a>(catalog: &'a [Entry], name: &str) -> Vec<&'a Entry> {
    fn add<'a>(catalog: &'a [Entry], name: &str, out: &mut Vec<&'a Entry>, seen: &mut Vec<String>) {
        if seen.iter().any(|s| s == name) {
            return;
        }
        seen.push(name.to_string());
        let Some(e) = catalog.iter().find(|e| e.name == name) else { return };
        for d in &e.dependencies {
            add(catalog, d, out, seen);
        }
        out.push(e);
    }
    let mut out = Vec::new();
    add(catalog, name, &mut out, &mut Vec::new());
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn entry(name: &str, kind: &str) -> Entry {
        Entry { name: name.into(), kind: kind.into(), version: "1.0.0".into(), sha256: "a".repeat(64), ..Default::default() }
    }
    fn z(name: &str) -> ZipEntry {
        ZipEntry { name: name.into(), size: 10, dir: name.ends_with('/'), link: false }
    }

    #[test]
    fn names_and_versions() {
        for ok in ["vimp-speedometer", "oxmysql", "a1", "my_hud"] {
            assert!(valid_name(ok), "{ok}");
        }
        for bad in ["a", "-x", "Speedo", "a/b", "..", "a b", &"x".repeat(49)] {
            assert!(!valid_name(bad), "{bad}");
        }
        for ok in ["1.0.0", "0.10.3", "2.0.0-vimp", "1.2.0-beta.3"] {
            assert!(valid_version(ok), "{ok}");
        }
        for bad in ["1.0", "01.0.0", "1.0.0-", "1.0.0-Beta", "1.0.0-beta.x", "1.0.0/../x", "1.0.0-beta.01"] {
            assert!(!valid_version(bad), "{bad}");
        }
    }

    #[test]
    fn reads_the_catalog() {
        let sum = "AB".repeat(32);
        let list = parse(&format!(
            r#"{{"format":1,"resources":[
              {{"name":"vimp-speedometer","title":"Speedometer","kind":"server","summary":"Fast.","official":true,"downloads":3,
                "tags":["hud","BAD TAG"],"version":"1.0.3","sha256":"{sum}","size":117760,"minVimp":"0.2.9","dependencies":["oxmysql","../x"],
                "url":"https://evil.example/x.zip","cover":"/media/vimp-speedometer/1.0.3/cover.webp"}},
              {{"name":"vimp-speedometer","kind":"server","version":"9.9.9","sha256":"{sum}"}},
              {{"name":"neon","kind":"page","version":"0.1.0","sha256":"{sum}","minVimp":"soon","cover":"https://evil.example/c.png"}},
              {{"name":"bad","kind":"mod","version":"1.0.0","sha256":"{sum}"}},
              {{"name":"short","kind":"server","version":"1.0.0","sha256":"abc"}},
              {{"name":"../up","kind":"server","version":"1.0.0","sha256":"{sum}"}}, 7
            ]}}"#
        ))
        .unwrap();
        assert_eq!(list.len(), 2);
        let s = &list[0];
        assert_eq!((s.name.as_str(), s.version.as_str(), s.size, s.official), ("vimp-speedometer", "1.0.3", 117760, true));
        assert_eq!(s.sha256, "ab".repeat(32), "lowercase");
        assert_eq!(s.tags, ["hud"]);
        assert_eq!(s.dependencies, ["oxmysql"]);
        assert!(!s.personal() && list[1].personal());
        assert_eq!(list[1].title, "neon");
        assert_eq!(list[1].min_vimp, "", "not a version");
        assert_eq!(s.cover, "/media/vimp-speedometer/1.0.3/cover.webp");
        assert_eq!(list[1].cover, "", "only the hub's own pictures");
        assert!(parse("{}").is_err() && parse("nope").is_err());
    }

    #[test]
    fn pictures_only_from_the_hub_and_for_that_resource() {
        assert!(picture_path("/media/neon/1.0.0/cover.png", "neon", false).is_some());
        assert!(picture_path("/media/neon/1.0.0-beta.2/shot-8.webp", "neon", true).is_some());
        for bad in [
            "/media/neon/1.0.0/cover.gif",
            "/media/neon/1.0.0/shot-1.png",
            "/media/other/1.0.0/cover.png",
            "/media/neon/1.0/cover.png",
            "/media/neon/1.0.0/../cover.png",
            "/media/neon/1.0.0/x/cover.png",
            "https://evil.example/media/neon/1.0.0/cover.png",
            "//evil.example/media/neon/1.0.0/cover.png",
            "/media/neon/1.0.0/cover.png?x",
        ] {
            assert!(picture_path(bad, "neon", false).is_none(), "{bad}");
        }
        for bad in ["/media/neon/1.0.0/shot-9.png", "/media/neon/1.0.0/shot-0.png", "/media/neon/1.0.0/shot-10.png", "/media/neon/1.0.0/cover.png"] {
            assert!(picture_path(bad, "neon", true).is_none(), "{bad}");
        }
    }

    #[test]
    fn reads_a_resource_page() {
        let i = parse_info(
            r##"{"resource":{"name":"neon","readme":"# Neon\n\nA \u0007page.","homepage":"https://example.com/neon","cover":"/media/neon/1.0.0/cover.png",
                "screenshots":["/media/neon/1.0.0/shot-1.jpg","https://evil.example/x.png","/media/neon/1.0.0/shot-2.webp"]},"versions":[]}"##,
            "neon",
        )
        .unwrap();
        assert_eq!(i.readme, "# Neon\n\nA page.");
        assert_eq!(i.screenshots, ["/media/neon/1.0.0/shot-1.jpg", "/media/neon/1.0.0/shot-2.webp"]);
        assert_eq!((i.cover.as_str(), i.homepage.as_str()), ("/media/neon/1.0.0/cover.png", "https://example.com/neon"));
        assert!(parse_info(r#"{"resource":{"name":"other"}}"#, "neon").is_err());
        assert!(parse_info(r#"{"resource":{"name":"neon","homepage":"javascript:x"}}"#, "neon").unwrap().homepage.is_empty());
    }

    #[test]
    fn checks_the_zip_as_the_hub_does() {
        let speedo = entry("speedo", "server");
        let good = [z("speedo/"), z("speedo/vimp-resource.json"), z("speedo/fxmanifest.lua"), z("speedo/html/index.html")];
        assert!(check(&good, &speedo).is_empty(), "{:?}", check(&good, &speedo));
        let with = |extra: &str| {
            let mut l = good.to_vec();
            l.push(z(extra));
            check(&l, &speedo)
        };
        assert!(with("speedo/menu.dll")[0].contains(".dll"));
        assert!(with("speedo/RUN.EXE")[0].contains(".exe"));
        assert!(with("other/x.lua")[0].contains("outside"));
        assert!(with("speedo/../x.lua")[0].contains(".."));
        assert!(with("/speedo/x.lua")[0].contains("plain path"));
        assert!(with("speedo\\x.lua")[0].contains("plain path"));
        assert!(with("C:speedo/x.lua")[0].contains("plain path"));
        let mut link = good.to_vec();
        link.push(ZipEntry { link: true, ..z("speedo/l") });
        assert!(check(&link, &speedo)[0].contains("links"));
        assert!(check(&good[..2], &speedo).iter().any(|p| p.contains("fxmanifest")));

        let neon = entry("neon", "page");
        let page = [z("neon/vimp-resource.json"), z("neon/index.html"), z("neon/app.js")];
        assert!(check(&page, &neon).is_empty());
        let mut lua = page.to_vec();
        lua.push(z("neon/client.lua"));
        assert!(check(&lua, &neon)[0].contains("no Lua"));
        assert!(check(&page, &entry("neon", "theme")).iter().any(|p| p.contains(".js")), "a theme holds no code");
    }

    #[test]
    fn reads_zip_entries() {
        // One stored file "a/b.txt" ("hi"), made by hand: local header, data, central directory, end.
        let name = b"a/b.txt";
        let mut z = Vec::new();
        z.extend([0x50, 0x4b, 0x03, 0x04, 20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0, 7, 0, 0, 0]);
        z.extend(name);
        z.extend(b"hi");
        let cd = z.len() as u32;
        z.extend([0x50, 0x4b, 0x01, 0x02, 20, 3, 20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0, 0, 0]);
        z.extend(0o120777u32.wrapping_shl(16).to_le_bytes());
        z.extend([0, 0, 0, 0]);
        z.extend(name);
        let cd_len = z.len() as u32 - cd;
        z.extend([0x50, 0x4b, 0x05, 0x06, 0, 0, 0, 0, 1, 0, 1, 0]);
        z.extend(cd_len.to_le_bytes());
        z.extend(cd.to_le_bytes());
        z.extend([0, 0]);
        let list = zip_entries(&z).unwrap();
        assert_eq!(list, [ZipEntry { name: "a/b.txt".into(), size: 2, dir: false, link: true }]);
        assert!(zip_entries(b"PK not really").is_err());
    }

    #[test]
    fn dependencies_come_first() {
        let mut a = entry("aa", "server");
        a.dependencies = vec!["bb".into(), "zz".into()];
        let mut b = entry("bb", "server");
        b.dependencies = vec!["cc".into(), "aa".into()];
        let cat = [a, b, entry("cc", "server")];
        let order: Vec<&str> = with_dependencies(&cat, "aa").iter().map(|e| e.name.as_str()).collect();
        assert_eq!(order, ["cc", "bb", "aa"]);
        assert!(with_dependencies(&cat, "nope").is_empty());
    }

    #[test]
    fn opens_only_the_hub() {
        assert_eq!(page_url(URL, Some("oxmysql")).as_deref(), Some("https://resources.vimp.app/#/r/oxmysql"));
        assert_eq!(page_url(URL, None).as_deref(), Some(URL));
        assert_eq!(page_url("http://localhost:8787", None).as_deref(), Some("http://localhost:8787"));
        assert!(page_url(URL, Some("a\" & calc")).is_none());
        assert!(page_url("http://evil.example", None).is_none());
        assert!(page_url("http://localhost.evil.example", None).is_none());
        assert_eq!(base(Some(" http://127.0.0.1:8787/ ".into())), "http://127.0.0.1:8787");
        assert_eq!(base(None), URL);
    }

    /// Against a live hub (VI-MP/resources' tools/dev.mjs): VIMP_HUB_TEST=http://127.0.0.1:8787
    /// cargo test -p vimp hub::tests::live -- --ignored
    #[test]
    #[ignore]
    fn live() {
        let base = base(std::env::var("VIMP_HUB_TEST").ok());
        let list = fetch(&base).unwrap();
        let root = std::env::temp_dir().join(format!("vimp-hub-live-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&root);
        let places = Places { resources: root.join("resources"), personal: root.join("personal"), backups: root.join("backups") };
        let speedo = list.iter().find(|e| e.name == "vimp-speedometer").expect("the hub lists vimp-speedometer");
        install(&base, speedo, &places).unwrap();
        let dir = places.resources.join("vimp-speedometer");
        assert!(dir.join("fxmanifest.lua").is_file() && dir.join("vimp-resource.json").is_file());
        assert_eq!(marker(&dir).unwrap().version, speedo.version);
        // Again: the earlier copy goes to the backups.
        let again = install(&base, speedo, &places).unwrap();
        assert!(again.backup.unwrap().join("fxmanifest.lua").is_file());
        // A wrong SHA-256 installs nothing.
        let mut bad = speedo.clone();
        bad.name = "oxmysql".into();
        let ox = list.iter().find(|e| e.name == "oxmysql").unwrap();
        bad.version = ox.version.clone();
        assert!(install(&base, &bad, &places).unwrap_err().contains("not the file the hub lists"));
        assert!(!places.resources.join("oxmysql").exists());
        let _ = std::fs::remove_dir_all(&root);
    }

    #[test]
    fn installs_and_keeps_what_it_replaces() {
        let root = std::env::temp_dir().join(format!("vimp-hub-test-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&root);
        let places = Places { resources: root.join("resources"), personal: root.join("personal"), backups: root.join("backups") };
        // The user's own folder of that name is never replaced.
        let own = places.resources.join("speedo");
        std::fs::create_dir_all(&own).unwrap();
        let mut e = entry("speedo", "server");
        e.min_vimp = "999.0.0".into();
        assert!(install(URL, &e, &places).unwrap_err().contains("needs VI:MP"));
        e.min_vimp.clear();
        assert!(install(URL, &e, &places).unwrap_err().contains("did not put it there"));
        assert!(remove(&own, &places).unwrap_err().contains("left as it is"));
        assert!(own.is_dir());
        // A hub folder goes to the backups, not away.
        std::fs::write(own.join(MARKER), r#"{"name":"speedo","version":"1.0.0","kind":"server"}"#).unwrap();
        assert_eq!(installed(&places.resources), [Installed { name: "speedo".into(), version: "1.0.0".into(), kind: "server".into() }]);
        let kept = remove(&own, &places).unwrap();
        assert!(!own.exists() && kept.join(MARKER).is_file());
        let _ = std::fs::remove_dir_all(&root);
    }
}
