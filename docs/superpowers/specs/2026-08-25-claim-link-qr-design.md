# Claim-link QR code — design

**Date:** 2026-08-25
**Status:** implemented and merged
**Sub-project:** 6 (standalone; depends on nothing in flight)

Four claims below turned out to be **wrong** and are corrected in place, each marked
**Correction**, rather than deleted or left to mislead the next reader: the axe coverage claim,
the "gone on the next `build()`" property, the aria-label wording, and the one open question.
`docs/known-issues.md`'s claim-link QR section carries the operational detail behind each.

## The problem

A coach mints a claim link for a student and then has to get it to them. Today the only way is
out of band — reading a 100-character URL aloud, texting it, writing it on paper. The screen
that shows the link is usually a laptop the student is standing next to, and the device that
needs the link is the phone in their hand.

A QR code closes exactly that gap: the coach turns the laptop around, the student scans, they
are on the claim page. Nothing else about the flow changes.

## What this is not

- **Not a second way to authenticate.** The QR encodes the same URL the link text already
  shows. It carries no new secret and grants no authority the link does not.
- **Not in email, ever.** Part C's self-service reset mails a link to the member's own verified
  address; that member is already holding the device. A scannable takeover token sitting in an
  inbox is strictly worse than a link, because it survives screenshotting and forwarding in a
  form people scan without reading.
- **Not a replacement for the link text.** The link stays exactly as it is. A QR that is the
  only way to get the token fails anyone reading with a screen reader, anyone whose camera is
  broken, and anyone who needs to send it to a student who is not in the room.

## Decisions

### The encoder is ours, in `src/qr/`

QR encoding for a short ASCII URL is a bounded, well-specified algorithm, and this project
already builds Wt from source rather than taking packages. A vendored library would be code we
own and must audit anyway, and the client-side alternative would put a takeover token through a
JavaScript library on a page whose CSP already requires `'unsafe-eval'` — more attack surface on
precisely the wrong page.

**Scope: byte mode, error-correction level M, versions 1–10.** Not all 40 versions and not all
four EC levels — that is substantially more table data and more surface to get subtly wrong, for
a feature with exactly one caller.

The claim URL is **100 characters** (`https://` + host + `/claim/` + a 64-character hex token),
which at EC-M is **version 6, 41×41 modules**. Versions 1–10 reach 213 bytes at EC-M, which
leaves room for a longer host name without ever revisiting this. **Anything that does not fit
returns an error rather than growing** — a silent upgrade to a version the tests never covered
is how an encoder starts producing codes that do not scan.

The figure to keep in view is not 213 but **six**: version 6 holds 106 bytes against the live
URL's 100, so six more characters still fit and the seventh moves the symbol to version 7. That
works
(version-information blocks are implemented and tested) and only the ceiling refuses — but it is
the boundary a host-name change actually crosses first, and `docs/known-issues.md` records what
each side of it costs.

### It renders inline, on the screen that already shows the token

`user_admin_widget`'s mint result gains the QR beside the existing link text. No image
resource, no route, no bytes on disk: the module grid becomes inline `<svg>` in the page body.

The alternative — an `/admin/claim-qr/<token>` image endpoint — was rejected because it puts a
full account-takeover token into a URL, and URLs are the thing reverse proxies log. The Caddy
layer in front of this site logs every request path. Inline rendering keeps the token in exactly
one place it already was.

### The widget gains `site_url`

**This is a real change and it fixes an existing wart.** `user_admin_widget` currently shows
`m_last_claim_path` — a *path*, `/claim/<token>` — and expects the coach to know the host. A
phone scanning a QR needs the absolute URL, so the widget takes `site_url` from `render_context`
(which already carries it, and which every other widget that builds an outward-facing link
already uses).

The link text becomes the absolute URL too. That is strictly better than what is there now.

## Security properties

These are the properties the implementation must hold, and each gets a test:

| Property | Why |
|---|---|
| The QR renders only where the plain token already renders | It adds no new exposure surface. If the token is not already on this screen, there is no QR. |
| The token never becomes a URL, a log line, or a file | Inline SVG only. No `data:` URI the browser might cache, no image route, no download affordance. |
| Shown once, and never recoverable afterwards | Only the token's hash is stored, so a link that is missed is gone and a new one must be minted. **Correction:** the second half of this row as originally written — "gone on the next `build()`" — is not what the code does, and was not true before this sub-project either. `build()` does not clear `m_last_claim_path`, so the link text *and* the QR survive every rebuild of the panel and end only on navigation away or a failed re-mint. The lifetime is identical between the two, which is what this row exists to guarantee; it is just longer than the row claimed. See "A minted claim link — and now its QR — stays on screen until somebody navigates away" in `docs/known-issues.md`. |
| Nothing QR-related touches `mail::` | Enforced by there being no call; recorded here so a future "email them the QR" idea meets a written decision. |
| An over-long input is refused, not truncated or upgraded | A truncated URL still scans — into a broken link. That failure is silent and lands on a student. |

