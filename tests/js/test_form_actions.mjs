import { readFileSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve, relative, join } from 'node:path';
import assert from 'node:assert/strict';

// The act is last (spec 2026-12-17-forms-polish-design.md, §1): in a
// ui::add_form_actions row, no primary button is added before a secondary one
// (Cancel or Back first, the act last). A row is the variable a call to
// add_form_actions is assigned to; its buttons are the add_button calls made
// on that variable, and the links added to it with addNew<WAnchor> that are
// then drawn as a button through style_as_button, in source order, until the
// block the row was made in closes. A static approximation: a button added to
// the row any other way (make_button and addWidget, insertWidget, a helper in
// another function) is not followed, so add a row's buttons directly. The far-
// left slot (form_actions_start) is a row of its own and is not read.
const here = dirname(fileURLToPath(import.meta.url));
const root = resolve(here, '../..');
const srcDir = resolve(root, 'src');

// Comments blanked and string literals emptied, newlines kept, so a "//" or a
// brace inside a literal changes nothing.
export function code(text) {
  let out = '';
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
      for (; i < stop; i++) if (text[i] === '\n') out += '\n';
    } else if (c === 'R' && next === '"' && /[^\w]/.test(text[i - 1] ?? ' ')) {
      const open = text.indexOf('(', i + 2);
      const delim = text.slice(i + 2, open);
      const close = text.indexOf(`)${delim}"`, open);
      const stop = close < 0 ? n : close + delim.length + 2;
      out += '""';
      for (; i < stop; i++) if (text[i] === '\n') out += '\n';
    } else if (c === '"' || c === "'") {
      out += c;
      i++;
      while (i < n && text[i] !== c && text[i] !== '\n') i += text[i] === '\\' ? 2 : 1;
      if (text[i] === c) { out += c; i++; }
    } else {
      out += c;
      i++;
    }
  }
  return out;
}

// The text of a call whose opening parenthesis is at `open`.
function callText(src, open) {
  let depth = 0;
  for (let i = open; i < src.length; i++) {
    if (src[i] === '(') depth++;
    else if (src[i] === ')' && --depth === 0) return src.slice(open, i + 1);
  }
  return src.slice(open);
}

// Where the block that holds `at` closes.
function blockEnd(src, at) {
  let depth = 0;
  for (let i = at; i < src.length; i++) {
    if (src[i] === '{') depth++;
    else if (src[i] === '}') {
      if (depth === 0) return i;
      depth--;
    }
  }
  return src.length;
}

