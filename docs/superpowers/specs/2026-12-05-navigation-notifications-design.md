# Navigation and notifications (group 3 of the 2026-12-03 list)

Approved in conversation 2026-12-05. This is the third of five groups from the partner's list. Groups 1 (quick fixes) and 2 (confirmations as popups) are merged.

## Why

The partner's notes:

- **The inbox is hard to reach.** "Even on a full desktop screen, the 'Inbox' link is off the side and needs scrolling to see properly. This hides its numerical counter." The partner suggested a dedicated mail icon next to the bell, with the Inbox link kept in the admin bar.
- **New messages are hard to spot.** "New" is a bold word inline with the subject, which is hard to tell apart in the dark theme. The partner asked for a tinted row, a clearer separation, and "New" possibly folded into the Status column.
- **Notifications are not only about tasks.** "I think the dedicated Notifications page should be moved out of Tasks; I have plans for it to be used beyond just tasks in the future." The bell's "View all notifications" link the partner also asked for already exists (sub-project, notifications one at a time).

The user added one rule, on 2026-12-05:

- **No contact, no mail icon.** The site will launch without a contact form, and the team is not sure it ever will use one. So when no published page has a contact form and there are no contact messages at all, no mail icon is shown, and the inbox page explains that contact has not been set up yet. The Inbox tab stays in the admin bar.

## Goals

- **The admin bar has six top tabs and never scrolls sideways on a desktop.** Content is a group with its own second row.
- **A mail icon beside the bell, for contact messages only.** The bell is for notifications only.
- **The mail icon appears only when contact is in use.**
- **New messages stand out in both themes.**
- **Notifications live at `/notifications`.**

## Non-goals

- Notifications other than task ones and the existing attendance notice. This group moves the page, but adds no new kinds.
- Any change to what "handled" means, to the read marks, or to the contact digest mail.
- A drop-down menu in the admin bar.
- Any change to who may open which admin screen.

## Anti-goals

- **Something counted twice.** A new contact message raises the mail icon's count and never the bell's.
- **A second copy of the bell.** The panel, its closing, its focus and its count rules exist once, shared by both icons.
- **An icon nobody can use.** No mail icon for someone who cannot open the inbox, and none while contact is not set up.
- **A tab bar that hides where you are.** Inside Content, the current tab is always visible without opening anything.
- **Breaking old links.** `/tasks/notifications` keeps working for bookmarks and open tabs.

## Constraints

- **Wt 4.15 cannot create `<dialog>`, `<details>` or `<del>` in an Ajax update** (CLAUDE.md).
- **No `Wt::JSlot`.**
- **Buttons and icons:**
  - Buttons go through `ui::add_button` and the button families.
  - Icon-only controls go through `icons.hpp`. The mail icon is `ui::icon::mail` (Lucide `mail`, already in the catalogue).
- **Text and links:**
  - Text goes through `ui_text`, in American spelling.
  - Own-site links go through `ui::page_link`.
  - A link that changes only what is below it (the tab rows) goes through `ui::in_session`.
- **A press outside a panel closes it through `ui::outside_press`,** with its own `window_key`.
- **The re-check at a press:** `ui::actor_check`, with nothing app-level after a "signed out" return.
- **Colors:** every new color is a role with a contrast pair in both palettes, and `contrast_css` checks it.
- **Tests:**
  - Every new visible state goes into `e2e/specs/a11y-states.spec.ts` and is scanned in both palettes.
  - Every new signed-in route goes into `no-sideways-scroll.spec.ts`.
- **Reserved paths:** `/notifications` is a new path dispatched before page lookup, so `notifications` joins `paths::claimed_prefixes`, which goes to sixteen entries. It must also be checked against existing page slugs at seed time, as the others are.

## Approaches

The main choice was how the mail icon relates to the bell.

- **One shared header-panel widget (chosen).** The bell's parts become one reusable piece, and the bell and the mail icon each supply their own rows. The parts are:
  - the icon button with its count;
  - the panel that opens under it;
  - closing on an outside press or Escape;
  - the visually-hidden name and the tooltip;
  - the re-check at a press;
  - the refresh.

  This is one copy of the focus, close and count rules. It costs a careful refactor of the bell, which its existing tests guard.
- **A separate mail widget beside the bell.** Rejected: it copies the panel, close and focus logic, the drift CLAUDE.md's shared-utilities section exists to prevent.
- **The bell grows a second button.** Rejected: one widget would mix tasks and contact again, the opposite of the split.

For the admin bar, a drop-down "Content ▾" menu was considered and rejected. It hides which page you are on, costs a click per move, and needs scripts or a `<details>` that cannot be rebuilt in an update. The second row is the pattern the Tasks area already uses.

## Decided

### The admin bar: six tabs and a Content row

- **The top row** is Overview · Content · Accounts · Terminals · History · Inbox.
  - The Inbox tab keeps its count badge and its accessible name ("Inbox N unhandled", plain "Inbox" at zero), as today.
- **Content** groups seven screens: Pages · Robots · Sponsors · Events · Photos · Media · People. Inside any of them, a second row shows those tabs, with the current one marked.
  - Pressing Content goes to Pages.
  - The Content tab is marked current on every screen in the group, including each item's editor, its previews and the Media sub-screens. Today's tab-marking rules decide which content tab is current.
