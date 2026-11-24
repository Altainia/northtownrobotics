# Member UX fixes — design (short)

Seven findings from a hands-on test drive of the Docker build, 2026-11-23. A small change set
plus one new shared utility (the icon system): no new data, no migrations, no new routes.

## Intent

Make the signed-in experience feel finished: member tools reachable without typing URLs,
the notification bell present the moment you sign in, and the password and sign-in
controls behaving the way people expect from other sites. All of it must keep the project's
existing guarantees: zero-exclusion axe sweeps, the compiled-CSS contrast gate, and the
no-JavaScript sign-in path.

## The seven changes

1. **Coach email overflow** (`/frc` staff cards). The visible address becomes an envelope
   icon: still the same `mailto:` link, now with no visible text, so nothing can overflow
   the card. Its accessible name is "Email <name>", and its tooltip shows the address on
   hover and keyboard focus. Copying stays possible: right-click or long-press on a
   `mailto:` link offers "Copy email address" in every major browser. Considered and set
   aside: keeping the wrapped address beside the icon (copyable, but long addresses still
   take two lines), and an icon that copies on click (breaks the expectation that a mail
   link opens mail).

2. **Password toggle becomes an eye icon inside the field.** `add_password_field`'s button
   becomes an inline-SVG eye (an eye with a slash while the password is shown), positioned
   inside the right edge of the input; the input gets right padding so text never runs under
   it. It keeps everything that matters today: a real `<button type="button">`,
   `aria-controls`, an accessible name that says the action ("Show password" / "Hide
   password", now via a visually-hidden label because there is no visible text), and
   rendering only once JavaScript is running.

3. **Focus starts in Username** on the signed-out `/members` page. `setFocus()` on
   `#signin-username` when the form is built. Only there — not on the claim page, which
   leads with an explanation the visitor should read first.

4. **The notification bell appears at sign-in, and becomes an icon.** Today the badge
   widget is created only when the page first loads with an existing session, so signing
   in mid-visit never creates one. The header gets a member area that exists for everyone
   (empty when signed out); `on_signed_in` fills it and `forget_session` empties it. The
   badge's text button becomes a bell icon, with the unread count as a small numeral beside
   it. The accessible name stays the full sentence it is today ("Notifications, 3 unread" /
   "Notifications, no unread notifications") — e2e pins that wording.

5. **Member links in the header, set apart from the public menu (approach B).** The member
   area holds "Tasks" (when the session can use the task board) and "Admin" (when it holds
   any admin capability), then the bell. It is visually distinct: a lighter tinted panel
   behind it, plus a vertical divider on its leading edge, so it never reads as part of the
   public menu even when the header gets tight. It sits outside the collapsible main menu,
   so on narrow screens it stays visible next to the Menu button rather than disappearing
   into it. It is a separate `<nav aria-label="Member">` landmark, distinct from "Main".

6. **"No address" → "No email address"** in the accounts list
   (`user_admin_widget.cpp`), and "No address on this account." → "No email address on this
   account." on the account panel (`members_section.cpp`), so the two say the same thing.

7. **The notifications panel closes on an outside click** as well as on Escape. A small
   script listens for clicks outside the panel and its toggle while it is open, and tells
   the server to close it (the server owns the open/closed state today, so it must hear
   about it). Focus is not moved on an outside click — the person clicked somewhere else on
   purpose — whereas Escape keeps returning focus to the bell, as it does now.

## The icon system (built first; items 1, 2 and 4 use it)

More icons are expected later, so the four this design needs go through one shared
utility rather than being hand-placed, in the same spirit as the CLAUDE.md shared headers:
a rule with several implementations is a rule already drifting.

- **`src/widgets/icons.hpp`** — a named catalogue (`icon::envelope`, `icon::eye`,
  `icon::eye_off`, `icon::bell`), each entry the icon's SVG drawing. Adding an icon is
  adding one entry. Drawings come from one open set, **Lucide** (ISC license), so they share
  a stroke style; its license and source are recorded beside the catalogue.
- **`ui::add_icon(parent, icon)`** — a decorative icon: `aria-hidden="true"`,
  `focusable="false"`, `currentColor`, sized by CSS. Never the only carrier of meaning.
- **`ui::add_icon_button(parent, icon, label)`** — a real `<button type="button">` holding
  the icon plus a visually-hidden `label` as its accessible name, and the CSS tooltip
  showing `label`. An icon-only control without a name cannot be built through it — the
  same move as `ui::add_table` requiring a caption. An icon *link* (item 1) gets the
  equivalent `ui::add_icon_link(parent, link, icon, label, tooltip)`, since the envelope's
  tooltip shows the address while its name says "Email <name>".
- **`resources/scss/_icons.scss`** — icon sizing, the icon button, and the tooltip, in one
  place, so the contrast gate checks the tooltip's colours once.
- **Rendering path, verified before anything builds on it.** Icons are emitted as markup
  through `WText` in **XHTML** mode — Wt's filtered format, the same path the claim QR
  uses — never `UnsafeXHTML`. The QR proves the filter keeps `<svg>`, `viewBox`, `role` and
  `aria-label`, but icons also use `<path d>`, `<circle>`, `stroke`, `stroke-width`,
  `stroke-linecap`, `stroke-linejoin` and `fill="none"`. The first step is a unit test
  that every catalogue entry survives the filter unchanged in meaning. If the filter strips
  any of those, the builder finds a route that still needs no unsafe format (for example,
  constructing the SVG as widgets) and records why.
- **Not used:** an icon font (poor accessibility, hard to colour), an external SVG sprite
  (a new static prefix in the docroot allow-list and `paths::claimed_prefixes`), and any
  JavaScript icon library (pages must work without scripts).

## Tooltips (1, 2 and 4's icons)

Icon-only buttons get a small CSS tooltip naming the action, shown on hover **and** on
keyboard focus, dismissable with Escape, and not covering the control itself (WCAG 1.4.13).
A plain `title` attribute is not used: it never appears for keyboard users and is announced
twice by some screen readers alongside the accessible name.

## Approaches considered (for item 5)

- **A. Append Tasks/Admin to the main menu.** Most discoverable, but mixes private links
  into the public navigation.
- **B. A separate member area in the header, beside the bell.** Chosen. Keeps public and
  member navigation apart; the divider and tinted background (the partner's addition) keep
  them distinct at any width.
- **C. Links only on the signed-in `/members` page.** Simplest, but needs a trip to Members
  first.

## Constraints and calls left to the builder

- Colours for the member panel and tooltip come from the existing `variables` palette and
  must pass the compiled-CSS contrast gate (`ctest`); the exact tint is the builder's call.
- Icons go through the icon system above; none is placed by hand.
- Every new state that appears only after an interaction gets an `a11y-states.spec.ts`
  entry: the open tooltip, the member area signed in, the shown-password icon state.
- "Admin" appears for any session holding a capability that opens an `/admin` screen; the
  exact capability check is the one `/admin`'s own dispatch already uses.

## Non-goals

No redesign of the main menu; no icon set beyond the four icons needed (envelope, eye,
eye-slash, bell); no change to who can see `/tasks` or `/admin`.