const KIND = /button_kind::(primary|secondary|destructive)/;
const ROW = /\b(\w+)\s*=\s*(?:ui::)?add_form_actions\s*\(/g;

// What is wrong with one file (already through code()).
export function problems(rel, src) {
  const out = [];
  const lineAt = (idx) => src.slice(0, idx).split('\n').length;
  for (const m of src.matchAll(ROW)) {
    const row = m[1];
    const from = m.index + m[0].length;
    const to = blockEnd(src, from);
    const body = src.slice(from, to);
    const buttons = [];
    // add_button, and a file's own add_form_button wrapper (new_task_form,
    // correct_day), whose kind is an argument like add_button's.
    const added = new RegExp(`\\badd_(?:form_)?button\\s*\\(\\s*${row}\\s*,`, 'g');
    for (const b of body.matchAll(added)) {
      const open = body.indexOf('(', b.index);
      const k = callText(body, open).match(KIND);
      if (k) buttons.push({ at: b.index, kind: k[1] });
    }
    const anchor = new RegExp(`\\b(\\w+)\\s*=\\s*${row}\\s*->\\s*addNew\\s*<\\s*(?:Wt::)?WAnchor\\s*>`, 'g');
    for (const a of body.matchAll(anchor)) {
      const styled = new RegExp(`style_as_button\\s*\\(\\s*${a[1]}\\s*,[^;]*?${KIND.source}`);
      const s = body.slice(a.index).match(styled);
      if (s) buttons.push({ at: a.index, kind: s[1] });
    }
    buttons.sort((x, y) => x.at - y.at);
    const firstPrimary = buttons.findIndex((b) => b.kind === 'primary');
    if (firstPrimary < 0) continue;
    const late = buttons.slice(firstPrimary + 1).find((b) => b.kind === 'secondary');
    if (late) {
      out.push(`${rel}:${lineAt(from + late.at)}: a secondary button after the primary one in the row "${row}" ` +
        `made at line ${lineAt(m.index)}; the act is last`);
    }
  }
  return out;
}

// The rule itself, on small inputs.
const good = code(`
void f() {
  auto* const actions = ui::add_form_actions(form);
  ui::add_button(actions, "Cancel", ui::button_kind::secondary, "x-cancel");
  ui::add_button(actions, "Save", ui::button_kind::primary, "x-save");
}`);
assert.deepEqual(problems('a.cpp', good), [], 'Cancel then Save passes');
const bad = code(`
void f() {
  auto* const actions = ui::add_form_actions(form);
  ui::add_button(actions, "Save", ui::button_kind::primary, "x-save");
  ui::add_button(actions, "Cancel", ui::button_kind::secondary, "x-cancel");
}`);
assert.equal(problems('a.cpp', bad).length, 1, 'Save then Cancel fails');
const multiline = code(`
void f() {
  auto* row = add_form_actions(form, "hook");
  auto* save = ui::add_button(row, "Save",
                              ui::button_kind::primary);
  auto* back = row->addNew<Wt::WAnchor>(ui::page_link("/x"), "Back");
  ui::style_as_button(back, ui::button_kind::secondary);
}`);
assert.equal(problems('a.cpp', multiline).length, 1, 'a link drawn as a secondary button after Save fails');
const scoped = code(`
void f() {
  { auto* row = ui::add_form_actions(a); ui::add_button(row, "Save", ui::button_kind::primary); }
  ui::add_button(row, "Cancel", ui::button_kind::secondary);
}`);
assert.deepEqual(problems('a.cpp', scoped), [], 'a button after the row\'s block is another row\'s');
const destructive = code(`
void f() {
  auto* row = ui::add_form_actions(a);
  ui::add_button(ui::form_actions_start(row), "Delete", ui::button_kind::destructive);
  ui::add_button(row, "Cancel", ui::button_kind::secondary);
  ui::add_button(row, "Save", ui::button_kind::primary);
}`);
assert.deepEqual(problems('a.cpp', destructive), [], 'a destructive button in the start slot passes');
const wrapper = code(`
void f() {
  auto* const actions = ui::add_form_actions(this);
  add_form_button(actions, "x-create", "Create", ui::button_kind::primary);
  add_form_button(actions, "x-open", "Create and open", ui::button_kind::secondary);
}`);
assert.equal(problems('a.cpp', wrapper).length, 1, 'a file\'s add_form_button wrapper is read like add_button');
assert.deepEqual(problems('a.cpp', code('void f() { auto* row = ui::add_form_actions(a); // "Save" button_kind::primary\n}')), [],
  'a comment is not a button');

function* walk(dir) {
  for (const entry of readdirSync(dir, { withFileTypes: true })) {
    const full = join(dir, entry.name);
    if (entry.isDirectory()) yield* walk(full);
    else if (/\.(cpp|hpp)$/.test(entry.name)) yield full;
  }
}

const failures = [];
let rows = 0;
for (const file of walk(srcDir)) {
  const rel = relative(root, file);
  const src = code(readFileSync(file, 'utf8'));
  rows += [...src.matchAll(ROW)].length;
  failures.push(...problems(rel, src));
}

assert.deepEqual(failures, [], `\n${failures.join('\n')}\n`);
// A floor, just below today's count, so a pattern that stopped matching
// (and so reads nothing) fails rather than passing on no rows.
const ROW_FLOOR = 33;
assert.ok(rows >= ROW_FLOOR, `form_actions read only ${rows} rows (expected at least ${ROW_FLOOR}): the ROW pattern no longer matches`);
console.log(`form_actions: ok (${rows} rows)`);
