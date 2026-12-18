import { mkdirSync, rmSync, writeFileSync } from 'node:fs';
import path from 'node:path';

import { mediaDir, serverDatabaseFile } from './playwright.config';

// Team documents, seeded straight into the server's database and its
// media/documents/ directory: a heading row, a document row and the file
// document_store would have written (<media>/documents/<id>.<kind>): how a
// spec puts a document in place without driving the Documents tab's upload
// (documents-admin.spec.ts drives that). Every seeded document is the spec's own
// heading, so removeSeededDocument takes the heading with it and touches
// nothing another spec made.

// node:sqlite, loaded without its "SQLite is an experimental feature" warning
// (draft-fixtures.ts does the same).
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
    db.exec('PRAGMA busy_timeout = 10000');
    return work(db);
  } finally {
    db.close();
  }
}

// One bit per auth::role, in its order (documents::role_bit).
export type DocumentRole = 'student' | 'parent' | 'mentor' | 'coach' | 'admin';
const ROLE_BITS: Record<DocumentRole, number> = { student: 1, parent: 2, mentor: 4, coach: 8, admin: 16 };

// auth::role's order, as document_highlight_role.role stores it.
const ROLE_INDEX: Record<DocumentRole, number> = { student: 0, parent: 1, mentor: 2, coach: 3, admin: 4 };

// A time as Wt stores a WDateTime here (UTC, ISO 8601 without the zone).
export function storedTime(at: Date): string {
  return at.toISOString().replace('Z', '');
}

export interface SeededDocument {
  id: number;
  headingId: number;
  // '' for a link, which has no file.
  file: string;
}

function documentsDir(): string {
  return path.join(mediaDir, 'documents');
}

// A heading of its own holding one document visible to `roles`, with `bytes`
// as its file; or, given `url`, a link (kind 'link', no file written).
export function seedDocument(opts: {
  heading: string;
  // An existing heading to put the document under, last, instead of making
  // one; `heading` is then ignored. removeSeededDocument still takes the
  // heading, so remove the documents sharing it together.
  headingId?: number;
  title: string;
  roles: DocumentRole[];
  bytes: Buffer;
  kind?: string;
  // A link's address, in its stored form (https://…): the document is a
  // link, and `bytes`, `kind` and `displayName` are not used.
  url?: string;
  displayName?: string;
  description?: string;
  // Highlighted now (spec 2026-12-15-document-highlights-design.md):
  // highlighted_at and each ticked role's row at `since` (default now), by
  // `by` (default 0, nobody), ending at `until` (default never).
  //
  // THE SHARED-SERVER RULE. A highlight reaches the bell and the Documents
  // link of EVERY account of a ticked role on the one server all workers
  // share, and other specs assert students', coaches' and admins' bells
  // exactly. So a highlight dated now (seeded here, or made through the
  // Documents tab) may tick only Parents or Mentors, and only in a spec whose
  // readers are its own accounts (document-highlights.spec.ts, which asserts
  // its parents' bells exactly once they have looked). Anything else is dated
  // long ago (a11y-states.spec.ts's LONG_AGO): it reaches only a reader who
  // has never opened /documents, so it rings nobody else's bell. A highlight
  // ticked for no role counts for nobody at all. Refused below when broken.
  highlight?: { since?: Date; until?: Date; by?: number };
}): SeededDocument {
  const isLink = opts.url !== undefined;
  const kind = isLink ? 'link' : (opts.kind ?? 'pdf');
  if (opts.highlight !== undefined) {
    const recent = (opts.highlight.since ?? new Date()).getTime() > Date.now() - 60 * 60 * 1000;
    const loud = opts.roles.filter((r) => r !== 'parent' && r !== 'mentor');
    if (recent && loud.length > 0) {
      throw new Error(
        `e2e: a highlight dated now may tick only Parents or Mentors, not ${loud.join(', ')}: ` +
          'it would ring every such account on the shared server (see seedDocument). Date it long ago.',
      );
    }
  }
  const roles = opts.roles.reduce((set, r) => set | ROLE_BITS[r], 0);
  const seeded = withDatabase((db) => {
    db.exec('BEGIN IMMEDIATE');
    try {
      let headingId: number;
      if (opts.headingId !== undefined) {
        headingId = opts.headingId;
      } else {
        const headingPosition = Number(
          (db.prepare('select coalesce(max(position), 0) + 1 as p from document_heading').get() as { p: number }).p,
        );
        const heading = db
          .prepare('insert into document_heading (version, title, position) values (0, ?, ?)')
          .run(opts.heading, headingPosition);
        headingId = Number(heading.lastInsertRowid);
      }
      const position = Number(
        (
          db
            .prepare('select coalesce(max(position), 0) + 1 as p from "document" where heading_id = ?')
            .get(headingId) as { p: number }
        ).p,
      );
      const row = db
        .prepare(
          'insert into "document" (version, heading_id, title, description, display_name, kind, size_bytes, roles, ' +
            "position, uploaded_at, uploaded_by, url) values (0, ?, ?, ?, ?, ?, ?, ?, ?, '2026-12-07T12:00:00.000', 0, ?)",
        )
        .run(
          headingId,
          opts.title,
          opts.description ?? '',
          isLink ? '' : (opts.displayName ?? `${opts.title}.${kind}`),
          kind,
          isLink ? 0 : opts.bytes.length,
          roles,
          position,
          // Always named: a fresh database's url column has no default.
          opts.url ?? '',
        );
      const id = Number(row.lastInsertRowid);
      if (opts.highlight !== undefined) {
        const since = storedTime(opts.highlight.since ?? new Date());
        db.prepare('update "document" set highlighted_at = ?, highlight_until = ? where id = ?').run(
          since,
          opts.highlight.until === undefined ? null : storedTime(opts.highlight.until),
          id,
        );
        for (const role of opts.roles) {
          db.prepare(
            'insert into document_highlight_role (document_id, role, since, by_user_id) values (?, ?, ?, ?)',
          ).run(id, ROLE_INDEX[role], since, opts.highlight.by ?? 0);
        }
      }
      let file = '';
      if (!isLink) {
        file = path.join(documentsDir(), `${id}.${kind}`);
        mkdirSync(documentsDir(), { recursive: true });
        writeFileSync(file, opts.bytes);
      }
      db.exec('COMMIT');
      return { id, headingId, file };
    } catch (error) {
      db.exec('ROLLBACK');
      throw error;
    }
  });
  return seeded;
}

