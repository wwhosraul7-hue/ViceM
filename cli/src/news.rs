//! VI:MP's news in the launcher (its News tab): a short list the team publishes at https://vimp.app/news.json
//! (public/news.json in VI-MP/web, which deploys on merge). The format is in docs/NEWS.md.
//!
//! The window only shows text: no HTML, no pictures, nothing that runs. Each item has a title and a text in one or
//! more languages, a date, a kind (info, release, event, maintenance) and, at most, one link, which opens only if
//! it is HTTPS on vimp.app (or a subdomain), the VI-MP organization on GitHub, or Discord or Fluxer invites
//! (`safe_link`). The page never gives an address to open: it names an item, and the link is the one read here.
//!
//! `news = off` in config.ini (Settings > Updates) turns it off: nothing is asked. `news_url` points it elsewhere,
//! for a test (plain http only on this PC). Std only: Windows' own curl.exe, as for updates.

use crate::update::{self, Json};

pub const URL: &str = "https://vimp.app/news.json";
/// At most this many items are kept (the newest first, as the file lists them).
const MAX_ITEMS: usize = 20;
/// At most this many languages per text.
const MAX_LANGS: usize = 16;
const TITLE_MAX: usize = 120;
const TEXT_MAX: usize = 1000;
pub const KINDS: [&str; 4] = ["info", "release", "event", "maintenance"];

#[derive(Debug, Clone, PartialEq, Default)]
pub struct Item {
    /// Unique in the list; the page remembers which ones were read by it.
    pub id: String,
    /// YYYY-MM-DD.
    pub date: String,
    /// YYYY-MM-DD after which it is not shown ("" never).
    pub until: String,
    /// One of KINDS (info when the file says anything else).
    pub kind: String,
    /// Shown above the server list until it is read or closed.
    pub pinned: bool,
    /// (language code, text): `en` is the one used when the window's language has none.
    pub title: Vec<(String, String)>,
    pub text: Vec<(String, String)>,
    /// Checked by `safe_link`.
    pub link: Option<String>,
}

/// The feed's address: `news_url` in config.ini (a test), else URL.
pub fn url(configured: Option<String>) -> String {
    configured.map(|u| u.trim().to_string()).filter(|u| !u.is_empty()).unwrap_or_else(|| URL.to_string())
}

/// Plain http only for a feed on this PC; anywhere else, https.
fn local(url: &str) -> bool {
    ["http://127.0.0.1", "http://localhost"].iter().any(|p| url.strip_prefix(p).is_some_and(|r| r.starts_with([':', '/'])))
}

pub fn valid_id(s: &str) -> bool {
    (1..=64).contains(&s.len()) && s.bytes().all(|c| c.is_ascii_lowercase() || c.is_ascii_digit() || matches!(c, b'-' | b'_' | b'.'))
}

/// YYYY-MM-DD, with a month and a day that can be.
pub fn valid_date(s: &str) -> bool {
    let b = s.as_bytes();
    if b.len() != 10 || b[4] != b'-' || b[7] != b'-' || !s.bytes().enumerate().all(|(i, c)| i == 4 || i == 7 || c.is_ascii_digit()) {
        return false;
    }
    let (m, d) = (s[5..7].parse::<u32>().unwrap_or(0), s[8..10].parse::<u32>().unwrap_or(0));
    (1..=12).contains(&m) && (1..=31).contains(&d)
}

/// A language code as launcher/locales has them: en, es, pt-BR.
fn valid_lang(s: &str) -> bool {
    (2..=10).contains(&s.len()) && s.bytes().all(|c| c.is_ascii_alphabetic() || c == b'-') && s.as_bytes()[0].is_ascii_alphabetic()
}

/// A text without control characters (line breaks kept where `lines`), trimmed and cut to `max` characters.
fn clean(s: &str, max: usize, lines: bool) -> String {
    let s: String = s.replace("\r\n", "\n").chars().filter(|c| !c.is_control() || (lines && *c == '\n')).take(max).collect();
    s.trim().to_string()
}

