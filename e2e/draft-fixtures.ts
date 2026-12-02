import { serverDatabaseFile } from './playwright.config';

// Reading the tray from the server's database: the neutral key and stored file
// name of a photo a spec has just uploaded, which the UI shows only as a tile
// among everyone's. Placing a photo in a draft is the picker's job, and every
// spec does that through the UI.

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
