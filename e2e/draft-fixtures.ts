import { expect, type Page } from '@playwright/test';

import { serverDatabaseFile } from './playwright.config';
import { clickSettled, gotoSettled } from './wt-helpers';
import { expectToastContaining } from './toasts';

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

// Every photo `username` has in the tray, oldest first: what a spec compares
// before and after its own upload to know which photo is the one it added.
export function trayPhotosOf(username: string): { id: number; key: string; file: string }[] {
  return withDatabase((db) =>
    (
      db
        .prepare(
          'select t.id as id, t.photo_key as key, t.file as file from photo_tray t join auth_user u on u.id = t.uploaded_by ' +
            'where u.username = ? order by t.id',
        )
        .all(username) as { id: number; key: string; file: string }[]
    ).map((row) => ({ id: Number(row.id), key: row.key, file: row.file })),
  );
}

// Which drafts and unsaved copies name `key` as a whole JSON string in what
// they hold, as "content_draft 12 (sponsor 3)" and "unsaved_copy 4 (robot 1,
// owner e2e-x)": for a failure message, when a tray photo's delete is refused
// as in use. The key is matched with its quotes by instr(), never LIKE, so
// photo.2026-12-07-1 does not find photo.2026-12-07-10 and no character in a
// key is a wildcard.
export function storedUsesOfKey(key: string): string[] {
  return withDatabase((db) => {
    const quoted = JSON.stringify(key);
    const drafts = db
      .prepare(
        'select id, entity_kind as kind, entity_id as entity from content_draft where ' +
          'instr(snapshot_json, ?) > 0 or instr(placements_json, ?) > 0 or instr(album_changes_json, ?) > 0',
      )
      .all(quoted, quoted, quoted) as { id: number; kind: string; entity: number }[];
    const copies = db
      .prepare(
        'select c.id as id, c.entity_kind as kind, c.entity_id as entity, u.username as owner from unsaved_copy c ' +
          'left join auth_user u on u.id = c.owner_id where ' +
          'instr(c.snapshot_json, ?) > 0 or instr(c.placements_json, ?) > 0 or instr(c.album_changes_json, ?) > 0',
      )
      .all(quoted, quoted, quoted) as { id: number; kind: string; entity: number; owner: string | null }[];
    return [
      ...drafts.map((d) => `content_draft ${d.id} (${d.kind} ${d.entity})`),
      ...copies.map((c) => `unsaved_copy ${c.id} (${c.kind} ${c.entity}, owner ${c.owner ?? 'gone'})`),
    ];
  });
}

// Makes every unsaved copy of `kind` ('page', 'robot', ...) that `username`
// holds unreadable, as a copy whose snapshot no longer parses is: what the
// preview and the editor then say cannot be reached through the UI. Returns
// how many copies it changed.
export function corruptUnsavedCopiesOf(username: string, kind: string): number {
  return withDatabase((db) => {
    const result = db
      .prepare(
        "update unsaved_copy set snapshot_json = 'not a snapshot' where entity_kind = ? and " +
          'owner_id = (select id from auth_user where username = ?)',
      )
      .run(kind, username);
    return Number(result.changes);
  });
}

// Makes every working-copy store of `username` fail (a trigger refusing
// their unsaved_copy writes), as a database that will not take the write
// does: what the editor says then cannot be reached through the UI. Scoped to
// that one account, so a parallel spec's stores are untouched; undone by
// allowWorkingCopyStores.
function storeTriggerName(username: string): string {
  return `e2e_refuse_copy_${username.replace(/[^A-Za-z0-9_]/g, '_')}`;
}

export function refuseWorkingCopyStores(username: string) {
  withDatabase((db) => {
    const id = Number(
      (db.prepare('select id from auth_user where username = ?').get(username) as { id: number | bigint }).id,
    );
    const name = storeTriggerName(username);
    for (const when of ['insert', 'update']) {
      db.exec(
        `create trigger if not exists ${name}_${when} before ${when} on unsaved_copy ` +
          `when new.owner_id = ${id} begin select raise(abort, 'refused'); end`,
      );
    }
  });
}

export function allowWorkingCopyStores(username: string) {
  withDatabase((db) => {
    const name = storeTriggerName(username);
    db.exec(`drop trigger if exists ${name}_insert`);
    db.exec(`drop trigger if exists ${name}_update`);
  });
}

// This person's stored working copy of an item, as JSON text, or null.
export function workingCopyOf(username: string, kind: string): string | null {
  return withDatabase((db) => {
    const row = db
      .prepare(
        'select snapshot_json from unsaved_copy where entity_kind = ? and ' +
          'owner_id = (select id from auth_user where username = ?)',
      )
      .get(kind, username) as { snapshot_json: string } | undefined;
    return row ? row.snapshot_json : null;
  });
}