/// A text in one language ("..." is English) or in several ({"en": "...", "es": "..."}).
fn texts(e: &Json, key: &str, max: usize, lines: bool) -> Vec<(String, String)> {
    let mut out: Vec<(String, String)> = Vec::new();
    match e.get(key) {
        Some(Json::Str(s)) => out.push(("en".into(), clean(s, max, lines))),
        Some(Json::Obj(map)) => {
            for (lang, v) in map {
                if let Json::Str(s) = v {
                    if valid_lang(lang) && !out.iter().any(|(l, _)| l.eq_ignore_ascii_case(lang)) && out.len() < MAX_LANGS {
                        out.push((lang.clone(), clean(s, max, lines)));
                    }
                }
            }
        }
        _ => {}
    }
    out.retain(|(_, s)| !s.is_empty());
    out
}

/// The link of an item, if the window may open it: HTTPS on vimp.app or a subdomain of it, the VI-MP organization
/// on GitHub, or an invite on discord.gg or fluxer.gg. Nothing that could be read another way by ShellExecute.
pub fn safe_link(url: &str) -> Option<String> {
    let url = url.trim();
    if url.len() > 300 || url.chars().any(|c| c.is_control() || c.is_whitespace() || matches!(c, '"' | '\'' | '\\' | '<' | '>' | '`' | '^' | '|' | '@')) {
        return None;
    }
    let rest = url.get(..8).filter(|p| p.eq_ignore_ascii_case("https://")).map(|_| &url[8..])?;
    let (host, path) = rest.split_at(rest.find(['/', '?', '#']).unwrap_or(rest.len()));
    let host = host.to_ascii_lowercase();
    if host.contains(':') || host.contains("..") || host.starts_with('.') {
        return None;
    }
    let ok = match host.as_str() {
        "vimp.app" => true,
        h if h.ends_with(".vimp.app") => h.split('.').all(|p| !p.is_empty() && p.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'-')),
        "github.com" => path.len() > 7 && path[..7].eq_ignore_ascii_case("/VI-MP/"),
        "discord.gg" | "fluxer.gg" => path.len() > 1,
        _ => false,
    };
    ok.then(|| url.to_string())
}

fn item(e: &Json) -> Option<Item> {
    let id = e.str("id")?.trim().to_string();
    let date = e.str("date")?.trim().to_string();
    if !valid_id(&id) || !valid_date(&date) {
        return None;
    }
    let title = texts(e, "title", TITLE_MAX, false);
    if title.is_empty() {
        return None;
    }
    let until = e.str("until").map(str::trim).filter(|u| valid_date(u)).unwrap_or_default().to_string();
    let kind = e.str("kind").map(str::trim).filter(|k| KINDS.contains(k)).unwrap_or("info").to_string();
    Some(Item {
        id,
        date,
        until,
        kind,
        pinned: e.truthy("pinned"),
        title,
        text: texts(e, "text", TEXT_MAX, true),
        link: e.str("link").and_then(safe_link),
    })
}

/// `{"news":[...]}` into the items that make sense, one id once, MAX_ITEMS at most.
pub fn parse(text: &str) -> Result<Vec<Item>, String> {
    let json = Json::parse(text.trim_start_matches('\u{feff}')).ok_or("the news are not JSON")?;
    let Some(Json::Arr(list)) = json.get("news") else { return Err("the news have no \"news\" list".into()) };
    let mut out: Vec<Item> = Vec::new();
    for i in list.iter().filter_map(item) {
        if out.len() >= MAX_ITEMS {
            break;
        }
        if !out.iter().any(|o| o.id == i.id) {
            out.push(i);
        }
    }
    Ok(out)
}

