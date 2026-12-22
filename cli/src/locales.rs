//! The launcher's languages: launcher/locales/*.json, put into vimp.exe by cli/build.rs (every file in that
//! folder, so a new language needs no Rust). en.json is the source; the page (launcher/app.js, t()) shows a
//! text in English when a language does not have it yet. How to add or fix one: docs/TRANSLATING.md.

/// (served path, bytes): "launcher/locales/es.json", ...
pub static FILES: &[(&str, &[u8])] = include!(concat!(env!("OUT_DIR"), "/locales.rs"));

/// The codes there is a file for ("en", "es", "pt-BR"...).
pub fn codes() -> impl Iterator<Item = &'static str> {
    FILES.iter().filter_map(|(p, _)| p.strip_prefix("launcher/locales/")?.strip_suffix(".json")).filter(|c| *c != "languages")
}

/// config.ini's `language`: one of the codes above (empty: Windows' own, no key).
pub fn check(v: &str) -> Result<String, String> {
    codes().find(|c| c.eq_ignore_ascii_case(v)).map(str::to_string).ok_or_else(|| {
        format!("language: {v} is not one of {}", codes().collect::<Vec<_>>().join(", "))
    })
}

pub fn launch_language(window: Option<String>, config: Option<String>) -> String {
    [window, config].into_iter().flatten().find_map(|s| check(&s).ok()).unwrap_or_default()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn language_passed_to_the_game() {
        assert_eq!(launch_language(Some("pt-br".into()), Some("en".into())), "pt-BR");
        assert_eq!(launch_language(None, Some("fr".into())), "fr");
        assert_eq!(launch_language(Some("invalid".into()), None), "");
        assert_eq!(launch_language(None, None), "");
    }
    use crate::update::Json;

    fn json(code: &str) -> Vec<(String, Json)> {
        let (_, b) = FILES.iter().find(|(p, _)| *p == format!("launcher/locales/{code}.json")).unwrap();
        match Json::parse(std::str::from_utf8(b).unwrap().trim_start_matches('\u{feff}')) {
            Some(Json::Obj(o)) => o,
            _ => panic!("{code}.json is not a JSON object"),
        }
    }

    /// The {placeholders} and <tags> of a text, in order of appearance, sorted.
    fn marks(s: &str) -> Vec<String> {
        let mut out = Vec::new();
        let b = s.as_bytes();
        let mut i = 0;
        while i < b.len() {
            let close = match b[i] {
                b'{' => b'}',
                b'<' => b'>',
                _ => {
                    i += 1;
                    continue;
                }
            };
            match s[i + 1..].find(close as char) {
                Some(n) if s[i + 1..i + 1 + n].trim_start_matches('/').chars().all(|c| c.is_ascii_alphanumeric() || c == '_') && n > 0 => {
                    out.push(s[i..i + 2 + n].to_string());
                    i += n + 2;
                }
                _ => i += 1,
            }
        }
        out.sort();
        out
    }

    fn plural_base(k: &str) -> &str {
        ["zero", "one", "two", "few", "many", "other"].iter().find_map(|f| k.strip_suffix(&format!(".{f}")[..])).unwrap_or(k)
    }

    #[test]
    fn languages_json_lists_every_file() {
        let (_, b) = FILES.iter().find(|(p, _)| *p == "launcher/locales/languages.json").expect("languages.json");
        let Some(Json::Arr(list)) = Json::parse(std::str::from_utf8(b).unwrap()) else { panic!("languages.json is not a list") };
        let listed: Vec<String> = list.iter().map(|l| l.str("code").expect("code").to_string()).collect();
        assert!(list.iter().all(|l| l.str("name").is_some_and(|n| !n.is_empty())), "every language needs its own name");
        for c in codes() {
            assert!(listed.iter().any(|l| l == c), "{c}.json is not in languages.json");
        }
        for l in &listed {
            assert!(codes().any(|c| c == l), "languages.json lists {l}, but there is no {l}.json");
        }
    }

    #[test]
    fn translations_match_english() {
        let en = json("en");
        let get = |k: &str| en.iter().find(|(x, _)| x == k).map(|(_, v)| v);
        for code in codes().filter(|c| *c != "en") {
            for (k, v) in json(code) {
                if k.starts_with('_') {
                    continue;
                }
                let base = plural_base(&k);
                let Some(Json::Str(src)) = get(&k).or_else(|| (base != k).then(|| get(&format!("{base}.other"))).flatten()) else {
                    panic!("{code}.json: \"{k}\" is not in en.json (renamed or removed?)");
                };
                let Json::Str(v) = v else { panic!("{code}.json: \"{k}\" is not text") };
                assert!(!v.trim().is_empty(), "{code}.json: \"{k}\" is empty");
                // A singular may leave out {n} ("one server" rather than "1 server").
                let singular = ["zero", "one", "two"].iter().any(|f| k.ends_with(&format!(".{f}")[..]));
                let keep = |m: Vec<String>| m.into_iter().filter(|x| !(singular && x == "{n}")).collect::<Vec<_>>();
                assert_eq!(keep(marks(&v)), keep(marks(src)), "{code}.json: \"{k}\" must keep the same {{placeholders}} and <tags> as English");
            }
        }
    }

    #[test]
    fn checks_the_setting() {
        assert_eq!(check("es").as_deref(), Ok("es"));
        assert_eq!(check("pt-br").as_deref(), Ok("pt-BR"));
        assert!(check("xx").is_err());
        assert!(marks("a {n} <b>x</b> {}").len() == 3);
    }
}
