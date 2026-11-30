import { readFileSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve, relative, join } from 'node:path';
import assert from 'node:assert/strict';

// Every button is built through ui::add_button (src/widgets/button.hpp) and
// every button rule lives in _buttons.scss. Three parts keep it so:
//   1. no C++ string literal outside button.cpp names a kind or family class;
//   2. no WPushButton is constructed outside button.cpp and icons.hpp;
//   3. no stylesheet but _buttons.scss has a selector naming one.
const here = dirname(fileURLToPath(import.meta.url));
const root = resolve(here, '../..');
const srcDir = resolve(root, 'src');
const scssDir = resolve(root, 'resources/scss');

const KIND = /^(button|button-primary|button-secondary|button-destructive|button-small)$/;
// Whole tokens only: `board-filter-chip` is a layout class, not `filter-chip`.
// `is-current` and `is-selected` are state classes used outside the families.
const FAMILY = /^(filter-chip|menu-item|add-link-button|option-button|tab-button(-[\w-]*)?|toggle-button(-[\w-]*)?|text-button(-[\w-]*)?|icon-button(-[\w-]*)?)$/;
const ICON_FAMILY = /^icon-button(-[\w-]*)?$/;

// The one file that writes every class name, and the one that may also write
// icon-button* (it builds the icon buttons).
const BUTTON_CPP = 'src/widgets/button.cpp';
const ICONS_HPP = 'src/widgets/icons.hpp';
const MAY_CONSTRUCT = new Set([BUTTON_CPP, ICONS_HPP]);

// A literal that is exactly "button" but not a class string, matched on the
// same line as the call that makes it so.
const NOT_A_CLASS = [
  // <button type="button"> / role="button"
  /setAttributeValue\(\s*"(type|role)"\s*,\s*"button"/,
  // the tag itself: setHtmlTagName("button")
  /setHtmlTagName\(/,
];

function strip(text) {
  // Blank out comments but keep newlines so reported line numbers stay true.
  return text
    .replace(/\/\*[\s\S]*?\*\//g, (m) => m.replace(/[^\n]/g, ' '))
    .replace(/\/\/[^\n]*/g, '');
}

// Reads C++ source into code (comments blanked) and its string literals, each
// with its line, so a `//` inside "https://..." is not mistaken for a comment.
function scanCpp(text) {
  let code = '';
  const literals = [];
  let line = 1;
  let i = 0;
  const n = text.length;
  while (i < n) {
    const c = text[i];
    const next = text[i + 1];
    if (c === '/' && next === '/') {
      while (i < n && text[i] !== '\n') i++;
    } else if (c === '/' && next === '*') {
      const end = text.indexOf('*/', i + 2);
      const stop = end < 0 ? n : end + 2;
      for (; i < stop; i++) {
        if (text[i] === '\n') { line++; code += '\n'; }
      }
    } else if (c === 'R' && next === '"' && /[(\w]/.test(text[i + 2] ?? '') && /[^\w]/.test(text[i - 1] ?? ' ')) {
      // Raw string literal R"delim( ... )delim"
      const open = text.indexOf('(', i + 2);
      const delim = text.slice(i + 2, open);
      const close = text.indexOf(`)${delim}"`, open);
      const stop = close < 0 ? n : close + delim.length + 2;
      literals.push({ value: text.slice(open + 1, close < 0 ? n : close), line });
      for (; i < stop; i++) {
        if (text[i] === '\n') { line++; code += '\n'; }
      }
    } else if (c === '"' || c === "'") {
      let value = '';
      const startLine = line;
      code += c;
      i++;
      while (i < n && text[i] !== c && text[i] !== '\n') {
        if (text[i] === '\\') { value += text[i + 1] ?? ''; i += 2; continue; }
        value += text[i++];
      }
      if (text[i] === c) { code += c; i++; }
      if (c === '"') literals.push({ value, line: startLine });
    } else {
      if (c === '\n') line++;
      code += c;
      i++;
    }
  }
  return { code, literals };
}

function walk(dir, ext, out = []) {
  for (const e of readdirSync(dir, { withFileTypes: true })) {
    const p = join(dir, e.name);
    if (e.isDirectory()) walk(p, ext, out);
    else if (ext.some((x) => e.name.endsWith(x))) out.push(p);
  }
  return out;
}

const failures = [];
const sources = walk(srcDir, ['.cpp', '.hpp']);
assert.ok(sources.length >= 100, `expected the sources, found ${sources.length}`);
const CONSTRUCT = [/WPushButton\s*>\s*\(/, /new\s+Wt::WPushButton\b/];

for (const file of sources) {
  const rel = relative(root, file);
  const text = readFileSync(file, 'utf8');
  const lines = text.split('\n');
  const { code, literals } = scanCpp(text);

  // Part 1: classes in C++.
  if (rel !== BUTTON_CPP) {
    for (const { value, line } of literals) {
      const tokens = value.split(/[\s"'<>=;]+/).filter(Boolean);
      // A class list is lower-case words and hyphens. A sentence ("Press the
      // button again to...") has a capital or punctuation somewhere, so a
      // literal with any other kind of token is prose, not a class string.
      if (!tokens.every((t) => /^[a-z][a-z0-9_-]*$/.test(t))) continue;
      for (const token of tokens) {
        const isKind = KIND.test(token);
        const isFamily = FAMILY.test(token);
        if (!isKind && !isFamily) continue;
        if (rel === ICONS_HPP && ICON_FAMILY.test(token)) continue;
        const src = lines[line - 1] ?? '';
        if (token === 'button' && NOT_A_CLASS.some((re) => re.test(src))) continue;
        failures.push(`${rel}:${line} class "${token}" outside button.cpp: ${src.trim()}`);
      }
    }
  }

  // Part 2: construction.
  if (!MAY_CONSTRUCT.has(rel)) {
    code.split('\n').forEach((src, i) => {
      if (CONSTRUCT.some((re) => re.test(src))) {
        failures.push(`${rel}:${i + 1} WPushButton built outside button.cpp and icons.hpp: ${src.trim()}`);
      }
    });
  }
}

// Part 3: stylesheet.
const SELECTOR = new RegExp(
  '(?<![\\w-])\\.(button(-[\\w-]*)?|filter-chip|menu-item|add-link-button|option-button|' +
    '(tab|toggle|text|icon)-button(-[\\w-]*)?)(?![\\w-])',
);
const scssFiles = readdirSync(scssDir).filter((f) => f.endsWith('.scss') && f !== '_buttons.scss');
assert.ok(scssFiles.length >= 8, `expected the partials, found ${scssFiles.length}`);
for (const file of scssFiles) {
  strip(readFileSync(resolve(scssDir, file), 'utf8'))
    .split('\n')
    .forEach((line, i) => {
      if (SELECTOR.test(line)) failures.push(`resources/scss/${file}:${i + 1} button selector outside _buttons.scss: ${line.trim()}`);
    });
}

assert.deepEqual(failures, [], `the button system has leaked:\n${failures.join('\n')}`);
console.log(`button_system: ${sources.length} sources and ${scssFiles.length} partials clean`);