/// Downloads and reads the news (10 s and 256 KiB at most).
pub fn fetch(url: &str) -> Result<Vec<Item>, String> {
    let proto = if local(url) { "=http,https" } else { "=https" };
    if !(url.starts_with("https://") || local(url)) {
        return Err(format!("{url} is not an https address"));
    }
    let out = update::tool("curl")
        .args(["-fsSL", "--proto", proto, "--proto-redir", proto, "--max-time", "10", "--max-filesize", "262144", "-A"])
        .arg(format!("VI-MP-launcher/{}", update::current()))
        .arg(url)
        .output()
        .map_err(|e| format!("cannot run curl.exe ({e})"))?;
    if !out.status.success() {
        let err = String::from_utf8_lossy(&out.stderr).trim().trim_start_matches("curl: ").to_string();
        return Err(if err.is_empty() { "no answer".into() } else { err });
    }
    parse(&String::from_utf8_lossy(&out.stdout))
}

/// The items for the page: [{ id, date, until, kind, pinned, title: { lang: text }, text: { ... }, link }], where
/// link only says whether there is one (the page asks for it by id).
pub fn json(items: &[Item], jstr: impl Fn(&str) -> String) -> String {
    let map = |v: &[(String, String)]| v.iter().map(|(l, s)| format!("{}:{}", jstr(l), jstr(s))).collect::<Vec<_>>().join(",");
    let rows: Vec<String> = items
        .iter()
        .map(|i| {
            format!(
                "{{\"id\":{},\"date\":{},\"until\":{},\"kind\":{},\"pinned\":{},\"title\":{{{}}},\"text\":{{{}}},\"link\":{}}}",
                jstr(&i.id),
                jstr(&i.date),
                jstr(&i.until),
                jstr(&i.kind),
                i.pinned,
                map(&i.title),
                map(&i.text),
                i.link.is_some(),
            )
        })
        .collect();
    format!("[{}]", rows.join(","))
}

#[cfg(test)]
mod tests {
    use super::*;

