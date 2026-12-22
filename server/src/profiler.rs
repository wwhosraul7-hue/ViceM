//! The server console's `profiler` (docs/CONSOLE.md): what each resource's scripts ran, frame by frame (a frame is a
//! server tick), as FiveM's profiler records it. The twin of `client/profiler.h`: both write the same file, Chrome's
//! trace format.

use std::collections::{BTreeMap, HashMap};
use std::fmt::Write;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Mutex;
use std::time::Instant;

/// About 30 s of a busy server: the recording stops there.
const MAX_SLICES: usize = 300_000;
/// A script may make up scope names without end.
const MAX_NAMES: usize = 20_000;
const MAX_NAME: usize = 200;
/// `enter` while nothing records: `leave` of it does nothing.
pub const OFF: usize = usize::MAX;

const PAGE: &str = include_str!("profiler.html");
const MARK: &str = "/*TRACE*/null";

#[derive(Clone, Copy, PartialEq, Debug)]
enum Kind {
    Frame,
    /// A call into a resource.
    Resource,
    /// Inside one: a thread, a handler, or ProfilerEnterScope.
    Scope,
}

#[derive(Clone, Copy, Debug)]
struct Slice {
    /// Microseconds since the recording began.
    at: u64,
    took: u64,
    name: u32,
    res: u32,
    kind: Kind,
}

struct Open {
    at: u64,
    name: u32,
    res: u32,
    kind: Kind,
    kept: bool,
    /// ProfilerEnterScope's: only these does ProfilerExitScope end.
    own: bool,
}

#[derive(Default)]
struct Recording {
    on: bool,
    /// How many frames are left; 0: until it is stopped.
    left: u32,
    frames: usize,
    frame_at: Option<u64>,
    only: String,
    open: Vec<Open>,
    slices: Vec<Slice>,
    strings: Vec<String>,
    ids: HashMap<String, u32>,
    js_timers: Option<Vec<(String, String, u64, u64)>>,
    js_timers_dropped: u64,
    js_timers_failed: bool,
}

impl Recording {
    fn id(&mut self, s: &str) -> u32 {
        let mut end = s.len().min(MAX_NAME);
        while !s.is_char_boundary(end) {
            end -= 1;
        }
        let s = &s[..end];
        if let Some(i) = self.ids.get(s) {
            return *i;
        }
        let s = if self.strings.len() >= MAX_NAMES { "(more names)" } else { s };
        if let Some(i) = self.ids.get(s) {
            return *i;
        }
        let i = self.strings.len() as u32;
        self.strings.push(s.to_string());
        self.ids.insert(s.to_string(), i);
        i
    }

    fn close_to(&mut self, depth: usize, now: u64) {
        while self.open.len() > depth {
            let Some(o) = self.open.pop() else { return };
            if o.kept {
                self.slices.push(Slice { at: o.at, took: now.saturating_sub(o.at), name: o.name, res: o.res, kind: o.kind });
            }
        }
    }

    /// Whether there was a frame to end.
    fn end_frame(&mut self, now: u64) -> bool {
        self.close_to(0, now);
        let Some(at) = self.frame_at.take() else { return false };
        self.frames += 1;
        self.slices.push(Slice { at, took: now.saturating_sub(at), name: 0, res: 0, kind: Kind::Frame });
        true
    }

