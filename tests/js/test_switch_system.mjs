import { readFileSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve, relative, join } from 'node:path';
import assert from 'node:assert/strict';

// Every on/off setting is a ui::form_switch (src/widgets/form_switch.hpp).
// Two parts keep it so:
//   1. no file under src/ names form_checkbox but the ones that may: its own
//      header, form_switch, the photo questions' boxes in people_editor.cpp
//      (add_question_box, which stays a checkbox on purpose) and the
//      assignee picker's no-JavaScript list;
//   2. nothing constructs a bare Wt::WCheckBox but form_checkbox.hpp.
const here = dirname(fileURLToPath(import.meta.url));
const root = resolve(here, '../..');
const srcDir = resolve(root, 'src');

const MAY_NAME = new Set([
  'src/widgets/form_checkbox.hpp',
  'src/widgets/form_switch.hpp',
  'src/widgets/form_switch.cpp',
  'src/admin/people_editor.cpp',
  'src/tasks/assignee_picker.cpp',
  'src/tasks/assignee_picker.hpp',
]);

// Callers not yet converted to switches. Tasks 2-4 remove these.
const TEMPORARY = new Set([
  'src/admin/documents_admin.cpp',
  'src/admin/event_editor.cpp',
  'src/admin/placed_image_field.cpp',
  'src/admin/placed_image_field.hpp',
  'src/admin/placement_form.cpp',
  'src/tasks/notifications_view.cpp',
  'src/tasks/settings_view.cpp',
  'src/widgets/members_section.cpp',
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

const failures = [];
for (const file of walk(srcDir)) {
  const rel = relative(root, file);
  const lines = code(readFileSync(file, 'utf8')).split('\n');
  lines.forEach((line, i) => {
    if (/\bform_checkbox\b/.test(line) && !MAY_NAME.has(rel) && !TEMPORARY.has(rel)) {
      failures.push(`${rel}:${i + 1}: names form_checkbox; a setting is a ui::form_switch (add_switch)`);
    }
    if (/new\s+Wt::WCheckBox\b|WCheckBox>\s*\(/.test(line) && rel !== 'src/widgets/form_checkbox.hpp') {
      failures.push(`${rel}:${i + 1}: constructs a bare Wt::WCheckBox`);
    }
  });
}

// A stale allow-list entry hides a conversion that happened.
for (const rel of TEMPORARY) {
  const text = code(readFileSync(resolve(root, rel), 'utf8'));
  if (!/\bform_checkbox\b/.test(text)) failures.push(`${rel}: no longer names form_checkbox; remove it from TEMPORARY`);
}

assert.deepEqual(failures, [], `\n${failures.join('\n')}\n`);
console.log('switch_system: ok');
