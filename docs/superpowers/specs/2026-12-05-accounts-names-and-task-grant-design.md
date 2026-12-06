# Display names and the task grant (group 4 of the 2026-12-03 list)

Approved in conversation 2026-12-05. This is the fourth of five groups from the partner's list. Groups 1–3 are merged.

## Why

The partner's notes:

- "How does one change one's display name? I can't seem to find an option… A coach or admin should also be able to change it (logged, of course), in the event a student changes theirs to something inappropriate."
- "Do we currently have a Team Captain role? If not, we should. I'd like to be able to allow a Team Captain the ability to create and archive tasks."

In conversation the user decided four things:

- Changing your own name is a per-person permission, on by default, so a coach can stop someone who abuses it.
- The coach's override and that permission are separate controls.
- Team Captain is not a role or a title. It is a permission, "Allow creating, assigning and archiving tasks", that can be given to a student or a mentor. A team captain, a build captain or an assistant captain can each hold it without a new role.
- Name uniqueness is enforced by the database. The site is not yet deployed, so there are no existing names to work around.

## Goals

- **Change your own name.** Anyone holding the name permission can change their display name from My account.
- **Coach override.** A `manage_users` holder can set anyone's display name from Manage, whether or not that person holds the permission.
- **A name history.** Every name change is recorded (old name, new name, who changed it, whose it is, when) and listed in that person's Manage popup.
- **Name rules** that keep mentions safe now that people choose their own names.
- **The task grant.** "Allow creating, assigning and archiving tasks" is given in Manage to a student or a mentor, and lets them create, archive and unarchive tasks.

## Non-goals

- Changing usernames. They stay as they are.
- Lookalike-character detection, such as a Cyrillic "а" posing as a Latin "a". The rules fold case for ASCII letters only. A coach can rename someone and switch off their name permission.
- Any other task power for the grant holder: deleting tasks, board settings, task types and attachment takedowns stay with `manage_tasks`.
- A title or badge for the task grant anywhere on the site.

## Anti-goals

- **Two accounts a mention cannot tell apart.** No two display names may be equal once both are normalized.
- **A rename that rewrites history.** Mentions are resolved when written and stored by account id (`tasks/mentions.hpp`), so a rename changes no past mention. The history keeps the old name.
- **A silent override.** Every change made by someone other than the account's owner is in the history with the actor's name.
- **A permission that leaks past a role change.** The task grant is cleared when the account becomes anything other than student or mentor, as the drafting grants are.

## Constraints

- **The `auth` domain is at migration version 6.** The changes below are version 7, and each column is guarded on `pragma_table_info`. The new table is guarded on `sqlite_master`, as CLAUDE.md requires.
- **Grants live outside `capabilities_for()`.** Both permissions are per-person grants OR-ed into the session, never returned by `capabilities_for()`, following `edit_attendance`, `upload_photos` and `draft_content` (role.hpp and `user_db`).
- **Existing helpers:**
  - Text goes through `ui_text`, in American spelling.
  - Buttons go through `ui::add_button`.
  - Checkboxes are `ui::form_checkbox`.
  - "Are you sure?" questions are `ui::confirm_popup`.
  - Saves follow `dirty_form.hpp`.
  - Re-checks at a press go through `ui::actor_check`.
- **Without JavaScript,** every form works, as My account's cards and Manage's no-JS pages do today.
- **Tests:**
  - Every new visible state is an entry in `a11y-states`, scanned in both palettes.
  - Every new signed-in route is added to `no-sideways-scroll`.

## Approaches

**Name history.**
- **Chosen: a dedicated table** (`display_name_change`: subject, actor, old name, new name, when). It holds exactly what is needed and is easy to list.
- **Rejected: a free-text detail column on `auth_event`.** It would be reusable, but every reader would have to parse it, and nothing checks its shape.

**Uniqueness.**
- **Chosen: a unique index** on a stored normalized key. It is the strongest guarantee, and two people racing for one name cannot both win.
- **Rejected: a check in the saving transaction.** It was only worth having to tolerate names that already clash, and there are none to tolerate (not yet deployed).
- **The migration fails loudly** if a database already holds two accounts whose names normalize to the same key. It names the accounts and the key. It never silently renames anyone.
- **Other existing names:** the migration stores each name normalized (whitespace tidied) with its key. A name that is still refused after normalizing (empty, containing `@`, too long, or with a refused character) also fails the migration loudly, naming the account (builder check; my call).

## Decided

### The name rules

One pure function, `auth::normalize_display_name(text)`, defines a name, and one, `auth::display_name_refusal(normalized)`, says what is wrong with it. Every path that sets a display name goes through both: self-service, the coach's override, account creation, `--create-admin` and the seed. Claiming an account offers a choice of name (below).

- **Normalizing:**
  - Leading and trailing whitespace is removed.
  - Every inner run of whitespace becomes one space.
  - The result is what is stored and shown.
- **Refused:**
  - an empty name;
  - one containing `@`;
  - one longer than 40 characters (counted in code points after normalizing);
  - one containing a control character (Unicode Cc) or an invisible format character (Unicode Cf: zero-width spaces and joiners, soft hyphen, bidirectional controls), from our own small table, since there is no ICU. Otherwise two names could look identical and differ only by something nobody can see (builder check; my call).