// The document, its file and its heading, gone. Safe to call twice.
export function removeSeededDocument(doc: SeededDocument | undefined) {
  if (doc === undefined) return;
  withDatabase((db) => {
    // A highlight's role rows go with it, as document_db::remove_row deletes them.
    db.prepare('delete from document_highlight_role where document_id = ?').run(doc.id);
    db.prepare('delete from "document" where id = ?').run(doc.id);
    db.prepare('delete from document_heading where id = ?').run(doc.headingId);
  });
  rmSync(doc.file, { force: true });
}

// A small PDF-shaped file: the bytes a download must hand back unchanged.
export function pdfBytes(tag: string): Buffer {
  return Buffer.from(`%PDF-1.4\n% ${tag}\n1 0 obj << >> endobj\ntrailer << >>\n%%EOF\n`, 'utf8');
}

// Every document and heading the suite seeded and left behind (a heading
// titled "E2E …", as every seed above is named by the specs), removed with
// their files; answers the titles of any other document a parent could open,
// which serial-after-all's empty scan refuses to touch.
export function removeSuiteDocuments(): string[] {
  return withDatabase((db) => {
    const ours = db
      .prepare(
        'select d.id as id, d.kind as kind, h.id as heading from "document" d join document_heading h on h.id = d.heading_id ' +
          "where h.title like 'E2E %'",
      )
      .all() as { id: number; kind: string; heading: number }[];
    for (const row of ours) {
      db.prepare('delete from document_highlight_role where document_id = ?').run(row.id);
      db.prepare('delete from "document" where id = ?').run(row.id);
      rmSync(path.join(documentsDir(), `${Number(row.id)}.${row.kind}`), { force: true });
    }
    db.prepare("delete from document_heading where title like 'E2E %' and id not in (select heading_id from \"document\")").run();
    const others = db
      .prepare('select title from "document" where (roles & ?) != 0')
      .all(ROLE_BITS.parent) as { title: string }[];
    return others.map((row) => row.title);
  });
}
