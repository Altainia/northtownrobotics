import { readFileSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve, relative, join } from 'node:path';
import assert from 'node:assert/strict';

// Every button is built through ui::add_button (src/widgets/button.hpp) and
// every button rule lives in _buttons.scss. Five parts keep it so:
//   1. no C++ string literal outside button.cpp names a kind or family class,
//      as a class list, in a format string or in markup's class attribute;
//   2. no WPushButton is constructed outside button.cpp and icons.hpp, and no
//      widget is given the button tag outside button.cpp;
//   3. no stylesheet but _buttons.scss has a selector naming one;
//   4. no stylesheet but _buttons.scss paints a button through its hook class
//      (the layout or test class a call site adds) or the button element:
//      color, fill, border, padding, font or text-decoration. Layout and size
//      stay with the hook; a pseudo-element of a hook may draw in currentColor.
//   5. a family control (chip, menu item, tab, tile, toggle, option, add link,
//      text or icon button, either button of a joined pair) is given no class
//      of its own at all.
const here = dirname(fileURLToPath(import.meta.url));
const root = resolve(here, '../..');
const srcDir = resolve(root, 'src');
const scssDir = resolve(root, 'resources/scss');

const KIND = /^(button|button-primary|button-secondary|button-destructive|button-small)$/;
// Whole tokens only: `board-filter-chip` is a layout class, not `filter-chip`.
// `is-current` and `is-selected` are state classes used outside the families.
const FAMILY = /^(button-pair|filter-chip|menu-item|add-link-button|option-button|tile-button|tab-button(-[\w-]*)?|toggle-button(-[\w-]*)?|text-button(-[\w-]*)?|icon-button(-[\w-]*)?)$/;
const ICON_FAMILY = /^icon-button(-[\w-]*)?$/;

// The one file that writes every class name, and the one that may also write
// icon-button* (it builds the icon buttons).
const BUTTON_CPP = 'src/widgets/button.cpp';
const ICONS_HPP = 'src/widgets/icons.hpp';
const MAY_CONSTRUCT = new Set([BUTTON_CPP, ICONS_HPP]);

// A literal that is exactly "button" but not a class string: the value
// argument of setAttributeValue("type" | "role", ...). Matched against the
// code just before the literal itself, so a class "button" elsewhere on the
// same line is still caught.
const NOT_A_CLASS_BEFORE = /setAttributeValue\(\s*"(type|role)"\s*,\s*$/;
// The button tag on a container (ui::add_container_button): button.cpp only.
const BUTTON_TAG_BEFORE = /setHtmlTagName\(\s*$/;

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
      literals.push({ value: text.slice(open + 1, close < 0 ? n : close), line, at: i });
      for (; i < stop; i++) {
        if (text[i] === '\n') { line++; code += '\n'; }
      }
    } else if (c === '"' || c === "'") {
      let value = '';
      const startLine = line;
      const at = i;
      code += c;
      i++;
      while (i < n && text[i] !== c && text[i] !== '\n') {
        if (text[i] === '\\') { value += text[i + 1] ?? ''; i += 2; continue; }
        value += text[i++];
      }
      if (text[i] === c) { code += c; i++; }
      if (c === '"') literals.push({ value, line: startLine, at });
    } else {
      if (c === '\n') line++;
      code += c;
      i++;
    }
  }
  return { code, literals };
}

