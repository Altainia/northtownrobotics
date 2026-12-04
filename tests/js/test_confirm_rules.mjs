import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/confirm.js's two rules, pulled out as window.ntrConfirmRules:
// whether typed text matches a must-type field (the server's
// ui::typed_matches, which re-checks every press), and whether a click on an
// answer is a stray (a double click's second, or a press begun before the
// popup opened). The rest of the file is listeners; it is loaded here with a
// document that records them and has no body yet.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/confirm.js'), 'utf8');
const window = {};
const document = { body: null, addEventListener() {} };
vm.runInNewContext(source, { window, document });
const rules = window.ntrConfirmRules;
assert.ok(rules, 'confirm.js defines window.ntrConfirmRules');

let count = 0;

// typedMatches: surrounding ASCII whitespace ignored, everything else exact.
assert.equal(rules.typedMatches('alex', 'alex'), true);
assert.equal(rules.typedMatches('  alex\t\n', 'alex'), true);
assert.equal(rules.typedMatches('\v\f\ralex\r', 'alex'), true);
assert.equal(rules.typedMatches('Alex', 'alex'), false, 'case counts');
assert.equal(rules.typedMatches('al ex', 'alex'), false, 'inner space counts');
assert.equal(rules.typedMatches(' alex', 'alex'), false, 'a no-break space is not ASCII whitespace');
assert.equal(rules.typedMatches('alex　', 'alex'), false, 'nor an ideographic space');
assert.equal(rules.typedMatches('', 'alex'), false);
assert.equal(rules.typedMatches('alex', null), false, 'no must-type text: never a match');
count += 9;

// isStray(detail, pressedAt, openedAt).
assert.equal(rules.isStray(2, 50, 10), true, "a double click's second click");
assert.equal(rules.isStray(3, 50, 10), true, 'a triple click');
assert.equal(rules.isStray(0, 0, 100), false, 'a keyboard press always counts');
assert.equal(rules.isStray(1, 5, 10), true, 'a press begun before the popup opened');
assert.equal(rules.isStray(1, 10, 10), false, 'a press as it opened is not before it');
assert.equal(rules.isStray(1, 50, 10), false, 'a press after it opened');
assert.equal(rules.isStray(1, -Infinity, undefined), false, 'no opening stamped: counts');
assert.equal(rules.isStray(1, -Infinity, 10), true, 'no press seen at all, the popup stamped: before it');
count += 8;

console.log(`confirm_rules: ${count} checks passed`);