    fn json(&self, side: &str) -> String {
        let mut out = String::with_capacity(400 + self.slices.len() * 130);
        let _ = write!(
            out,
            "{{\"displayTimeUnit\":\"ms\",\"otherData\":{{\"app\":\"VI:MP\",\"side\":\"{side}\",\"frames\":{}",
            self.frames
        );
        if self.js_timers_failed {
            out.push_str(",\"jsTimerError\":true");
        }
        if let Some(timers) = &self.js_timers {
            let _ = write!(out, ",\"jsTimerDropped\":{},\"jsTimers\":[", self.js_timers_dropped);
            for (i, (res, kind, count, us)) in timers.iter().enumerate() {
                if i > 0 { out.push(','); }
                out.push_str("{\"resource\":\"");
                escape(&mut out, res);
                out.push_str("\",\"kind\":\"");
                escape(&mut out, kind);
                let _ = write!(out, "\",\"count\":{count},\"us\":{us}}}");
            }
            out.push(']');
        }
        let _ = write!(out, "}},\"traceEvents\":[\
             {{\"name\":\"process_name\",\"ph\":\"M\",\"pid\":1,\"tid\":1,\"args\":{{\"name\":\"VI:MP {side}\"}}}},\
             {{\"name\":\"thread_name\",\"ph\":\"M\",\"pid\":1,\"tid\":1,\"args\":{{\"name\":\"Frames\"}}}},\
             {{\"name\":\"thread_name\",\"ph\":\"M\",\"pid\":1,\"tid\":2,\"args\":{{\"name\":\"Resources\"}}}}"
        );
        // In the order they began, the outer one first; a slice is written when it ends, so the outer one is later.
        let mut order: Vec<usize> = (0..self.slices.len()).collect();
        order.sort_by_key(|&i| (self.slices[i].at, std::cmp::Reverse(self.slices[i].took), std::cmp::Reverse(i)));
        let mut n = 0;
        for i in order {
            let s = &self.slices[i];
            let (name, res) = (&self.strings[s.name as usize], &self.strings[s.res as usize]);
            out.push_str(",{\"name\":\"");
            match s.kind {
                Kind::Frame => {
                    n += 1;
                    let _ = write!(out, "frame {n}\",\"cat\":\"frame\"");
                }
                Kind::Resource => {
                    escape(&mut out, name);
                    out.push_str(" (");
                    escape(&mut out, res);
                    out.push_str(")\",\"cat\":\"resource\"");
                }
                Kind::Scope => {
                    escape(&mut out, name);
                    out.push_str("\",\"cat\":\"scope\"");
                }
            }
            let tid = if s.kind == Kind::Frame { 1 } else { 2 };
            let _ = write!(out, ",\"ph\":\"X\",\"pid\":1,\"tid\":{tid},\"ts\":{},\"dur\":{}", s.at, s.took);
            if s.kind != Kind::Frame {
                out.push_str(",\"args\":{\"resource\":\"");
                escape(&mut out, res);
                out.push_str("\"}");
            }
            out.push('}');
        }
        out.push_str("]}");
        out
    }
}

/// For a JSON string that may stand inside a page's `<script>`.
fn escape(out: &mut String, s: &str) {
    for c in s.chars() {
        match c {
            '"' | '\\' => {
                out.push('\\');
                out.push(c);
            }
            c if (c as u32) < 0x20 || c == '<' || c == '\u{7f}' => {
                let _ = write!(out, "\\u{:04x}", c as u32);
            }
            c => out.push(c),
        }
    }
}

/// A file name of ours, with no folder: letters, digits, `-`, `_` and `.`, and `.json` at the end.
fn file_name(s: &str) -> Option<String> {
    let s = s.strip_suffix(".json").unwrap_or(s);
    let ok = !s.is_empty() && s.len() <= 60 && !s.starts_with('.') && s.bytes().all(|c| c.is_ascii_alphanumeric() || b"-_.".contains(&c));
    ok.then(|| format!("{s}.json"))
}

/// The viewer's page with a recording in it.
fn page(json: &str) -> String {
    PAGE.replacen(MARK, &json.replace('<', "\\u003c"), 1)
}

pub(crate) struct TickCallback {
    pub id: u64,
    /// Microseconds from the start of its own resource turn.
    pub at: u64,
    pub took: u64,
}

pub struct Profiler {
    /// Read at every call into a script, so without the lock.
    on: AtomicBool,
    zero: Instant,
    rec: Mutex<Recording>,
}

impl Default for Profiler {
    fn default() -> Self {
        Profiler { on: AtomicBool::new(false), zero: Instant::now(), rec: Mutex::default() }
    }
}

impl Profiler {
    pub fn on(&self) -> bool {
        self.on.load(Ordering::Relaxed)
    }

    pub(crate) fn recording_filter(&self) -> String {
        self.rec.lock().unwrap().only.clone()
    }

