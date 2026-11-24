import { readFileSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import assert from 'node:assert/strict';

// Colours live in _variables.scss (the palette and the roles) and
// _contrast.scss (its arithmetic). Every other partial asks for a role with
// v.role(...), so a second palette can swap them. A raw colour, or a raw
// palette variable, in a component is a colour the dark theme cannot reach.
const here = dirname(fileURLToPath(import.meta.url));
const dir = resolve(here, '../../resources/scss');
const EXEMPT = new Set(['_variables.scss', '_contrast.scss']);

const NAMED = [
  'white', 'black', 'red', 'green', 'blue', 'yellow', 'orange', 'purple', 'pink',
  'gray', 'grey', 'brown', 'cyan', 'magenta', 'silver', 'gold', 'navy', 'teal',
  'lime', 'maroon', 'olive', 'aqua', 'fuchsia', 'violet', 'indigo', 'crimson',
  'coral', 'salmon', 'tan', 'beige', 'ivory', 'khaki', 'lavender', 'plum',
  'orchid', 'turquoise', 'tomato', 'whitesmoke', 'lightgray', 'lightgrey',
  'darkgray', 'darkgrey', 'dimgray', 'dimgrey', 'rebeccapurple',
];
// A named colour is a value, not part of a longer word or a property name:
// not preceded by a letter, digit, hyphen, `$`, `.`, `#`, `@`, `(`-less word
// character, and not followed by a hyphen (white-space) or word character.
const named = new RegExp(`(?<![\\w$.#@-])(${NAMED.join('|')})(?![\\w-])`, 'i');
const hex = /#[0-9a-f]{3,8}\b/i;
const fn = /\b(rgba?|hsla?)\(/i;
const palette = /\bv\.\$(?!space-|font-|size-|bp-)[\w-]+/;

function strip(text) {
  // Blank out comments but keep newlines so reported line numbers stay true.
  return text
    .replace(/\/\*[\s\S]*?\*\//g, (m) => m.replace(/[^\n]/g, ' '))
    .replace(/\/\/[^\n]*/g, '');
}

const failures = [];
// northtown.scss is scanned too: it is the one place the role maps are emitted,
// so it alone may name `v.$roles-light` / `v.$roles-dark` (the maps, never a
// colour). Anything else in it, a raw colour included, is still a failure.
const files = readdirSync(dir).filter(
  (f) => f.endsWith('.scss') && (f.startsWith('_') || f === 'northtown.scss') && !EXEMPT.has(f),
);
const ROLE_MAPS = /\bv\.\$roles-(light|dark)\b/g;
assert.ok(files.length >= 8, `expected the component partials, found ${files.length}`);

for (const file of files) {
  const lines = strip(readFileSync(resolve(dir, file), 'utf8')).split('\n');
  lines.forEach((line, i) => {
    // The QR code is literal black on white so it scans; nothing else is.
    const where = `${file}:${i + 1}`;
    if (hex.test(line)) failures.push(`${where} hex colour: ${line.trim()}`);
    if (fn.test(line)) failures.push(`${where} colour function: ${line.trim()}`);
    const unmapped = file === 'northtown.scss' ? line.replace(ROLE_MAPS, '') : line;
    if (palette.test(unmapped)) failures.push(`${where} raw palette variable: ${line.trim()}`);
    if (named.test(line)) failures.push(`${where} named colour: ${line.trim()}`);
  });
}

assert.deepEqual(failures, [], `raw colours outside _variables.scss:\n${failures.join('\n')}`);
console.log(`scss_no_raw_colour: ${files.length} partials clean`);
