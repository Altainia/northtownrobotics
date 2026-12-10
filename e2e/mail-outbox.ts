import { expect } from '@playwright/test';

import { serverDatabaseFile } from './playwright.config';

// The suite's mail outbox, read straight from the server's database: the
// SMTP host the suite names cannot resolve, so every message stays there.

// node:sqlite, loaded without its "SQLite is an experimental feature"
// warning: that is a note about this Node release, not about the suite, and
// it is the only noise the file's output would otherwise carry. Node emits it
// once, synchronously, as the module first loads.
type Sqlite = typeof import('node:sqlite');
let sqlite: Sqlite | undefined;
export function loadSqlite(): Sqlite {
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

function isBusy(error: unknown): boolean {
  const text = error instanceof Error ? error.message : String(error);
  return text.includes('database is locked') || text.includes('database is busy');
}

// The newest link of this shape mailed to `recipient`. The suite's SMTP host
// cannot resolve, so the message stays in the outbox, and the outbox is the
// only place the raw token exists.
export async function mailedLink(recipient: string, shape: RegExp): Promise<string> {
  let found = '';
  await expect
    .poll(
      () => {
        // The server may hold its write lock at this moment: that is "not
        // yet", and the poll asks again, never a failure.
        let db;
        try {
          db = new (loadSqlite().DatabaseSync)(serverDatabaseFile, { readOnly: true });
        } catch (error) {
          if (isBusy(error)) {
            return '';
          }
          throw error;
        }
        try {
          const rows = db
            .prepare('select body from email_message where recipient = ? order by id desc')
            .all(recipient) as { body: string }[];
          for (const row of rows) {
            const match = row.body.match(shape);
            if (match) {
              found = match[0];
              return found;
            }
          }
          return '';
        } catch (error) {
          if (isBusy(error)) {
            return '';
          }
          throw error;
        } finally {
          db.close();
        }
      },
      { message: `a mail to ${recipient} carrying ${shape}` },
    )
    .not.toBe('');
  return found;
}