    pub(crate) fn ending_frame(&self) -> bool {
        let r = self.rec.lock().unwrap();
        let closing = r.open.iter().filter(|o| o.kept).count() + usize::from(r.frame_at.is_some());
        r.on && (r.slices.len().saturating_add(closing) >= MAX_SLICES || (r.left == 1 && r.frame_at.is_some()))
    }

    pub(crate) fn js_timers(&self, rows: Vec<(String, String, u64, u64)>, dropped: u64) {
        let mut r = self.rec.lock().unwrap();
        if r.on {
            r.js_timers = Some(rows);
            r.js_timers_dropped = dropped;
        }
    }

    pub(crate) fn js_timers_failed(&self) {
        let mut r = self.rec.lock().unwrap();
        if r.on { r.js_timers_failed = true; }
    }

    fn now(&self) -> u64 {
        self.zero.elapsed().as_micros() as u64
    }

    fn push(&self, kind: Kind, res: &str, name: &str, own: bool) -> usize {
        if !self.on() {
            return OFF;
        }
        let mut r = self.rec.lock().unwrap();
        let kept = r.frame_at.is_some() && r.slices.len() < MAX_SLICES && (r.only.is_empty() || r.only == res);
        let (name, res) = if kept { (r.id(name), r.id(res)) } else { (0, 0) };
        r.open.push(Open { at: self.now(), name, res, kind, kept, own });
        r.open.len() - 1
    }

    /// A call into `res`: what it returns goes to `leave`, which also closes the scopes the call left open.
    pub fn enter(&self, res: &str, why: &str) -> usize {
        self.push(Kind::Resource, res, why, false)
    }

    /// `own`: the script's (ProfilerEnterScope), not one of its threads or handlers.
    pub fn scope(&self, res: &str, name: &str, own: bool) -> usize {
        self.push(Kind::Scope, res, name, own)
    }

    /// Every resource's turn in the open call `depth`, timed by the JavaScript or C# host: its name, when it began
    /// (microseconds after the host did) and how long it was. How long the call took to reach the host is not known:
    /// what the turns called here, on this clock, tells it.
    pub(crate) fn turns(&self, depth: usize, why: &str, turns: &[(&str, u64, u64)], callbacks: &BTreeMap<&str, Vec<TickCallback>>) {
        if depth == OFF || !self.on() {
            return;
        }
        let now = self.now();
        let mut r = self.rec.lock().unwrap();
        let Some(from) = r.open.get(depth).map(|o| o.at) else { return };
        let Some(hosts) = turns.iter().map(|t| t.1 + t.2).max() else { return };
        let spare = now.saturating_sub(from + hosts);
        // What each turn called: slices of its resource that began in it.
        let calls: Vec<(u64, u64)> = turns
            .iter()
            .map(|&(res, at, took)| {
                let (Some(&id), at) = (r.ids.get(res), from + at) else { return (u64::MAX, 0) };
                let of = r.slices.iter().rev().take_while(|s| s.at + s.took >= from);
                of.filter(|s| s.res == id && s.at >= at && s.at < at + took + spare && s.at + s.took <= at + took + spare)
                    .fold((u64::MAX, 0), |(a, b), s| (a.min(s.at), b.max(s.at + s.took)))
            })
            .collect();
        let late = turns.iter().zip(&calls).map(|(t, c)| c.1.saturating_sub(from + t.1 + t.2)).max().unwrap_or(0).min(spare);
        let mut free = from;
        for (&(res, at, took), c) in turns.iter().zip(&calls) {
            let begin = (from + at + late).min(c.0).max(free);
            let end = (from + at + late + took).max(c.1).max(begin);
            free = end;
            if r.frame_at.is_some() && r.slices.len() < MAX_SLICES && (r.only.is_empty() || r.only == res) {
                let (name, res_id) = (r.id(why), r.id(res));
                r.slices.push(Slice { at: begin, took: end - begin, name, res: res_id, kind: Kind::Resource });
                if let Some(children) = callbacks.get(res) {
                    for child in children {
                        if r.slices.len() >= MAX_SLICES {
                            break;
                        }
                        if child.at > took || child.at > end - begin {
                            continue;
                        }
                        let at = begin + child.at;
                        let name = r.id(&format!("setTick #{}", child.id));
                        r.slices.push(Slice { at, took: child.took.min(end - at), name, res: res_id, kind: Kind::Scope });
                    }
                }
            }
        }
    }

