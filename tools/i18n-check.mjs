// Checks the launcher's translations (launcher/locales/*.json) against English (en.json), the source:
//   - every key the page asks for (t('...'), th, tn, data-i18n*) is in en.json
//   - a translation has no key en.json does not have, keeps every {placeholder} and <tag>, and is not empty
//   - how much of each language is translated (what is missing shows in English)
// Run: node tools/i18n-check.mjs        (exits 1 when something is wrong; missing texts alone are fine)
// More in docs/TRANSLATING.md. cargo test checks the same files (cli/src/locales.rs).
import { readFileSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');
const dir = join(root, 'launcher', 'locales');
const read = (f) => JSON.parse(readFileSync(join(dir, f), 'utf8'));
const en = read('en.json');
const languages = read('languages.json');
let bad = 0;
const fail = (m) => { bad += 1; console.log(`  ✕ ${m}`); };

// Keys the page uses by name. Keys built at run time (`mode.${k}`...) are covered by their prefix.
const page = readFileSync(join(root, 'launcher', 'app.js'), 'utf8') + readFileSync(join(root, 'launcher', 'index.html'), 'utf8');
const used = new Set();
for (const m of page.matchAll(/\b(?:t|th|tn)\(\s*'([a-z0-9_.-]+)'/g)) used.add(m[1]);
for (const m of page.matchAll(/data-i18n(?:-title|-placeholder)?="([a-z0-9_.-]+)"/g)) used.add(m[1]);
console.log('en.json');
for (const k of used) if (!(k in en) && !(`${k}.other` in en)) fail(`the page asks for "${k}", which en.json does not have`);

const marks = (s) => [...String(s).matchAll(/\{\w+\}|<\/?\w+>/g)].map((m) => m[0]).sort().join(' ');
const files = readdirSync(dir).filter((f) => f.endsWith('.json') && f !== 'languages.json' && f !== 'en.json');
for (const l of languages) if (l.code !== 'en' && !files.includes(`${l.code}.json`)) { console.log('languages.json'); fail(`${l.code} is listed but there is no ${l.code}.json`); }
const plural = (k) => k.replace(/\.(zero|one|two|few|many|other)$/, '');
for (const f of files) {
  const code = f.slice(0, -5);
  console.log(f);
  if (!languages.some((l) => l.code === code)) fail(`not in languages.json: add { "code": "${code}", "name": "<its own name>" }`);
  let tr;
  try { tr = read(f); } catch (e) { fail(`not valid JSON: ${e.message}`); continue; }
  for (const [k, v] of Object.entries(tr)) {
    if (k.startsWith('_')) continue;
    // A plural form English does not have (few, many...) is fine when English has the word.
    const base = plural(k);
    if (!(k in en) && !(base !== k && `${base}.other` in en)) { fail(`"${k}" is not in en.json (renamed or removed?)`); continue; }
    if (typeof v !== 'string' || !v.trim()) { fail(`"${k}" is empty`); continue; }
    // A singular may leave out {n} ("one server" rather than "1 server").
    const drop = (m) => (/\.(zero|one|two)$/.test(k) ? m.split(' ').filter((x) => x !== '{n}').join(' ') : m);
    const want = drop(marks(en[k] ?? en[`${base}.other`]));
    if (drop(marks(v)) !== want) fail(`"${k}" must keep ${want || 'no {placeholders} or <tags>'}; it has ${marks(v) || 'none'}`);
  }
  const done = Object.keys(en).filter((k) => {
    const b = plural(k);
    return k in tr || (b !== k && Object.keys(tr).some((x) => plural(x) === b));
  }).length;
  console.log(`  ${Math.round((100 * done) / Object.keys(en).length)}% translated (${done} of ${Object.keys(en).length}); the rest shows in English`);
}
if (bad) { console.log(`\n${bad} problem${bad === 1 ? '' : 's'}`); process.exit(1); }
console.log('\nOK');
