import { readFileSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve, relative, join } from 'node:path';
import assert from 'node:assert/strict';

// Every on/off setting is a ui::form_switch (src/widgets/form_switch.hpp).
// Two parts keep it so:
//   1. no file under src/ names form_checkbox but the ones that may: its own
//      header, form_switch and the assignee picker's no-JavaScript list; and
//      people_editor.cpp only for the photo questions' boxes, which stay
//      checkboxes on purpose: the include, a pointer to one, and
//      add_question_box (its signature and body) where the box is built;
//   2. nothing constructs a bare Wt::WCheckBox but form_checkbox.hpp.
const here = dirname(fileURLToPath(import.meta.url));
const root = resolve(here, '../..');
const srcDir = resolve(root, 'src');

const MAY_NAME = new Set([
  'src/widgets/form_checkbox.hpp',
  'src/widgets/form_switch.hpp',
  'src/widgets/form_switch.cpp',
  'src/tasks/assignee_picker.cpp',
  'src/tasks/assignee_picker.hpp',
  // a checklist item is a box drawn as a box (spec 2026-12-17, Part 1), not an on/off setting
  'src/tasks/checklist_panel.cpp',
  // a checklist item is a box drawn as a box (spec 2026-12-17, Part 1), not an on/off setting
  'src/tasks/checklist_panel.hpp',
]);

function* walk(dir) {
  for (const entry of readdirSync(dir, { withFileTypes: true })) {
    const full = join(dir, entry.name);
    if (entry.isDirectory()) yield* walk(full);
    else if (/\.(cpp|hpp)$/.test(entry.name)) yield full;
  }
}

// Comments blanked, newlines kept, so a mention in a comment is no use.
function code(text) {
  return text
    .replace(/\/\*[\s\S]*?\*\//g, (m) => m.replace(/[^\n]/g, ' '))
    .replace(/\/\/[^\n]*/g, '');
}

const PEOPLE = 'src/admin/people_editor.cpp';

// The lines of `lines` inside add_question_box: its signature through the
// brace that closes its body.
function questionBoxLines(lines) {
  const inside = new Set();
  const start = lines.findIndex((l) => /\badd_question_box\s*\(/.test(l) && /form_checkbox/.test(l));
  if (start < 0) return inside;
  let depth = 0;
  let opened = false;
  for (let i = start; i < lines.length; i++) {
    inside.add(i);
    for (const c of lines[i]) {
      if (c === '{') { depth++; opened = true; }
      if (c === '}') depth--;
    }
    if (opened && depth === 0) break;
  }
  return inside;
}

// What is wrong with one file's code (comments already blanked).
export function problems(rel, source) {
  const out = [];
  const lines = source.split('\n');
  const kept = rel === PEOPLE ? questionBoxLines(lines) : new Set();
  lines.forEach((line, i) => {
    if (/\bform_checkbox\b/.test(line) && !MAY_NAME.has(rel)) {
      const include = /#include\s+"widgets\/form_checkbox\.hpp"/.test(line);
      // A pointer to a box built inside add_question_box is no construction.
      const pointer = /form_checkbox\s*\*/.test(line) && !/(addNew|make_unique|make_shared)\s*<\s*(ui::)?form_checkbox\s*>|new\s+(ui::)?form_checkbox\b/.test(line);
      if (!(rel === PEOPLE && (include || pointer || kept.has(i)))) {
        out.push(`${rel}:${i + 1}: names form_checkbox; a setting is a ui::form_switch (add_switch)`);
      }
    }
    if (/new\s+(Wt::)?WCheckBox\b|WCheckBox>\s*\(/.test(line) && rel !== 'src/widgets/form_checkbox.hpp') {
      out.push(`${rel}:${i + 1}: constructs a bare Wt::WCheckBox`);
    }
  });
  return out;
}

// The rule itself, on small inputs.
const keptSample = [
  '#include "widgets/form_checkbox.hpp"',
  'ui::form_checkbox* add_question_box(A* p)',
  '{',
  '  auto* const box = row->addNew<ui::form_checkbox>();',
  '  return box;',
  '}',
  'ui::form_checkbox* previous{nullptr};',
  'auto photo_box = std::make_shared<ui::form_checkbox*>(nullptr);',
].join('\n');
assert.deepEqual(problems(PEOPLE, keptSample), [], 'the kept photo-question boxes are allowed');
assert.equal(problems(PEOPLE, keptSample + '\nauto b = row->addNew<ui::form_checkbox>();').length, 1,
  'a new construction outside add_question_box fails');
assert.equal(problems(PEOPLE, keptSample + '\nauto b = std::make_unique<ui::form_checkbox>();').length, 1,
  'make_unique outside add_question_box fails');
assert.equal(problems(PEOPLE, keptSample + '\nui::form_checkbox* b = new ui::form_checkbox();').length, 1,
  'a pointer line that constructs with new fails');
assert.equal(problems('src/admin/other.cpp', 'auto* b = new WCheckBox();').length, 1, 'an unqualified new WCheckBox fails');
assert.equal(problems('src/admin/other.cpp', 'auto* b = new Wt::WCheckBox();').length, 1, 'new Wt::WCheckBox fails');
assert.equal(problems('src/admin/other.cpp', 'ui::form_checkbox* x;').length, 1, 'another file fails');

const failures = [];
for (const file of walk(srcDir)) {
  const rel = relative(root, file);
  failures.push(...problems(rel, code(readFileSync(file, 'utf8'))));
}

assert.deepEqual(failures, [], `\n${failures.join('\n')}\n`);
console.log('switch_system: ok');
