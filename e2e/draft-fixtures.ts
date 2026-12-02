import { serverDatabaseFile } from './playwright.config';

// Placing a tray photo in a page's draft, straight in the server's database.
//
// The drafters' picker (Task 10) is what places a tray photo with its alt text
// through the UI; until it exists, a spec that needs a draft placing one types
// the photo's key into a section's image field, saves the draft, and adds the
// placement here — the row the picker will write. Everything after that
// (Preview, the publish confirmation, Publish itself) is driven through the UI.
// Task 10 replaces these calls with the picker.

// node:sqlite, loaded without its "SQLite is an experimental feature" warning:
// a note about this Node release, not about the suite (sign-out-elsewhere.spec.ts
// does the same).
type Sqlite = typeof import('node:sqlite');
let sqlite: Sqlite | undefined;
function loadSqlite(): Sqlite {
  if (sqlite === undefined) {
    const emitWarning = process.emitWarning;
    process.emitWarning = ((warning: string | Error, ...rest: unknown[]) => {
      const text = typeof warning === 'string' ? warning : warning.message;
      if (text.includes('SQLite is an experimental feature')) {
        return;
      }
      (emitWarning as (...args: unknown[]) => void).call(process, warning, ...rest);
    }) as typeof process.emitWarning;
    try {
      // eslint-disable-next-line @typescript-eslint/no-require-imports
      sqlite = require('node:sqlite') as Sqlite;
    } finally {
      process.emitWarning = emitWarning;
    }
  }
  return sqlite;
}

function withDatabase<T>(work: (db: InstanceType<Sqlite['DatabaseSync']>) => T): T {
  const db = new (loadSqlite().DatabaseSync)(serverDatabaseFile);
  try {
    // The server holds its own connections to this file.
    db.exec('PRAGMA busy_timeout = 10000');
    return work(db);
  } finally {
    db.close();
  }
}

// The newest photo `username` put in the tray: its neutral key and its file
// under media/tray/.
export function newestTrayPhotoOf(username: string): { key: string; file: string } {
  return withDatabase((db) => {
    const row = db
      .prepare(
        'select t.photo_key as key, t.file as file from photo_tray t join auth_user u on u.id = t.uploaded_by ' +
          'where u.username = ? order by t.id desc limit 1',
      )
      .get(username) as { key: string; file: string } | undefined;
    if (row === undefined) throw new Error(`no tray photo uploaded by ${username}`);
    return { key: row.key, file: row.file };
  });
}

export interface Placement {
  where: string;
  key: string;
  alt_text: string;
  credit?: string;
  caption?: string;
  from_tray: boolean;
}

// Adds `placement` to the saved draft of the page whose live slug is `slug`
// (draft_payload's placements_json). The editor reads it on its next load.
export function placeInPageDraft(slug: string, placement: Placement) {
  withDatabase((db) => {
    const page = db.prepare('select id from page where slug = ?').get(slug) as { id: number } | undefined;
    if (page === undefined) throw new Error(`no page ${slug}`);
    const draft = db
      .prepare("select placements_json from content_draft where entity_kind = 'page' and entity_id = ?")
      .get(page.id) as { placements_json: string } | undefined;
    if (draft === undefined) throw new Error(`no draft of ${slug}`);
    const placements = draft.placements_json ? (JSON.parse(draft.placements_json) as Placement[]) : [];
    placements.push({ credit: '', caption: '', ...placement });
    db.prepare("update content_draft set placements_json = ? where entity_kind = 'page' and entity_id = ?").run(
      JSON.stringify(placements),
      page.id,
    );
  });
}