// The class names a literal may carry. A class list is lower-case words and
// hyphens, once any std::format placeholder ("button {}") is set aside; a
// sentence ("Press the button again to...") has a capital or punctuation
// somewhere, so a literal with any other kind of token is prose. Markup in a
// literal (`<button class="button ...">`) carries its classes in its class
// attributes, which are read whatever surrounds them.
const PLACEHOLDER = /\{[^{}]*\}/g;
const CLASS_ATTR = /\bclass\s*=\s*(["'])(.*?)\1/g;
function classTokens(value) {
  const split = (v) => v.replace(PLACEHOLDER, ' ').split(/[\s"'<>=;]+/).filter(Boolean);
  const out = [];
  const whole = split(value);
  if (whole.every((t) => /^[a-z][a-z0-9_-]*$/.test(t))) out.push(...whole);
  for (const m of value.matchAll(CLASS_ATTR)) out.push(...split(m[2]));
  return out;
}

function walk(dir, ext, out = []) {
  for (const e of readdirSync(dir, { withFileTypes: true })) {
    const p = join(dir, e.name);
    if (e.isDirectory()) walk(p, ext, out);
    else if (ext.some((x) => e.name.endsWith(x))) out.push(p);
  }
  return out;
}

// Part 4's hook classes, collected from C++. A static approximation: a
// widget is a button when a variable is assigned from one of the builders
// (or passed to a style_as_* / mute_icon_button call), and its hooks are the
// class literals added to that same variable within HOOK_WINDOW lines either
// side (by add/setStyleClass, or by setAttributeValue("class", ...)), plus any
// added by a call chained onto the builder itself. A variable name reused for a
// non-button that close is counted too, which only makes the gate stricter.
//
// A file's own wrapper around a family builder (image_picker's add_tab, which
// returns what add_family_button made) counts as a family builder in that
// file. A wrapper declared in a header and called from another file is not
// followed: give it no class there either.
const BUILDERS = 'add_button|make_button|add_family_button|add_menu_item|add_icon_button|add_icon_link|add_container_button';
const ASSIGNED = new RegExp(`\\b(\\w+)\\s*=\\s*(?:ui::)?(${BUILDERS})\\s*\\(`, 'g');
const STYLED = /\b(?:ui::)?(style_as_button|style_as_family|style_as_filter_chip|mute_icon_button)\s*\(\s*(?:&\s*)?(\w+)(?:\.get\(\))?/g;
const PAIRED = /\b(?:const\s+)?auto\s*(?:const\s*)?&?\s*\[\s*(\w+)\s*,\s*(\w+)\s*\]\s*=\s*(?:ui::)?add_button_pair\s*\(/g;
const CHAINED = new RegExp(`(${BUILDERS})\\s*\\([^;]*?\\)\\s*->\\s*(?:add|set)StyleClass\\(\\s*"([^"]*)"`, 'g');

// Part 5: a family control (a filter chip, menu item, tab, tile, toggle,
// option, add link, text button or icon button) carries no class of its own.
// Its family class says what it looks like; a test finds it by id, by role and
// name, or by its container, and a layout rule by its id or its container. A
// plain-kind button (add_button, make_button, style_as_button) and an icon
// link may still carry a hook class.
const FAMILY_BUILDER = /^(add_family_button|add_menu_item|add_icon_button|add_container_button|style_as_family|style_as_filter_chip|mute_icon_button)$/;
const HOOK_WINDOW = 12;
const hooks = new Map(); // class -> first place it was seen
const failures = [];
const KIND_OR_FAMILY = (t) => KIND.test(t) || FAMILY.test(t) || /^is-/.test(t) || t === 'script-needed';

function addHooks(value, where, family = false) {
  for (const t of value.split(/\s+/).filter(Boolean)) {
    if (KIND_OR_FAMILY(t) || !/^[a-z][a-z0-9_-]*$/.test(t)) continue;
    if (!hooks.has(t)) hooks.set(t, where);
    if (family) failures.push(`${where} class "${t}" on a family control; select it by id, role or container instead`);
  }
}

// A function or lambda header: the name a body that follows belongs to. Not a
// call, an assignment or a control statement.
const HEADER = /^\s*(?:[\w:<>,]+[\s*&]+)+?(\w+)\s*\([^;=]*$|^\s*(?:const\s+)?auto(?:\s+const)?\s+(\w+)\s*=\s*\[/;
const NOT_A_NAME = /^(if|for|while|switch|return|catch|sizeof)$/;

// This file's wrappers around a family builder: a function whose body returns
// a family builder's result directly, or a variable assigned from one.
function familyWrappers(lines) {
  const wrappers = new Set();
  let current = null;
  const familyVars = new Set();
  for (const line of lines) {
    const h = line.match(HEADER);
    const name = h && (h[1] ?? h[2]);
    if (name && !NOT_A_NAME.test(name)) {
      current = name;
      familyVars.clear();
    }
    if (!current) continue;
    for (const m of line.matchAll(ASSIGNED)) if (FAMILY_BUILDER.test(m[2])) familyVars.add(m[1]);
    const r = line.match(/\breturn\s+(?:ui::)?(\w+)\s*(\(|;)/);
    if (r && ((r[2] === '(' && FAMILY_BUILDER.test(r[1])) || (r[2] === ';' && familyVars.has(r[1])))) wrappers.add(current);
  }
  return wrappers;
}

function collectHooks(rel, text) {
  const lines = text.split('\n');
  const lineAt = (idx) => text.slice(0, idx).split('\n').length;
  const vars = [];
  for (const m of text.matchAll(ASSIGNED)) vars.push({ name: m[1], line: lineAt(m.index), family: FAMILY_BUILDER.test(m[2]) });
  const wrappers = [...familyWrappers(lines)];
  if (wrappers.length > 0) {
    const via = new RegExp(`\\b(\\w+)\\s*=\\s*(${wrappers.join('|')})\\s*\\(`, 'g');
    for (const m of text.matchAll(via)) vars.push({ name: m[1], line: lineAt(m.index), family: true });
    const chained = new RegExp(`\\b(?:${wrappers.join('|')})\\s*\\([^;]*?\\)\\s*->\\s*(?:add|set)StyleClass\\(\\s*"([^"]*)"`, 'g');
    for (const m of text.matchAll(chained)) addHooks(m[1], `${rel}:${lineAt(m.index)}`, true);
  }
  // A joined pair's two buttons (`auto [all, none] = ui::add_button_pair(...)`).
  for (const m of text.matchAll(PAIRED)) {
    for (const name of [m[1], m[2]]) vars.push({ name, line: lineAt(m.index), family: true });
  }
  for (const m of text.matchAll(STYLED)) vars.push({ name: m[2], line: lineAt(m.index), family: FAMILY_BUILDER.test(m[1]) });
  for (const { name, line, family } of vars) {
    const from = Math.max(0, line - 1 - HOOK_WINDOW);
    const to = Math.min(lines.length, line + HOOK_WINDOW);
    const near = lines.slice(from, to).join('\n');
    const re = new RegExp(`\\b${name}\\s*(?:->|\\.)\\s*(?:(?:add|set)StyleClass\\(|setAttributeValue\\(\\s*"class"\\s*,)\\s*"([^"]*)"`, 'g');
    for (const m of near.matchAll(re)) addHooks(m[1], `${rel}:${line}`, family);
    // A hook handed in by the caller (members_section's add_card_save): the
    // literal each call in this file passes in that parameter's place.
    const viaParam = new RegExp(`\\b${name}\\s*(?:->|\\.)\\s*(?:add|set)StyleClass\\(\\s*([a-z_]\\w*)\\s*\\)`, 'g');
    for (const m of near.matchAll(viaParam)) {
      const traced = paramLiterals(text, m[1], from > 0 ? lines.slice(0, from).join('\n').length + 1 + m.index : m.index);
      if (traced.length === 0) {
        failures.push(`${rel}:${line} a hook class passed in as "${m[1]}" that no call in this file gives as a literal`);
      }
      for (const value of traced) addHooks(value, `${rel}:${line} via ${m[1]}`, family);
    }
  }
  for (const m of text.matchAll(CHAINED)) addHooks(m[2], `${rel}:${lineAt(m.index)}`, FAMILY_BUILDER.test(m[1]));
}

function splitArgs(inner) {
  const out = [];
  let depth = 0;
  let cur = '';
  let quoted = false;
  for (let i = 0; i < inner.length; i++) {
    const ch = inner[i];
    if (ch === '"' && inner[i - 1] !== '\\') quoted = !quoted;
    if (!quoted) {
      if ('([{'.includes(ch)) depth++;
      else if (')]}'.includes(ch)) depth--;
      else if (ch === ',' && depth === 0) { out.push(cur.trim()); cur = ''; continue; }
    }
    cur += ch;
  }
  out.push(cur.trim());
  return out;
}

// The string literals passed for parameter `param` of the function whose
// definition encloses offset `at`: the nearest definition before it whose
// parameter list names `param`, then every other call of that name in the
// file. A lambda's own parameter list does not name it, so a capture is
// traced to the function the lambda sits in.
function paramLiterals(text, param, at) {
  const before = text.slice(0, at);
  const def = new RegExp(`\\b(\\w+)\\s*\\(((?:[^()]|\\([^()]*\\))*\\b${param}\\b(?:[^()]|\\([^()]*\\))*)\\)\\s*(?:const\\s*)?\\{`, 'g');
  let found = null;
  for (const m of before.matchAll(def)) if (!/^(if|while|for|switch|catch)$/.test(m[1])) found = m;
  if (!found) return [];
  const [, fn, params] = found;
  const index = splitArgs(params).findIndex((p) => new RegExp(`\\b${param}$`).test(p));
  if (index < 0) return [];
  const out = [];
  for (const call of text.matchAll(new RegExp(`\\b${fn}\\s*\\(((?:[^()]|\\([^()]*\\))*)\\)(?!\\s*(?:const\\s*)?\\{)`, 'g'))) {
    const arg = splitArgs(call[1])[index] ?? '';
    const lit = /^"([^"]*)"$/.exec(arg);
    if (lit) out.push(lit[1]);
  }
  return out;
}

const sources = walk(srcDir, ['.cpp', '.hpp']);
assert.ok(sources.length >= 100, `expected the sources, found ${sources.length}`);
const CONSTRUCT = [/WPushButton\s*>\s*\(/, /new\s+(Wt::)?WPushButton\b/];

for (const file of sources) {
  const rel = relative(root, file);
  const text = readFileSync(file, 'utf8');
  const lines = text.split('\n');
  const { code, literals } = scanCpp(text);
  collectHooks(rel, text);

  // Part 1: classes in C++.
  if (rel !== BUTTON_CPP) {
    for (const { value, line, at } of literals) {
      const before = text.slice(Math.max(0, at - 120), at);
      if (value === 'button' && BUTTON_TAG_BEFORE.test(before)) {
        failures.push(`${rel}:${line} the button tag outside button.cpp (use ui::add_container_button): ${(lines[line - 1] ?? '').trim()}`);
        continue;
      }
      for (const token of classTokens(value)) {
        const isKind = KIND.test(token);
        const isFamily = FAMILY.test(token);
        if (!isKind && !isFamily) continue;
        if (rel === ICONS_HPP && ICON_FAMILY.test(token)) continue;
        const src = lines[line - 1] ?? '';
        if (value === 'button' && NOT_A_CLASS_BEFORE.test(before)) continue;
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
  '(?<![\\w-])\\.(button(-[\\w-]*)?|filter-chip|menu-item|add-link-button|option-button|tile-button|' +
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

// Part 4: a hook class painted outside _buttons.scss. Rules are read with
// their nesting resolved (& joined to its parent, any other nested selector a
// descendant); a rule counts when a hook class is in its subject, the last
// compound of a selector, outside :has() and :not(); a pseudo-element of one is
// held to pseudoPaints. A rule whose subject is the `button` element is a
// button rule too. Only the rule's own declarations are read, not its nested
// blocks'.
const PAINT = /^(color|background(-[\w-]+)?|border(-[\w-]+)?|padding(-[\w-]+)?|font(-[\w-]+)?|text-decoration(-[\w-]+)?)$/;
assert.ok(hooks.size >= 20, `expected the hook classes, found ${hooks.size}`);

function splitTop(sel, sep) {
  const out = [];
  let depth = 0;
  let cur = '';
  for (const ch of sel) {
    if (ch === '(' || ch === '[') depth++;
    else if (ch === ')' || ch === ']') depth--;
    if (depth === 0 && sep.test(ch)) { out.push(cur); cur = ''; continue; }
    cur += ch;
  }
  out.push(cur);
  return out.map((x) => x.trim()).filter(Boolean);
}

function resolveSelectors(parents, own) {
  const mine = splitTop(own, /,/);
  if (parents.length === 0) return mine;
  const out = [];
  for (const p of parents) {
    for (const m of mine) out.push(m.includes('&') ? m.replaceAll('&', p) : `${p} ${m}`);
  }
  return out;
}

// What a selector's subject is: the hook classes in it, whether it is a
// pseudo-element of one, and whether it is the `button` element itself.
function subjectOf(selector) {
  const compounds = splitTop(selector.replace(/\s*([>+~])\s*/g, ' '), /\s/);
  const subject = (compounds.at(-1) ?? '').replace(/:(has|not)\([^)]*\)/g, '');
  return {
    named: [...subject.replace(/::.*$/, '').matchAll(/\.([\w-]+)/g)].map((m) => m[1]).filter((c) => hooks.has(c)),
    pseudo: subject.includes('::') || /:(before|after)\b/.test(subject),
    element: /^button(?![\w-])/.test(subject),
  };
}

// A pseudo-element on a button is a drawing (a chevron, a badge), not the
// button's own look, and may draw a border in the button's own text colour.
// It may not lay a fill or a colour of its own over the button, and a border
// in any other colour is a repaint.
function pseudoPaints(prop, value) {
  if (/^(color|background(-[\w-]+)?)$/.test(prop)) return true;
  if (!/^border(-[\w-]+)?$/.test(prop) || /-(width|style|radius)$/.test(prop)) return false;
  return !/currentColor/i.test(value) && !/^(none|0)$/.test(value);
}

function* rules(text) {
  // Yields { selectors, decls: [{ prop, line }] } per block, nesting resolved.
  const stack = [{ selectors: [], decls: [], isRule: false }];
  let buf = '';
  let line = 1;
  let bufLine = 1;
  for (let i = 0; i < text.length; i++) {
    const ch = text[i];
    if (ch === '#' && text[i + 1] === '{') {
      const end = text.indexOf('}', i);
      buf += text.slice(i, end + 1);
      i = end;
      continue;
    }
    if (ch === '\n') line++;
    if (ch === '{') {
      const head = buf.trim();
      const top = stack.at(-1);
      if (head.startsWith('@')) {
        stack.push({ selectors: top.selectors, decls: [], isRule: false });
      } else {
        stack.push({ selectors: resolveSelectors(top.selectors, head), decls: [], isRule: true });
      }
      buf = '';
      bufLine = line;
    } else if (ch === ';' || ch === '}') {
      const stmt = buf.trim();
      const m = /^([a-z-]+)\s*:([\s\S]*)$/.exec(stmt);
      if (m) stack.at(-1).decls.push({ prop: m[1], value: m[2].trim(), line: bufLine + (buf.match(/^\s*/)[0].split('\n').length - 1) });
      buf = '';
      bufLine = line;
      if (ch === '}') {
        const done = stack.pop();
        if (done.isRule) yield done;
      }
    } else {
      if (buf.trim() === '') bufLine = line;
      buf += ch;
    }
  }
}

for (const file of scssFiles) {
  for (const { selectors, decls } of rules(strip(readFileSync(resolve(scssDir, file), 'utf8')))) {
    for (const selector of selectors) {
      const { named, pseudo, element } = subjectOf(selector);
      for (const { prop, value, line } of decls) {
        if (element && PAINT.test(prop)) {
          failures.push(`resources/scss/${file}:${line} ${prop} on the button element (${selector}) outside _buttons.scss`);
        }
        if (named.length === 0) continue;
        if (pseudo ? pseudoPaints(prop, value) : PAINT.test(prop)) {
          failures.push(
            `resources/scss/${file}:${line} ${prop} on button hook .${named[0]} (from ${hooks.get(named[0])}) outside _buttons.scss`,
          );
        }
      }
    }
  }
}

// SHOW_HOOKS=1 prints the hook classes collected, to check the approximation.
if (process.env.SHOW_HOOKS) console.log([...hooks.keys()].sort().join(" "));
assert.deepEqual(failures, [], `the button system has leaked:\n${failures.join('\n')}`);
console.log(`button_system: ${sources.length} sources, ${hooks.size} hook classes and ${scssFiles.length} partials clean`);