// A 16 x 16 JPEG, for the tray.
export const TRAY_JPEG = Buffer.from(
  '/9j/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwzOko+MzZGNywtQFdBRkxOUlNSMj5aYVpQYEpRUk//wAALCAAQABABAREA/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/9oACAEBAAA/APMKKKK//9k=',
  'base64',
);

// One photo into the tray, as whoever `page` is signed in as.
export async function uploadToTray(page: Page, name: string) {
  await gotoSettled(page, '/admin/photos');
  await page.locator('#photo-tray-file-group input[type="file"]').setInputFiles({
    name,
    mimeType: 'image/jpeg',
    buffer: TRAY_JPEG,
  });
  await clickSettled(page, '#photo-tray-submit');
  await expectToastContaining(page, 'Added 1 photo.', { timeout: 20_000 });
}

// The Photos tab's card for the tray file `file`.
export function trayCard(page: Page, file: string) {
  return page.locator('li.photo-tray-card').filter({ has: page.locator(`img[src$="/${file}"]`) });
}

// Deletes the tray photo `file` from the Photos tab, if it is there and may
// be deleted (scripted: the confirmation is a popup).
export async function deleteTrayPhoto(page: Page, file: string) {
  await gotoSettled(page, '/admin/photos');
  await page.waitForFunction(() => document.documentElement.hasAttribute('data-scripted'));
  const card = trayCard(page, file);
  if ((await card.count()) === 0 || (await card.locator('button[id^="photo-delete-"]').count()) === 0) return;
  await clickSettled(page, card.locator('button[id^="photo-delete-"]'));
  await clickSettled(page, '#photo-delete-action');
  await expect(card).toHaveCount(0);
}

// In the open picker: chooses the tray photo `key` and writes its alt text.
export async function placeFromTray(page: Page, key: string, alt: string) {
  const picker = page.locator('dialog#picker-dialog[open]');
  await expect(picker).toBeVisible();
  const tile = picker.locator('.picker-grid > li > button', { hasText: key });
  await expect(tile).toContainText('Not yet on the site');
  await clickSettled(page, tile);
  await clickSettled(page, '#picker-use');
  await expect(picker.locator('#placement-alt')).toBeVisible();
  await picker.locator('#placement-alt').fill(alt);
  await clickSettled(page, '#placement-done');
  await expect(picker).toHaveCount(0);
}

// A robot Not on site showing `imageKey` as its hero, with no place in the
// image list: one row of Missing descriptions (alt text per use), which the
// shared server otherwise never has, since every image place the migration
// made carries its image's old words. Written straight into the database
// under a fresh id, so the server holds nothing cached for it; returns the id.
// Remove it with removeRobotRow (or through its editor's Delete robot…).
export function plantUndescribedRobot(name: string, slug: string, imageKey: string): number {
  return withDatabase((db) => {
    // The id the insert made, never one read back by slug: a slug another
    // row already holds (a run that left one behind) would hand back that
    // row, and the caller would test and then delete the wrong robot.
    const inserted = db
      .prepare(
        'insert into robot (version, year, name, slug, season, description, specs, awards, hero_asset_key, published) ' +
          "values (0, 2030, ?, ?, '', '', '', '', ?, 0)",
      )
      .run(name, slug, imageKey);
    return Number(inserted.lastInsertRowid);
  });
}

// Removes a robot row planted above, if it is still there.
export function removeRobotRow(id: number) {
  withDatabase((db) => {
    db.prepare('delete from robot where id = ?').run(id);
  });
}

// Writes `json` as the album changes of the saved draft of the page slugged
// `slug`, as a build before the album editor stored them: a JSON array of
// changes ({album, key, add}), which the server reads against the live album
// (album_state.hpp's old form). The UI never writes that form any more.
// Returns how many drafts it changed (1, or 0 when the page has none).
export function plantLegacyAlbumDraft(slug: string, json: string): number {
  return withDatabase((db) => {
    const result = db
      .prepare(
        "update content_draft set album_changes_json = ? where entity_kind = 'page' and " +
          'entity_id = (select id from page where slug = ?)',
      )
      .run(json, slug);
    return Number(result.changes);
  });
}

// Makes the saved draft of the page slugged `slug` read as `username`'s: its
// saved_by and every submission of it, as a student's Submit would have left
// them, so a coach's editor offers Send back… (draft changes and review spec).
// Returns how many drafts it changed (1, or 0 when the page has none).
export function attributePageDraftTo(slug: string, username: string): number {
  return withDatabase((db) => {
    const who = '(select id from auth_user where username = ?)';
    const page = "entity_kind = 'page' and entity_id = (select id from page where slug = ?)";
    db.prepare(`update draft_submission set submitted_by = ${who} where ${page}`).run(username, slug);
    const result = db.prepare(`update content_draft set saved_by = ${who} where ${page}`).run(username, slug);
    return Number(result.changes);
  });
}