## Accessibility

The `<svg>` carries `role="img"` and an `aria-label` naming what it is — as shipped, "QR code
for this claim link" (**Correction:** this section originally wrote "QR code for this member's
claim link"; the panel re-issues links for existing accounts as well as new ones, and the shipped
wording is neutral about which act produced it, matching the link text beside it) — plus a visible
caption. **The QR is never the only affordance:** the link text beside it is the accessible path,
and it is first in the DOM.

**Correction — this section was wrong about the gate, in two ways at once.** It claimed "`/admin`
is in the e2e suite's axe sweep with zero exclusions, so this is gated". The panel
(`user_admin_widget`) does not render under `/admin` at all: `members_section.cpp` appends it to
the signed-in account panel on **`/members`**, so `admin.spec.ts`'s route scans could never reach
it. And every `/members` scan that could reach it ran with `m_last_claim_path` empty — the claim
link and the QR appear only after a mint — so it was scanning the state in which neither element
exists. This is the same failure shape as the two mail-dependent controls recorded in
`docs/known-issues.md`, not the counter-example this paragraph claimed. It was closed during
implementation: `members.spec.ts`'s signed-in axe test now mints a link and rescans with the QR on
screen, and asserts the `role` and `aria-label` directly, since axe reports nothing about an
element that is absent.

## Testing

- **Known-answer vectors.** The QR specification publishes worked examples; the encoder is
  tested against them at each stage (data encoding, error correction, mask selection), not only
  on the final matrix. A single end-to-end vector passing hides which stage is wrong.
- **Mask selection is mutation-tested specifically.** The eight mask patterns and the four
  penalty rules are the easiest part to get subtly wrong while still producing a code that
  scans — which means a wrong implementation looks correct by hand. Each penalty rule gets a
  test that fails when that rule alone is broken.
- **A real decoder, in e2e.** A real browser rasterises the rendered SVG and a third-party
  decoder is asserted to round-trip it to the exact URL. (As shipped: a Playwright element
  screenshot of the inline `<svg>`, decoded by **jsQR** in the Node test process — a devDependency
  of `e2e/` only. Decoding outside the page rather than inside it keeps the site's CSP out of it
  entirely and keeps every decoder byte off the server.) Testing our encoder only against our own understanding is how
  both end up wrong together; this project has shipped tests that passed against broken code
  before, and the discipline exists because of it.
- **Refusal is tested**, not just capacity: an input one byte past version 10's limit returns
  the error.
- **axe** on **`/members`** with a link minted and the QR rendered — not `/admin`, which is a
  different route this widget never appears on. (**Correction**: this line originally said
  `/admin`.)

## Documentation deliverables

- `README.md` — a line in the accounts section: what the QR is, that the link still works, and
  that it is shown once.
- `docs/known-issues.md` — the deliberate exclusions (no QR in mail, no image route, no
  download), and the encoder's version ceiling with what happens past it.
- `CLAUDE.md` — `src/qr/` in the module list.

## Open questions

None blocking. One left to implementation: the rendered module size in CSS pixels. Too small
does not scan across a table; too large pushes the link text off a laptop screen. The right
number is whatever scans from about arm's length on a mid-range phone, decided against a real
render rather than in advance.

**Correction — this was answered, but not the way this section asked for.** `_members.scss` sets
`.claim-qr svg { width: 16rem; max-width: 100% }`, chosen by reasoning about modules per pixel (a
49-module-wide version-6 symbol at 16rem is a little over 5 CSS px per module; unstyled, the SVG
carries a `viewBox` and no `width`/`height`, so it falls back to the browser's 300x150 replaced-element
box and letterboxes down to about 3px per module). **No mid-range phone has scanned a real
render.** It is a defensible default, not the validated one this question asked for, and it stays
open in that sense. The e2e round-trip does decode a real browser render of the shipped markup at
that size, which is evidence about the symbol and the rasterisation but says nothing about a
camera across a table.

## Risks

| Risk | Mitigation |
|---|---|
| An encoder bug produces a code that scans into a wrong URL | The e2e decoder round-trip is the gate; known-answer vectors catch stage-level errors first. |
| A future change adds a QR to an email | Recorded as a decision here and in `docs/known-issues.md`, with the reason. |
| The version ceiling is hit by a longer host | Returns an error, which is loud. Versions 1–10 reach 213 bytes against a 100-byte current need. |
| Writing an encoder is more work than it looks | Real. Scope is deliberately one mode, one EC level, ten versions — and it is the reason this is its own sub-project rather than a change bolted onto an existing one. |