    pub fn leave(&self, depth: usize) {
        if depth != OFF && self.on() {
            let now = self.now();
            self.rec.lock().unwrap().close_to(depth, now);
        }
    }

    /// ProfilerExitScope: the innermost scope the script opened; never the thread or the call it was opened in.
    pub fn exit_scope(&self) {
        if !self.on() {
            return;
        }
        let now = self.now();
        let mut r = self.rec.lock().unwrap();
        if r.open.last().is_some_and(|o| o.own) {
            let depth = r.open.len() - 1;
            r.close_to(depth, now);
        }
    }

    /// A new frame (tick) begins. When that ends the recording (its last frame, or no more room), what to say.
    pub fn frame(&self) -> Option<String> {
        if !self.on() {
            return None;
        }
        let now = self.now();
        let mut r = self.rec.lock().unwrap();
        let ended = r.end_frame(now);
        let mut done = r.slices.len() >= MAX_SLICES;
        let full = done;
        if ended && r.left > 0 {
            r.left -= 1;
            done |= r.left == 0;
        }
        if !done {
            r.frame_at = Some(now);
            return None;
        }
        r.on = false;
        self.on.store(false, Ordering::Relaxed);
        let why = if full { " (it is full)" } else { "" };
        Some(format!("profiler: stopped after {} frames{why}: profiler view, or profiler save <name>", r.frames))
    }

    fn start(&self, frames: u32, only: &str) {
        let mut r = self.rec.lock().unwrap();
        *r = Recording { on: true, left: frames, only: only.to_string(), strings: vec![String::new()], ..Default::default() };
        self.on.store(true, Ordering::Relaxed);
    }

    fn stop(&self) -> bool {
        let now = self.now();
        let mut r = self.rec.lock().unwrap();
        if !r.on {
            return false;
        }
        r.end_frame(now);
        r.on = false;
        self.on.store(false, Ordering::Relaxed);
        true
    }

    pub fn json(&self) -> String {
        self.rec.lock().unwrap().json("server")
    }

    /// A console line whose first word is `profiler`; `dir` is where `save` and `view` write. What to print.
    pub fn command(&self, words: &[&str], dir: &Path, started: &[String]) -> Vec<String> {
        let one = |s: String| vec![s];
        let what = words.get(1).map(|w| w.to_ascii_lowercase()).unwrap_or_default();
        let arg = words.get(2).copied().unwrap_or("");
        let (recording, empty) = {
            let r = self.rec.lock().unwrap();
            (r.on, r.slices.is_empty())
        };
        match what.as_str() {
            "" | "help" => [
                "profiler record <frames>: records what every resource's scripts run in so many frames (server ticks)",
                "profiler record start: records until profiler record stop",
                "profiler resource <name> [frames]: records only that resource",
                "profiler status: whether it records, and what it holds",
                "profiler view [name]: writes the recording, or a saved one, as a page to open in a browser",
                "profiler save <name>: keeps it as name.json, which ui.perfetto.dev and chrome://tracing open too",
            ]
            .map(String::from)
            .to_vec(),
            "status" => {
                let r = self.rec.lock().unwrap();
                let rec = match (r.on, r.left) {
                    (false, _) => "Recording: No".to_string(),
                    (true, 0) => "Recording: Yes".to_string(),
                    (true, n) => format!("Recording: Yes ({n} frames left)"),
                };
                vec![rec, format!("Buffer: {} events over {} frames", r.slices.len() - r.frames, r.frames)]
            }
            "record" | "resource" if arg == "stop" => {
                one(if self.stop() { "Stopped the recording: profiler view, or profiler save <name>" } else { "No active recording" }.into())
            }
            "record" | "resource" => {
                let only = if what == "resource" { arg } else { "" };
                let count = if what == "resource" { words.get(3).copied().unwrap_or("start") } else { arg };
                let frames = if count == "start" { Some(0) } else { count.parse::<u32>().ok().filter(|n| (1..=100_000).contains(n)) };
                let Some(frames) = frames.filter(|_| !arg.is_empty()) else {
                    return one(if what == "record" { "profiler record start | <frames> | stop" } else { "profiler resource <name> [frames] | stop" }.into());
                };
                if recording {
                    return one("A recording is already taking place".into());
                }
                if !only.is_empty() && !started.iter().any(|s| s == only) {
                    return one(format!("no resource {only} is started"));
                }
                self.start(frames, only);
                one(if frames > 0 { format!("Started recording {frames} frames") } else { "Started recording: profiler record stop ends it".into() })
            }
            "save" | "savejson" | "view" => {
                let file = if arg.is_empty() { None } else { file_name(arg) };
                if file.is_none() && (what != "view" || !arg.is_empty()) {
                    return one("profiler save <name>, profiler view [name]: letters, digits, - and _".into());
                }
                let saved = what == "view" && file.is_some();
                if !saved && recording {
                    return one("it is still recording: profiler record stop first".into());
                }
                if !saved && empty {
                    return one("nothing recorded yet: profiler record <frames>".into());
                }
                let r = match file {
                    Some(f) if saved => std::fs::read_to_string(dir.join(&f)).and_then(|j| put(dir, &f.replace(".json", ".html"), &page(&j))),
                    Some(f) => put(dir, &f, &self.json()),
                    None => put(dir, "view.html", &page(&self.json())),
                };
                one(match r {
                    Ok(p) if what == "view" => format!("Open this page in a browser: {}", p.display()),
                    Ok(p) => format!("Saved: {}", p.display()),
                    Err(e) => format!("profiler {what}: {e}"),
                })
            }
            _ => one(format!("profiler {what} is not one of its commands: see profiler help")),
        }
    }
}