- **Who sees what** is unchanged and still decided by `admin::access_of` / `may_open`, extended with each tab's group so that both rows are drawn from one table.
  - A person sees a top tab only when they may open at least one screen under it.
  - They see a content tab only when they may open it.
  - Content leads to the first content tab they may open, which is Pages for a coach or a drafter, and Photos for someone who may only upload photos.
- **Phone:** each row is one line that scrolls sideways inside its own named region, as the bar does today (`ui::add_scroll_region`).
- **Without JavaScript:** every tab is a page link, as today.

### The mail icon

**Who and when.**
- It sits immediately beside the bell, in the same header, and only for a session holding `administer_site`, the capability that opens the inbox.
- It is shown only when contact is in use:
  - at least one page that is live on the site (not a draft, not Not on site) has a section of type `contact_form`; or
  - at least one contact message exists, handled or not, read or not.
- The check is made fresh on every page view and every refresh of the header, so publishing a contact page makes the icon appear on the next view, and unpublishing it with no messages makes it go.

**Its count** is the viewer's own new messages, the same per-person "New" the inbox shows that person (contact read marks, contact migration version 2).
- It is not the unhandled count; the inbox's Handled / Unhandled view covers that.
- At zero there is no number: the icon alone, named "Contact messages".
- With a count, the name is "Contact messages: N new", and the tooltip says the same.

**Its panel** opens on a press, like the bell's:
- the heading "Contact messages";
- the viewer's newest few new messages, each with sender, subject and when it was received, and each opening that message in the inbox;
- "View inbox" last, always present, going to `/admin/inbox`.
- With none new, it says "No new messages." and still ends with "View inbox".

It closes on an outside press, Escape or its own button, and focus returns to the icon. It refreshes when the bell refreshes.

### The bell

- It loses its "Contact messages" group. Its count and its panel hold task notifications and the attendance forgotten-sign-out notice only.
- Its accessible name stops mentioning contact messages.
- Who sees the bell is unchanged.

### The inbox when contact is not set up

When the mail icon's condition is false (no live page with a contact form and no messages), `/admin/inbox` shows one explanation in place of the empty list.

> Contact isn't set up yet. Visitors can't send messages because no page on the site has a contact form. Add a contact form section to a page and publish it, and messages will appear here.

"Add a contact form section to a page" links to Content › Pages.

The Handled / Unhandled toggle is not shown in this state. The Inbox tab stays in the admin bar.

### New messages in the inbox list

- **Tinted rows:** an unhandled row the viewer has not opened gets a tinted background (a new color role, `inbox-new`, with contrast pairs for its text and its tags in both palettes) and its subject in bold.
- **"New" in the Status column:** "New" leaves the subject cell and becomes a tag in the Status column, before the Handled / Unhandled tag. It is still a word, never a dot, so a screen reader reads it. The subject cell holds only the subject.
- **Handled rows** are never New, read or not: a handled message is muted and never tinted. New means unhandled and not yet opened by the viewer, as before (the user's decision, 2026-12-05, overriding an earlier draft that tinted handled rows too).

```
 Status              From        Subject
▓ New  Unhandled  ▓  Jane Doe    Sponsorship question     ▓  ← tinted, bold subject
  Unhandled          Sam Lee     Visiting a meeting
  Handled            Ana Ruiz    Robot demo request          ← muted
```

### Notifications at `/notifications`

- **The page** is `/notifications`; older pages without JavaScript are `/notifications/before/<id>`.
  - It is the same page as today: the rows grouped by task, Mark read / Mark unread, Mark all as read, Show read notifications, Show older notifications.
  - It is open to the same people as today (`use_task_board`), and is the ordinary 404 for anyone else.
- **The old addresses** `/tasks/notifications` and `/tasks/notifications/before/<id>` lead to the new ones, for bookmarks and open tabs.
  - A document request gets a permanent redirect (301).
  - **Built as 302, decided 2026-12-05:** Wt 4.15 hard-codes 302 for session redirects, so the old address answers 302, not 301 (see `docs/known-issues.md`).
  - An Ajax tab that reaches the old internal path is sent to the new one by the app's routing.
  - This is done in the app's routing, never as a resource mounted under `/tasks/`. A mounted resource would stop Wt's httpd handing a bare `/tasks` to the app, the trap CLAUDE.md records for `/attendance`.
- **The bell's "View all notifications"** links to `/notifications`. The task digest mail is unchanged: it links to tasks and `/tasks`, never to the notifications page (builder check; my call).
- **The Tasks links row** drops its Notifications entry and becomes Board · Timeline · Archive · Settings (each as permitted today).
  - The "(N unread)" count lives only on the bell.
  - The notifications page has no Tasks row; it is a page of its own, titled "Notifications".

## Left to the builder

- The shared widget's name, file and interface, and how the bell's existing ids and tests carry over. The bell's ids stay as they are; the mail icon gets its own (`mail-*` by the bell's pattern).
- How "a live page has a contact form" is queried, provided it reads only live content and stays cheap enough to run on every header refresh.
- How many messages the mail panel lists. The bell's "newest few" rule is the default.
- The exact tint and its contrast pairs, within the rules above.
- Whether the redirect from `/tasks/notifications` is a mounted resource or handled in the app's routing, provided a no-JavaScript request gets a real 301. **Amended 2026-12-05: it answers 302**, because Wt 4.15 hard-codes 302 for session redirects (see `docs/known-issues.md`).