- **Not normalized:** Unicode composition (NFC). A composed and a decomposed "Zoë" are different keys, an accepted gap like the lookalikes (builder check; my call).
- **The key:** the normalized name with ASCII letters folded to lower case. It is stored as `auth_user.display_name_key`, with a unique index, and two names are the same exactly when their keys are equal.
- **Refusal wording:** a name equal to another account's is refused with "That name is already in use. Choose another." It never says whose name it is.

### Changing your own name

- **Where:** My account's "Signing in" card shows the display name with "Change name…".
  - With JavaScript, a popup with one field ("Display name"), the rules' hint ("Up to 40 characters. No @."), Save and Cancel.
  - Without JavaScript, a page of its own, `/account/name`, the way `/account/password` is (`account` is already a claimed prefix).
- **Saving** re-checks the sign-in and the permission at the press, then applies the rules.
  - A refusal keeps what was typed and says why.
  - A success updates the header's name, My account's header card and the badge initials, and records a history row with the actor being the account itself.
- **Without the permission,** the card shows the name with "Your name can be changed by a coach." and no button. The page answers the same sentence and no form.

### Choosing a name when claiming an account

The user's decision: the claim page (`/claim/<token>`) offers the person a choice of display name. It is optional.

- **Holding the name permission** (the default): below the password fields, a "Display name" field is pre-filled with the account's current name, with the rules' hint. Left as it is, or blanked, the name is kept. Changed, it is normalized and checked by the same rules.
- **Not holding the permission:** no field. The page says "Your name on the site: <name>." so the person still sees what they will be called.
- **One step:** the new name is applied in the same step as the password.
  - A refused name refuses the whole claim with the name's sentence, keeping the token unspent and what was typed (the password fields excepted, as today).
  - A name equal to another account's gets "That name is already in use. Choose another."
- **The history:** a changed name records a history row with the account as its own actor.
- **Without JavaScript:** it works the same, since the claim page is already a plain form.
- **Tests:** a new a11y state for the claim page with the name field, and one for the page without the permission.

### The coach's override

- **Where:** Manage (a `manage_users` holder's popup in `/admin/accounts`) gets a "Display name" row in its grid, with its current value and "Change…".
  - It opens the same one-field form, as a question stacked over Manage, or in place without JavaScript.
  - It works whether or not the person holds the name permission.
- **Not your own account:** a coach changing their own name uses My account. Manage's row for one's own account shows no "Change…", the way a claim link is never offered for one's own.
- **The history row** records the coach as actor.

### The two permissions

They sit in Manage's Permissions block (Yes / No, with Allow / Remove buttons), alongside the drafting grants:

- **"Allow changing their own name"** (`auth_user.name_self_service`, default 1).
  - Every account holds it on creation, and the migration sets it to 1 for every existing row.
  - It can be removed from and given back to any account except one's own.
  - It is held in the session as the grant `change_own_name`.
- **"Allow creating, assigning and archiving tasks"** (`auth_user.task_creator`, default 0).
  - It may be held by a student or a mentor only (`auth::may_hold_task_grant`).
  - A role change to anything else clears it.
  - It is held in the session as the grant `create_tasks`.
  - `tasks::permissions_for` sets `create_tasks`, `archive_tasks`, `reassign` and `edit_details` for a holder, on any task. The board settings' toggles never subtract these, as they never subtract from a coach. The user chose this over a creator-only rule, because a captain needs to hand out the tasks they create.

  The grant holder therefore:
  - sees "+ New task" and "+ Add to <column>";
  - can assign anyone to a task, in the New task popup and on the task page;
  - can edit any task's details;
  - can archive a task from the task page and the quick look;
  - can unarchive a task from its own page, reached from `/tasks/archive`. That screen stays a read-only list and gains no write controls (builder check; my call);
  - reaches `/tasks/new` without JavaScript.

  Everything else a `manage_tasks` holder alone may do stays theirs.
- **Granting and removing are recorded** in the account event log (`auth_event`), as the existing grants are: `name_permission_removed` / `name_permission_given`, `task_grant_given` / `task_grant_removed`.

### The name history

- **Where it shows:** Manage shows "Name history" under the grid, newest first. Each row reads “Sam” → “Samwise”, by Coach Rivera, Dec 5, 3:12 pm (or "by themselves"), each name quoted in its own `<strong dir="auto">` so a name cannot pass for a history line.
  - A removed actor is named `auth::removed_member_name`.
  - The date goes through `display::`.
  - With no rows it says "No changes."
- **Who sees it:** only a `manage_users` holder. The person themselves does not see a history.
- **When it goes:** rows are deleted with the account, as other per-account rows are.

### Mentions

`tasks/mentions.hpp`'s note that its two hazards are "bounded by display names being set by a manage_users holder and not self-chosen" is rewritten:

- the bound is now the name rules (no `@`, unique keys);
- the superstring hazard ("Alex Smith" vs "Alex Smithers") remains as before, resolved by the longest match;
- `tests/test_mentions.cpp` keeps passing unchanged.

## Left to the builder

- Where `normalize_display_name` and `display_name_refusal` live (`src/auth/`), and their exact signatures.
- How the history's actor and subject are joined for display.
- Whether "Change name…" and Manage's "Change…" share one form widget. They should, to avoid a second copy.
- The ids, following the existing patterns (`#change-name`, `#manage-name`, `#name-history`).
