import { readFileSync } from 'fs';
import { join } from 'path';

import globalSetup from './global-setup';
import { mediaDir, serverDatabaseFile } from './playwright.config';

// The `globalSetup:` hook. This Playwright starts the webServer before it, so
// the server has seeded its fresh database and scanned the fixture image list
// by now, and no test has run yet. globalSetup() itself already ran while the
// config was evaluated (playwright.config.ts says why) and returns at once.
//
// What this adds: global-setup.ts keys each content image's "places" entry
// (`section:<n>`, `robot:<n>`, `sponsor:<n>`) by the ids it expects the seed
// loader to give a fresh database. Those ids cannot be read from the database
// first, since the server seeds and scans in one start, so they are checked
// here instead: a wrong id would draw that image as nothing, with no log line
// (an undescribed place is not a missing image) and every gate still green.
export default function hook() {
  globalSetup();

  const manifest = JSON.parse(readFileSync(join(mediaDir, 'manifest.json'), 'utf8')) as {
    places?: { place: string; image: string }[];
  };
  const columns: Record<string, [string, string]> = {
    section: ['section', 'asset_key'],
    robot: ['robot', 'hero_asset_key'],
    sponsor: ['sponsor', 'logo_asset_key'],
  };

  // node:sqlite, without its "experimental feature" warning (draft-fixtures.ts
  // does the same).
  const emitWarning = process.emitWarning;
  process.emitWarning = ((warning: string | Error, ...rest: unknown[]) => {
    const text = typeof warning === 'string' ? warning : warning.message;
    if (text.includes('SQLite is an experimental feature')) return;
    (emitWarning as (...args: unknown[]) => void).call(process, warning, ...rest);
  }) as typeof process.emitWarning;
  let sqlite: typeof import('node:sqlite');
  try {
    // eslint-disable-next-line @typescript-eslint/no-require-imports
    sqlite = require('node:sqlite') as typeof import('node:sqlite');
  } finally {
    process.emitWarning = emitWarning;
  }

  const db = new sqlite.DatabaseSync(serverDatabaseFile);
  const mismatches: string[] = [];
  try {
    db.exec('PRAGMA busy_timeout = 10000');
    for (const { place, image } of manifest.places ?? []) {
      const [kind, id] = place.split(':');
      const column = columns[kind ?? ''];
      if (column === undefined) {
        mismatches.push(`${place}: not a content place`);
        continue;
      }
      const row = db.prepare(`select ${column[1]} as key from ${column[0]} where id = ?`).get(Number(id)) as
        | { key: string }
        | undefined;
      if (row === undefined) {
        mismatches.push(`${place}: no such ${column[0]} row (expected image '${image}')`);
      } else if (row.key !== image) {
        mismatches.push(`${place}: the row shows '${row.key}', the fixture describes '${image}'`);
      }
    }
  } finally {
    db.close();
  }
  if (mismatches.length > 0) {
    throw new Error(
      'e2e: the fixture image list describes places the seeded database does not have; ' +
        "global-setup.ts's contentPlaces no longer matches the seed loader's order:\n  " +
        mismatches.join('\n  '),
    );
  }
}
