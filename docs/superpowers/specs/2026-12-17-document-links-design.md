# Links as team documents — short design

Approved 2026-12-17.

## Intent

The team wants its resources in one place on `/documents`: the season's game manual, the field CAD files and
other internal or external pages, sitting under the same headings as uploaded files and highlightable the same
way. Today a document is always an uploaded file (`media/documents/<id>.<kind>`, served by `/document/<id>`).

## Design

- **A document is a file or a link.** "+ Add document" (and `/admin/documents/new[/<heading id>]` without
  JavaScript) offers the choice. A link has an address, a Title, an optional one-line Description, a Heading and
  "Who can open it", like a file; Edit… changes any of them (a file's kind never becomes a link's or back).
- **The address** accepts `https://` and `http://` (any case). A bare host-and-path (`firstinspires.org/…`) is
  completed to `https://`, as a sponsor's website is. Anything else (`javascript:`, `file:`, `mailto:`, a
  relative path, no host) is refused on the field. Kept as typed once completed.
- **On `/documents`** a link sits among its heading's files in the same order, its title an external link
  (`ui::mark_external`: new tab, the external-link icon, "opens in a new tab"); where a file says "PDF, 2 MB", a
  link says its host ("frc-manual.firstinspires.org").
- **On the Documents tab** a link moves, drags (within and across headings), edits, deletes and highlights exactly
  as a file does. Deleting a link removes only the row.
- **"Who can open it" for a link only hides it.** The site cannot guard a page it does not serve: a role not ticked
  never sees the link on `/documents` or in the Highlighted section, but anyone with the address can open it. The
  form says so beside the address. `/document/<id>` for a link is the ordinary 404 (nothing to download).
- **Highlights, the bell and the Documents link's glow** count links like files.

## Approaches

1. **A link is a document row with a kind of `link` and a `url` column** (chosen): one list, one order, one
   highlight model, one form with a choice at the top.
2. A separate links table under each heading: two orders to merge and every drag, highlight and count written
   twice.
3. A link as an uploaded `.url` file: the download would hand members a file to open rather than the page.

## Non-goals

Checking that a link still works; previews or thumbnails of the linked page; links anywhere but team documents.

## Left to the builder

The schema change (a `documents` v3 migration with `pragma_table_info` guards; a link row has no stored file),
how the form shows the choice (radio pair or two buttons), and the field ids, following the existing
`documents-*` spelling.
