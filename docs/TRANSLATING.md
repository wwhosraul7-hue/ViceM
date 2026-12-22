# Translating VI:MP

The launcher (`vimp.exe`'s window) shows its texts in the player's language: the one picked in
**Settings > Language**, or Windows' own when that is **Automatic**. Any text a language does not have yet
shows in English, so a translation can be added a piece at a time.

Today: English, Español, Português (Brasil), Français, Deutsch. They are first versions and still want a
native speaker's read: fixes are as welcome as new languages.

## Where the texts are

```text
launcher/locales/
|-- languages.json   the list in Settings > Language: { "code", "name" } (the name in its own language)
|-- en.json          English: the source. Every key the page uses is here.
|-- es.json          one file per language, named by its code: es, fr, de, pt-BR, zh-CN...
`-- ...
```

Each file is a flat JSON object, key to text:

```json
{
  "detail.connect": "Conectar",
  "list.count": "{online} en línea · {playing} jugando",
  "hub.downloads.one": "{n} descarga",
  "hub.downloads.other": "{n} descargas"
}
```

## Add a language

1. Copy `launcher/locales/en.json` to `launcher/locales/<code>.json`. The code is the language's
   [BCP 47](https://www.w3.org/International/articles/language-tags/) tag: `it`, `pl`, `tr`, `ru`, `ja`,
   `zh-CN`, `pt-PT`... A region only when it matters (`pt-BR` and `pt-PT` differ; `es` covers every Spanish).
2. Translate the texts. Keys you leave out, or have not done yet, show in English: delete them rather than
   leave English copies, so the count of what is missing stays true.
3. Add a line to `languages.json`: `{ "code": "it", "name": "Italiano" }`, the name as its speakers write it.
4. Check it (below) and open a pull request. Nothing else: `cli/build.rs` puts every file in that folder
   into `vimp.exe`.

Windows' language picks the file by itself: `pt-PT` takes `pt-BR` while there is no `pt-PT.json`, `es-MX`
takes `es`.

## Rules for a text

- **Keep every `{placeholder}`** exactly as English has it: `{name}`, `{n}`, `{version}`... The launcher fills
  them in (a server's name, a number). Move them where your grammar wants them.
- **Keep the tags.** A few texts have `<b>...</b>` (bold) or `{b}...{/b}`: keep the same ones around the
  matching words.
- **Plurals.** A key that ends in `.one` / `.other` is counted: `.one` for 1, `.other` for the rest. A
  language with more forms adds them by [CLDR's names](https://www.unicode.org/cldr/charts/latest/supplemental/language_plural_rules.html)
  (`.few`, `.many`, `.two`, `.zero`): Polish has `.one`, `.few`, `.many`, `.other`. A `.one` may leave out
  `{n}` ("un servidor").
- **Do not translate** names and things typed or seen elsewhere: VI:MP, larp, VIctory, Darner, ViceHook,
  GTA VI, file and folder names (`config.ini`, `bin\larp.exe`, `server.cfg`), convars (`sv_hostname`,
  `vimp_range`), keys (`F2`, `CTRL K`).
- **Short.** Buttons and tabs have room for about as much as English; German and French run longer, so
  prefer the shorter word on a button. Hints under a setting can be as long as they need.
- **Tone.** Plain and direct, "you" (the informal one where a language has two: `tú`, `du`, `você`),
  as English does.

## Check it

```sh
node tools/i18n-check.mjs
```

It says what is wrong (a key English does not have, a lost `{placeholder}`, an empty text) and how much of
each language is done. `cargo test -p vimp locales` checks the same files, and the release build runs it.

To see it: open `launcher/index.html` through any local web server (it fills itself with sample data) and
add `?lang=<code>`:

```sh
python -m http.server 8000      # in the repository's root
# then http://localhost:8000/launcher/index.html?lang=es   (and ?lang=es&setup for the first-run setup)
```

Or build `vimp.exe` and pick the language in Settings.

## For developers

The page never writes a text inline: `t('key')` returns it (and `t('key', { name })` fills placeholders),
`th()` the same with the values HTML-escaped, `tn('key', n)` picks the plural form, and `index.html`
marks its own texts with `data-i18n`, `data-i18n-title` and `data-i18n-placeholder`. A new text goes into
`en.json` first, under a key that says where it shows (`host.port.hint`, `su.q3`). When an English text
changes its meaning, give it a new key, so the old translations drop out (and show English) instead of
saying the old thing.

What is not translated yet: the messages that `vimp.exe` itself sends (the notices at the bottom left, the
quick setup's checks, errors), the `vimp` command line, the in-game interface (F2 menu, chat, notices) and
vimp.app.