    const FEED: &str = r#"{"news":[
        {"id":"launcher-news","date":"2026-12-14","kind":"release","pinned":true,
         "title":{"en":"News in the launcher","es":"Novedades en el launcher"},
         "text":{"en":"Line one\nLine two","es":"Línea uno"},"link":"https://vimp.app/#instalar"},
        {"id":"plain","date":"2026-12-01","title":"Only English","text":"Hi","kind":"party","link":"https://evil.example/x"},
        {"id":"launcher-news","date":"2026-12-02","title":"Same id again"},
        {"id":"Bad Id","date":"2026-12-01","title":"x"},
        {"id":"no-date","title":"x"},
        {"id":"bad-date","date":"2026-13-01","title":"x"},
        {"id":"no-title","date":"2026-12-01","title":{"es":""}},
        {"id":"with-until","date":"2026-12-01","until":"2026-12-20","title":{"es":"Solo español"}}
    ]}"#;

    #[test]
    fn reads_the_items_that_make_sense() {
        let got = parse(FEED).unwrap();
        assert_eq!(got.iter().map(|i| i.id.as_str()).collect::<Vec<_>>(), ["launcher-news", "plain", "with-until"]);
        let a = &got[0];
        assert_eq!((a.kind.as_str(), a.pinned, a.date.as_str()), ("release", true, "2026-12-14"));
        assert_eq!(a.title, vec![("en".into(), "News in the launcher".into()), ("es".into(), "Novedades en el launcher".into())]);
        assert_eq!(a.text[0].1, "Line one\nLine two", "line breaks stay in the text");
        assert_eq!(a.link.as_deref(), Some("https://vimp.app/#instalar"));
        // A plain string is English; an unknown kind is info; a link elsewhere is dropped.
        let b = &got[1];
        assert_eq!((b.kind.as_str(), b.title[0].0.as_str(), b.link.is_none()), ("info", "en", true));
        assert_eq!(got[2].until, "2026-12-20");
        assert!(parse("[]").is_err());
        assert!(parse("not json").is_err());
        assert_eq!(parse(r#"{"news":[]}"#).unwrap(), vec![]);
    }

    #[test]
    fn keeps_at_most_twenty() {
        let many: Vec<String> = (0..30).map(|n| format!(r#"{{"id":"n{n}","date":"2026-12-01","title":"T{n}"}}"#)).collect();
        let got = parse(&format!(r#"{{"news":[{}]}}"#, many.join(","))).unwrap();
        assert_eq!(got.len(), MAX_ITEMS);
        assert_eq!(got[0].id, "n0", "in the file's order");
    }

    #[test]
    fn texts_lose_control_characters_and_are_cut() {
        let long = "x".repeat(500);
        let got = parse(&format!(r#"{{"news":[{{"id":"a","date":"2026-12-01","title":"A\u0007B\nC {long}","text":"one\r\ntwo\u0000"}}]}}"#)).unwrap();
        assert!(got[0].title[0].1.starts_with("ABC "), "no bell, no line break in a title");
        assert_eq!(got[0].title[0].1.chars().count(), TITLE_MAX);
        assert_eq!(got[0].text[0].1, "one\ntwo");
    }

    #[test]
    fn opens_only_known_places() {
        for ok in [
            "https://vimp.app",
            "https://vimp.app/docs#hosting",
            "https://resources.vimp.app/#/r/vimp-speedometer",
            "HTTPS://VIMP.APP/natives",
            "https://github.com/VI-MP/VI-MP/releases/tag/v0.3.1",
            "https://github.com/vi-mp/resources",
            "https://discord.gg/PAAVfqVw6M",
            "https://fluxer.gg/d1mOVKb1",
        ] {
            assert_eq!(safe_link(ok).as_deref(), Some(ok), "{ok}");
        }
        for bad in [
            "http://vimp.app",
            "https://vimp.app.evil.example/x",
            "https://evilvimp.app/",
            "https://vimp.app@evil.example/",
            "https://vimp.app:8443/",
            "https://github.com/someone/VI-MP",
            "https://github.com/VI-MP",
            "https://discord.gg/",
            "https://discord.com/invite/x",
            "javascript:alert(1)",
            "file:///C:/Windows/System32/calc.exe",
            "https://vimp.app/\" & calc",
            "https://vimp.app/a b",
            "https://..vimp.app/",
            "",
        ] {
            assert_eq!(safe_link(bad), None, "{bad}");
        }
    }

    #[test]
    fn checks_ids_and_dates() {
        assert!(valid_id("launcher-news") && valid_id("v0.3.1") && valid_id("a_b"));
        assert!(!valid_id("") && !valid_id("Bad") && !valid_id("a b") && !valid_id(&"a".repeat(65)));
        assert!(valid_date("2026-12-14") && !valid_date("2026-12-1") && !valid_date("2026-00-10") && !valid_date("2026-12-32") && !valid_date("2026/12/14"));
    }

    #[test]
    fn the_feed_is_vimp_app_unless_a_test_says_otherwise() {
        assert_eq!(url(None), URL);
        assert_eq!(url(Some("  ".into())), URL);
        assert_eq!(url(Some("http://127.0.0.1:8788/news.json".into())), "http://127.0.0.1:8788/news.json");
        assert!(local("http://127.0.0.1:8788/news.json") && local("http://localhost/news.json"));
        assert!(!local("http://localhost.evil.example/news.json") && !local("http://vimp.app/news.json"));
    }

    #[test]
    fn the_example_in_the_docs_reads() {
        let doc = include_str!("../../docs/NEWS.md");
        let json = doc.split("```json").nth(1).and_then(|r| r.split("```").next()).expect("docs/NEWS.md has a json example");
        let got = parse(json).unwrap();
        assert_eq!(got.len(), 1);
        let i = &got[0];
        assert_eq!((i.id.as_str(), i.kind.as_str(), i.pinned, i.until.as_str()), ("maintenance-2026-12-20", "maintenance", true, "2026-12-20"));
        assert_eq!(i.text[0].1, "From 10:00 to 12:00 UTC.\nYour progress is kept.");
        assert!(i.link.is_some());
    }

    #[test]
    fn the_page_gets_the_texts_but_not_the_link() {
        let got = parse(FEED).unwrap();
        let j = json(&got[..1], |s| format!("{s:?}"));
        assert!(j.contains(r#""title":{"en":"News in the launcher","es":"Novedades en el launcher"}"#), "{j}");
        assert!(j.contains(r#""link":true"#) && !j.contains("https://vimp.app"), "{j}");
    }
}