fn put(dir: &Path, name: &str, text: &str) -> std::io::Result<PathBuf> {
    std::fs::create_dir_all(dir)?;
    let p = dir.join(name);
    std::fs::write(&p, text)?;
    Ok(std::path::absolute(&p).unwrap_or(p))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn names(j: &str) -> Vec<String> {
        j.split("{\"name\":\"").filter(|s| s.contains("\"ph\":\"X\"")).map(|s| s.split("\",\"").next().unwrap().to_string()).collect()
    }

    fn words(p: &Profiler, line: &str, dir: &Path) -> Vec<String> {
        p.command(&line.split_whitespace().collect::<Vec<_>>(), dir, &["chat".to_string()])
    }

    #[test]
    fn records_frames_calls_and_scopes() {
        let p = Profiler::default();
        let dir = std::env::temp_dir().join(format!("vimp-prof-{}", std::process::id()));
        assert_eq!(p.enter("chat", "tick"), OFF, "nothing while it does not record");
        assert_eq!(words(&p, "profiler record 2", &dir), ["Started recording 2 frames"]);
        assert_eq!(words(&p, "profiler record 5", &dir), ["A recording is already taking place"]);
        let early = p.enter("chat", "before the first frame");
        p.leave(early);
        assert!(p.frame().is_none());
        let call = p.enter("chat", "event [</script>]");
        let thread = p.scope("chat", "chat/server.lua:3", false);
        p.scope("chat", "ended", true);
        std::thread::sleep(std::time::Duration::from_millis(1));
        p.exit_scope();
        p.exit_scope(); // the thread is not the script's to end
        p.scope("chat", "left open", true);
        std::thread::sleep(std::time::Duration::from_millis(1));
        p.leave(thread);
        p.leave(call);
        assert!(p.frame().is_none());
        assert!(p.frame().unwrap().starts_with("profiler: stopped after 2 frames"));
        assert!(!p.on());
        let j = p.json();
        assert_eq!(names(&j)[..], ["frame 1", "event [\\u003c/script>] (chat)", "chat/server.lua:3", "ended", "left open", "frame 2"]);
        assert_eq!(words(&p, "profiler status", &dir), ["Recording: No", "Buffer: 4 events over 2 frames"]);

        assert!(words(&p, "profiler save one", &dir)[0].starts_with("Saved: "));
        for bad in ["profiler save ../x", "profiler save", "profiler view a/b", "profiler save .x"] {
            assert!(words(&p, bad, &dir)[0].contains("letters, digits"), "{bad}");
        }
        for (line, file) in [("profiler view", "view.html"), ("profiler view one", "one.html")] {
            assert!(words(&p, line, &dir)[0].starts_with("Open this page"), "{line}");
            let html = std::fs::read_to_string(dir.join(file)).unwrap();
            assert!(html.contains("frame 2") && !html.contains(MARK));
            assert_eq!(html.matches("</script>").count(), 1, "a name cannot end the page's script");
        }
        std::fs::remove_dir_all(&dir).unwrap();
    }

    /// The host of JavaScript or C# took a while to get the call: the turns go around what they called.
    #[test]
    fn turns_of_another_process() {
        let p = Profiler::default();
        p.command(&["profiler", "record", "start"], &std::env::temp_dir(), &["a".to_string()]);
        p.frame();
        let sleep = |ms| std::thread::sleep(std::time::Duration::from_millis(ms));
        let tick = p.enter("JavaScript", "every resource's tick");
        sleep(4); // on its way
        let began = Instant::now();
        let us = || began.elapsed().as_micros() as u64;
        let mut turns = Vec::new();
        for res in ["a", "b"] {
            let at = us();
            sleep(1);
            p.scope(res, "work", true);
            sleep(1);
            p.exit_scope();
            turns.push((res, at, us() - at));
        }
        sleep(2); // on its way back
        let callbacks = BTreeMap::from([
            ("a", vec![TickCallback { id: 1, at: 100, took: 200 }, TickCallback { id: 7, at: u64::MAX, took: 1 }]),
            ("b", vec![TickCallback { id: 1, at: 50, took: u64::MAX }]),
        ]);
        p.turns(tick, "tick", &turns, &callbacks);
        p.leave(tick);
        let r = p.rec.lock().unwrap();
        let find = |name: &str, res: &str| {
            let s = r.slices.iter().find(|s| r.strings[s.name as usize] == name && r.strings[s.res as usize] == res).unwrap();
            (s.at, s.at + s.took)
        };
        let whole = find("every resource's tick", "JavaScript");
        let mut last = whole.0 + 3500;
        for res in ["a", "b"] {
            let (turn, work) = (find("tick", res), find("work", res));
            assert!(last <= turn.0 && turn.0 <= work.0 && work.1 <= turn.1, "{res}: {whole:?} {turn:?} {work:?}");
            last = turn.1;
        }
        assert!(last <= whole.1);
        let turn = find("tick", "a");
        assert_eq!(find("setTick #1", "a"), (turn.0 + 100, turn.0 + 300));
        let turn = find("tick", "b");
        assert_eq!(find("setTick #1", "b"), (turn.0 + 50, turn.1), "callback duration is clamped to the turn");
        assert!(!r.ids.contains_key("setTick #7"), "a callback outside the turn is ignored");
    }

    #[test]
    fn one_resource_and_wrong_words() {
        let p = Profiler::default();
        let dir = std::env::temp_dir();
        assert_eq!(words(&p, "profiler resource nothere 3", &dir), ["no resource nothere is started"]);
        assert_eq!(words(&p, "profiler view", &dir), ["nothing recorded yet: profiler record <frames>"]);
        for bad in ["profiler record", "profiler record 0", "profiler record -1", "profiler record 1000000", "profiler resource"] {
            assert!(!p.on() && words(&p, bad, &dir)[0].starts_with("profiler re"), "{bad}");
        }
        assert_eq!(words(&p, "profiler resource chat", &dir), ["Started recording: profiler record stop ends it"]);
        p.frame();
        for res in ["chat", "other"] {
            let d = p.enter(res, "tick");
            p.leave(d);
        }
        assert!(words(&p, "profiler view", &dir)[0].contains("still recording"));
        assert!(words(&p, "profiler record stop", &dir)[0].starts_with("Stopped"));
        assert_eq!(words(&p, "profiler record stop", &dir), ["No active recording"]);
        assert_eq!(names(&p.json())[..], ["frame 1", "tick (chat)"]);
    }
}
