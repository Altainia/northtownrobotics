# Task attachment review and takedown — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A coach can see every file attached to the task board on one screen — with its alt text, its task, and who uploaded it — and remove any of them when asked.

**Architecture:** One new board-wide query, one new permission, a relaxation of `delete_attachment`'s archived-task refusal, and a review screen at `/admin/media/tasks` dispatched exactly the way `/admin/media/people` already is. The removal reason rides the existing `task_field_change` table, so nothing here needs a schema change or a migration.

**Tech Stack:** C++23, Wt 4.13.1, `Wt::Dbo`, Catch2 3, CTest, Playwright + axe-core.

**Spec:** `docs/superpowers/specs/2026-08-26-task-attachment-review-design.md`

## Global Constraints

- **Archived tasks are included in the listing, deliberately** — that is where old photographs accumulate and exactly what a takedown request reaches for.
- **Removal deletes the row AND unlinks the file.** A takedown that leaves the bytes served at `/attachment/<id>.<kind>` is not a takedown.
- **Account removal must NOT delete attachments.** The uploader is not the subject; `resolve_name`'s "a removed member" already handles the byline. Nothing in this plan touches account removal.
- **`comment_thread` gains no Remove control.** Removal lives only on the review page.
- **Alt text is optional on task attachments.** The page renders images that have none, and must stay axe-clean doing it — `alt=""` plus a filename `<figcaption>`, exactly as `comment_thread` already does.
- **No schema change, no migration.** The reason uses `task_field_change`'s existing free-text columns.
- Project rule (CLAUDE.md): a test is not trusted until the code it covers has been broken and the test observed to fail. After restoring a mutated file, **`touch` it before rebuilding**.

### A decision this plan makes against the spec

The spec says the actor check must be **"enforced in the store, not only the widget"**, reasoning that a widget-only check is one refactor from being bypassed.

The codebase disagrees, and it wins. `src/tasks/task_db.hpp` contains **no reference to `auth::capability` at all**. Permission for this module lives in `tasks::permissions` (`src/tasks/permissions.hpp`) — a struct of named bools combining capabilities and board settings — computed once and consumed by widgets. Making `task_db` the first place in the module to import capability knowledge would break a separation the whole module is built on, for one method.

**This plan resolves it as:** a new `take_down_attachments` permission in the established place, gating the widget; plus an explicit `allow_archived` parameter on the store call, so the archived-task refusal is lifted **deliberately per call** rather than deleted for everyone. The store still refuses by default; only a caller that names the exception gets it.

Cost if wrong: the check is one layer higher than the spec wanted. Mitigated by the archived relaxation being opt-in at the store, which is the part that actually protects archived tasks.

---

## File Structure

| File | Responsibility |
|---|---|
| `src/tasks/task.hpp` | `attachment_review_entry` — one row of the review list, task title and archived flag joined. |
| `src/tasks/task_db.hpp/.cpp` | `all_attachments()`; `remove_attachment()` with the reason and the `allow_archived` opt-in. |
| `src/tasks/permissions.hpp/.cpp` | `take_down_attachments`. |
| `src/admin/attachment_review.{hpp,cpp}` | **Create.** The `/admin/media/tasks` screen. |
| `src/admin/admin_shell.cpp` | One exact-match dispatch line, beside `/admin/media/people`'s. |
| `src/admin/media_editor.cpp` | A link to the new screen, beside the existing one to `/media/people`. |
| `src/tasks/task_editor.cpp` | `field_label()` entries so the timeline reads well. |
| `tests/test_attachment_review.cpp` | **Create.** The screen's tests. |
| `e2e/specs/admin.spec.ts` | Axe with an attachment on screen. |

---

### Task 1: `all_attachments()` — the board-wide query

**Files:**
- Modify: `src/tasks/task.hpp` (beside `attachment_entry`, ~line 559)
- Modify: `src/tasks/task_db.hpp` (the Part B attachments block, ~line 292), `src/tasks/task_db_collab.cpp` (beside `attachments_for`)
- Test: the file holding the existing `attachments_for` tests — check `tests/test_comment_thread.cpp` first

**Interfaces:**
- Produces:
  ```cpp
  struct tasks::attachment_review_entry {
      long long     id{0};
      long long     task_id{0};
      std::string   task_title;
      bool          task_archived{false};
      long long     uploader_id{0};
      std::string   display_name;
      long long     byte_size{0};
      std::string   kind;
      std::string   alt_text;      // may be empty, by design
      Wt::WDateTime created_at;
      bool is_image() const { return kind == "jpeg" || kind == "png"; }
  };
  std::vector<attachment_review_entry> task_db::all_attachments();
  ```

**No `stored_name`.** The page builds its URL as `/attachment/<id>.<kind>`, the same formula `attachment_resource::stored_name_for` and `add_attachment`'s comment both name. Carrying a fourth copy of it would be a fourth place to get it wrong.

- [ ] **Step 1: Read the neighbours**

Read `attachments_for` in `src/tasks/task_db_collab.cpp` and `digest_candidates` in the same file. Match their transaction idiom exactly — opened, committed, no path returning with one open.

Note `attachments_for` is documented as **oldest first, matching `comments_for`**. This one is **newest first**, because a review screen wants the most recent uploads at the top. Say so in the header comment, since the two orders differing is otherwise a surprise.

- [ ] **Step 2: Write the failing tests**

```cpp
TEST_CASE("an empty board has no attachments to review", "[attachment_review]")
{
	CHECK(db.all_attachments().empty());
}

TEST_CASE("every attachment on the board is listed, newest first", "[attachment_review]")
{
	// Deliberately the opposite order from attachments_for, which is
	// oldest-first to match a comment thread's reading order. A review
	// screen wants what arrived most recently at the top.
	const auto first  = attach_to(task_a, "old.jpg");
	const auto second = attach_to(task_b, "new.jpg");

	const auto all = db.all_attachments();
	REQUIRE(all.size() == 2);
	CHECK(all[0].id == second);
	CHECK(all[1].id == first);
}

TEST_CASE("an attachment carries its task's title", "[attachment_review]")
{
	// The whole point of the screen: a reviewer must be able to tell which
	// task a photograph belongs to without opening it.
	attach_to(task_a, "photo.jpg");
	const auto all = db.all_attachments();
	REQUIRE(all.size() == 1);
	CHECK(all[0].task_id == task_a);
	CHECK(all[0].task_title == "Rebuild the intake");
}

TEST_CASE("attachments on ARCHIVED tasks are listed too", "[attachment_review]")
{
	// The single most important row in this test file. Archived tasks are
	// where old photographs accumulate, and a takedown request reaches for
	// exactly those. A review screen that hid them would be useless for its
	// own purpose.
	attach_to(task_a, "photo.jpg");
	REQUIRE(db.archive_task(task_a, /*expected_version=*/0, coach_id, "").has_value());

	const auto all = db.all_attachments();
	REQUIRE(all.size() == 1);
	CHECK(all[0].task_archived);
}

TEST_CASE("the archived flag distinguishes the two", "[attachment_review]")
{
	// Without this, a flag hardcoded to true or false passes the test above.
	attach_to(task_a, "archived.jpg");
	attach_to(task_b, "live.jpg");
	REQUIRE(db.archive_task(task_a, /*expected_version=*/0, coach_id, "").has_value());

	int archived = 0;
	int live     = 0;
	for(const auto& a: db.all_attachments())
	{
		a.task_archived ? ++archived : ++live;
	}
	CHECK(archived == 1);
	CHECK(live == 1);
}

TEST_CASE("alt text and filename come back verbatim", "[attachment_review]")
{
	// Both are person-identifying text a reviewer is reading the screen to
	// find. Silently trimming or normalising either would hide the thing
	// they are looking for.
	attach_to_with_alt(task_a, "ada at competition.jpg", "Ada testing the intake");
	const auto all = db.all_attachments();
	REQUIRE(all.size() == 1);
	CHECK(all[0].display_name == "ada at competition.jpg");
	CHECK(all[0].alt_text == "Ada testing the intake");
}

TEST_CASE("an attachment with no alt text comes back with none", "[attachment_review]")
{
	// Allowed here, unlike the media manifest. The page has to render it.
	attach_to_with_alt(task_a, "photo.jpg", "");
	REQUIRE(db.all_attachments().size() == 1);
	CHECK(db.all_attachments()[0].alt_text.empty());
}
```

Helper names (`attach_to`, `attach_to_with_alt`, `task_a`, `coach_id`) are indicative — **use the existing file's own fixture**, and extend it rather than weakening an assertion if something is missing. Check `archive_task`'s real signature before using it; the arguments above are from memory of `task_db.hpp` and may differ.

- [ ] **Step 3: Run and watch them fail**

```
cmake --build build -j8 && ctest --test-dir build -R attachment_review
```
Expected: compile failure, `all_attachments` is not a member.

- [ ] **Step 4: Declare the entry and the method**

`attachment_review_entry` goes in `src/tasks/task.hpp` beside `attachment_entry` — that file already holds every plain entry struct this class returns.

In `src/tasks/task_db.hpp`, beside `attachments_for`:

```cpp
		// Every attachment on the board, NEWEST first — the opposite of
		// attachments_for's oldest-first, which matches a thread's reading
		// order. A review screen wants the most recent uploads at the top.
		//
		// Includes attachments on ARCHIVED tasks, deliberately: archived
		// tasks are where old photographs accumulate, and a takedown
		// request reaches for exactly those. task_archived says which, so
		// the screen can mark them without a second query.
		std::vector<attachment_review_entry> all_attachments();
```

- [ ] **Step 5: Implement it**

One transaction. Read the attachment rows newest first, then resolve each task's title and archived flag. **A join or a per-row lookup are both acceptable** — `unread_for` in this same file deliberately chooses a readable loop over a single query plan, and its comment explains why. Follow whichever you can defend, and say which in your report.

- [ ] **Step 6: Run and watch them pass**

```
cmake --build build -j8 && ctest --test-dir build
```

- [ ] **Step 7: Break the code**

Add `.where("archived = 0")` (or whatever excludes archived tasks in your implementation) to the query. Rebuild.
Expected: "attachments on ARCHIVED tasks are listed too" FAILS. That is the assertion the whole feature rests on.

Restore, **`touch src/tasks/task_db_collab.cpp`**, rebuild, confirm green.

- [ ] **Step 8: Commit**

```bash
git add src/tasks/task.hpp src/tasks/task_db.hpp src/tasks/task_db_collab.cpp tests/
git commit -m "feat(tasks): list every attachment on the board for review"
```

---

### Task 2: Removal with a reason, and the archived opt-in

**Files:**
- Modify: `src/tasks/permissions.hpp`, `src/tasks/permissions.cpp`
- Modify: `src/tasks/task_db.hpp`, `src/tasks/task_db_collab.cpp` (`delete_attachment`, ~line 402)
- Modify: `src/tasks/task_editor.cpp` (`field_label`, ~line 135)
- Test: the permissions test file, and the `delete_attachment` tests in `tests/test_comment_thread.cpp`

**Interfaces:**
- Produces:
  ```cpp
  // permissions.hpp — a new member
  bool take_down_attachments{false};   // manage_tasks holders only

  // task_db.hpp
  bool task_db::remove_attachment(long long id, long long actor_id, const std::string& reason,
                                   bool allow_archived, const std::filesystem::path& media_dir);
  ```

- [ ] **Step 1: Read what exists**

Read `delete_attachment` (`task_db_collab.cpp:402`) in full, including its comments about capturing `stored_name` before `remove()` and about the unlink being best-effort. Read `permissions.hpp` and the function that builds a `permissions` from capabilities and settings. Read `record_event_locked` and `record_changes_locked` (`task_db.cpp`, ~lines 349 and 911).

**Do not delete `delete_attachment`.** `comment_thread.cpp`'s two upload-rollback paths call it and must keep working unchanged — those run mid-upload, on a task that cannot be archived yet, with no actor decision to make. `remove_attachment` is the new, reason-carrying, archived-capable entry point; the old one stays as the rollback path it already is.

- [ ] **Step 2: Write the failing tests**

```cpp
TEST_CASE("only manage_tasks holders may take down attachments", "[permissions]")
{
	CHECK(permissions_for(coach_capabilities, settings).take_down_attachments);
	CHECK_FALSE(permissions_for(student_capabilities, settings).take_down_attachments);
}

TEST_CASE("a board setting cannot grant takedown", "[permissions]")
{
	// Every other member permission here is subject to the board's toggles.
	// This one is not: a takedown is a coach's judgement and no setting
	// makes it a student's.
	auto permissive = settings;
	permissive.allow_member_move_columns = true;
	CHECK_FALSE(permissions_for(student_capabilities, permissive).take_down_attachments);
}

TEST_CASE("removing an attachment deletes the row and the file", "[attachment_removal]")
{
	const auto id = attach_with_file(task_a, "photo.jpg");
	REQUIRE(std::filesystem::exists(media.path() / "tasks" / (std::to_string(id) + ".jpeg")));

	CHECK(db.remove_attachment(id, coach_id, "", /*allow_archived=*/false, media.path()));

	CHECK(db.all_attachments().empty());
	CHECK_FALSE(std::filesystem::exists(media.path() / "tasks" / (std::to_string(id) + ".jpeg")));
}

TEST_CASE("an archived task's attachment is refused without the opt-in", "[attachment_removal]")
{
	// The default stays what delete_attachment already does. Only a caller
	// that names the exception gets it.
	const auto id = attach_with_file(task_a, "photo.jpg");
	REQUIRE(db.archive_task(task_a, 0, coach_id, "").has_value());

	CHECK_FALSE(db.remove_attachment(id, coach_id, "", /*allow_archived=*/false, media.path()));
	CHECK(db.all_attachments().size() == 1);
}

TEST_CASE("an archived task's attachment IS removed with the opt-in", "[attachment_removal]")
{
	// The blocker this task exists to lift. A takedown request does not
	// care that a task was archived, and archived tasks are where the
	// oldest photographs live.
	const auto id = attach_with_file(task_a, "photo.jpg");
	REQUIRE(db.archive_task(task_a, 0, coach_id, "").has_value());

	CHECK(db.remove_attachment(id, coach_id, "", /*allow_archived=*/true, media.path()));
	CHECK(db.all_attachments().empty());
	CHECK_FALSE(std::filesystem::exists(media.path() / "tasks" / (std::to_string(id) + ".jpeg")));
}

TEST_CASE("a removal records an attachment_removed event on the task", "[attachment_removal]")
{
	const auto id = attach_with_file(task_a, "photo.jpg");
	REQUIRE(db.remove_attachment(id, coach_id, "", false, media.path()));

	const auto events = db.events_for(task_a);
	REQUIRE_FALSE(events.empty());
	CHECK(events.back().event_type == "attachment_removed");
	CHECK(events.back().actor_id == coach_id);
}

TEST_CASE("the filename is recorded, because the row is about to be gone",
          "[attachment_removal]")
{
	// After the removal there is nothing left naming what was taken down.
	// The timeline entry is the only record that it existed.
	const auto id = attach_with_file(task_a, "ada-at-competition.jpg");
	REQUIRE(db.remove_attachment(id, coach_id, "", false, media.path()));

	const auto changes = changes_for_last_event(db, task_a);
	REQUIRE_FALSE(changes.empty());
	CHECK(changes[0].field_name == "attachment");
	CHECK(changes[0].old_value == "ada-at-competition.jpg");
}

TEST_CASE("a reason is recorded when given", "[attachment_removal]")
{
	const auto id = attach_with_file(task_a, "photo.jpg");
	REQUIRE(db.remove_attachment(id, coach_id, "Parent asked us to remove it", false, media.path()));

	bool found = false;
	for(const auto& c: changes_for_last_event(db, task_a))
	{
		found = found || (c.field_name == "reason" && c.new_value == "Parent asked us to remove it");
	}
	CHECK(found);
}

TEST_CASE("no reason row is written when none is given", "[attachment_removal]")
{
	// An empty reason row would read as "removed for no stated reason" in
	// the timeline, which is a different claim from saying nothing.
	const auto id = attach_with_file(task_a, "photo.jpg");
	REQUIRE(db.remove_attachment(id, coach_id, "", false, media.path()));

	for(const auto& c: changes_for_last_event(db, task_a))
	{
		CHECK(c.field_name != "reason");
	}
}

TEST_CASE("removing a missing attachment reports failure and records nothing",
          "[attachment_removal]")
{
	const auto before = db.events_for(task_a).size();
	CHECK_FALSE(db.remove_attachment(999999, coach_id, "why", false, media.path()));
	CHECK(db.events_for(task_a).size() == before);
}

TEST_CASE("comment_thread's rollback path still works", "[attachment_removal]")
{
	// delete_attachment stays exactly as it was — two mid-upload rollback
	// paths depend on it, and neither has an actor decision to make.
	const auto id = attach_with_file(task_a, "photo.jpg");
	CHECK(db.delete_attachment(id, coach_id, media.path()));
}
```

`changes_for_last_event` and `events_for` are indicative — **find what the existing timeline tests use** (`task_editor`'s timeline reads them somehow; follow that) and use it. If no such helper exists, add one to the fixture.

- [ ] **Step 3: Run and watch them fail**

- [ ] **Step 4: Add the permission**

In `permissions.hpp`, beside `manage_settings`:

```cpp
		// Removing a task attachment through /admin/media/tasks. Unlike
		// every other permission here it is NOT subject to the board's
		// toggles: a takedown is a coach's judgement, and no setting makes
		// it a student's.
		bool take_down_attachments{false};
```

Set it from `manage_tasks` in the function that builds a `permissions`.

- [ ] **Step 5: Implement `remove_attachment`**

Model it on `delete_attachment`, with three differences: the archived check is `if(!allow_archived && task_is_archived_locked(...))`; the event and its field-change rows are written **inside the same transaction as the row removal**, before the commit; and the filename is captured before `remove()` for the same reason `stored_name` already is.

The unlink stays exactly as `delete_attachment` does it — after the commit, best-effort, never allowed to make a successful row removal look failed.

- [ ] **Step 6: Add the timeline labels**

In `task_editor.cpp`'s `field_label`, add `attachment` → "Attachment" and `reason` → "Reason". The function already falls through to `return field_name`, so this is polish, not a requirement — but a timeline reading "attachment: ada.jpg → " is worse than one reading "Attachment".

- [ ] **Step 7: Run and watch them pass**

- [ ] **Step 8: Break the code, twice**

1. Change `if(!allow_archived && ...)` to `if(false && ...)`. Rebuild.
   Expected: "an archived task's attachment is refused without the opt-in" FAILS — the default protection is gone.
2. Move the event write to **after** `t.commit()`. Rebuild.
   Expected: no test fails on the happy path. **That is a finding, not a pass** — it means nothing pins the atomicity. Add a test that a failed removal leaves no event, and say in your report that you did.

Restore after each, **`touch`** before rebuilding.

- [ ] **Step 9: Commit**

```bash
git add src/tasks/permissions.hpp src/tasks/permissions.cpp src/tasks/task_db.hpp \
        src/tasks/task_db_collab.cpp src/tasks/task_editor.cpp tests/
git commit -m "feat(tasks): take down an attachment, with a reason on the timeline"
```

---

### Task 3: The `/admin/media/tasks` review screen

**Files:**
- Create: `src/admin/attachment_review.hpp`, `src/admin/attachment_review.cpp`
- Modify: `src/admin/admin_shell.cpp` (~line 176, beside the `/admin/media/people` dispatch)
- Modify: `src/admin/media_editor.cpp` (~line 201, beside the existing link)
- Create: `tests/test_attachment_review.cpp`; modify `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `tasks::attachment_review_entry`, `task_db::all_attachments()` (Task 1); `task_db::remove_attachment(id, actor_id, reason, allow_archived, media_dir)` and `permissions::take_down_attachments` (Task 2).
- Produces: `std::unique_ptr<Wt::WWidget> admin::make_attachment_review(const render_context& ctx);`

- [ ] **Step 1: Read the pattern you are copying**

Read `src/admin/people_editor.{hpp,cpp}` end to end — it is the closest analogue: an `/admin/media/*` screen showing tier-2 person data with destructive actions. Read `admin_shell.cpp`'s `/admin/media/people` dispatch (~line 165–180) and its comment explaining why the check is exact rather than a prefix, and why it comes before `find_screen`.

`render_context` already carries `tasks_store`, `media_dir` and `session` — this screen needs no new plumbing.

- [ ] **Step 2: Write the failing tests**

```cpp
TEST_CASE("an empty board shows an empty state, not an empty page", "[attachment_review]")
{
	// A blank screen reads as broken. Say that there is nothing to review.
	CHECK(find_text(widget, "No files have been attached") != nullptr);
}

TEST_CASE("every attachment is listed with its alt text and its task",
          "[attachment_review]")
{
	attach_to_with_alt(task_a, "photo.jpg", "Ada testing the intake");
	auto* const view = render();
	CHECK(find_text(view, "Ada testing the intake") != nullptr);
	CHECK(find_text(view, "photo.jpg") != nullptr);
	CHECK(find_text(view, "Rebuild the intake") != nullptr);
}

TEST_CASE("an image renders as an image, from the attachment route",
          "[attachment_review]")
{
	const auto id = attach_to(task_a, "photo.jpg");
	auto* const img = find_image(render(), "attachment-thumb-" + std::to_string(id));
	REQUIRE(img != nullptr);
	CHECK(image_source(img) == "/attachment/" + std::to_string(id) + ".jpeg");
}

TEST_CASE("an image with no alt text renders alt=\"\" and a filename caption",
          "[attachment_review]")
{
	// Alt text is optional here, unlike the media manifest. This is the
	// exact shape comment_thread already uses to stay axe-clean without
	// inventing a description.
	const auto id = attach_to_with_alt(task_a, "photo.jpg", "");
	auto* const view = render();
	CHECK(image_alt(find_image(view, "attachment-thumb-" + std::to_string(id))).empty());
	CHECK(find_text(view, "photo.jpg") != nullptr);
}

TEST_CASE("a non-image is listed too, with its text", "[attachment_review]")
{
	// A document can carry a student's name in its filename just as a
	// photograph can, and a reviewer who only sees photographs misses it.
	attach_to_with_alt(task_a, "ada-notes.pdf", "Season notes");
	auto* const view = render();
	CHECK(find_text(view, "ada-notes.pdf") != nullptr);
	CHECK(find_text(view, "Season notes") != nullptr);
}

TEST_CASE("an archived task's attachment is listed and marked", "[attachment_review]")
{
	attach_to(task_a, "photo.jpg");
	REQUIRE(db.archive_task(task_a, 0, coach_id, "").has_value());
	auto* const view = render();
	CHECK(find_text(view, "photo.jpg") != nullptr);
	CHECK(find_text(view, "Archived") != nullptr);
}

TEST_CASE("removing takes the row off the screen and the file off disk",
          "[attachment_review]")
{
	const auto id = attach_with_file(task_a, "photo.jpg");
	auto* const view = render();
	click(view, "attachment-remove-" + std::to_string(id));
	confirm(view, "attachment-remove-confirm-" + std::to_string(id));

	CHECK(find_text(render(), "photo.jpg") == nullptr);
	CHECK_FALSE(std::filesystem::exists(media.path() / "tasks" / (std::to_string(id) + ".jpeg")));
}

TEST_CASE("removal asks for confirmation first", "[attachment_review]")
{
	// The file is unlinked and there is no undo, unlike a comment's soft
	// delete. Pressing Remove once must not be enough.
	const auto id = attach_with_file(task_a, "photo.jpg");
	auto* const view = render();
	click(view, "attachment-remove-" + std::to_string(id));

	CHECK(std::filesystem::exists(media.path() / "tasks" / (std::to_string(id) + ".jpeg")));
	CHECK(find_text(view, "cannot be undone") != nullptr);
}

TEST_CASE("the reason reaches the task's timeline", "[attachment_review]")
{
	const auto id = attach_with_file(task_a, "photo.jpg");
	auto* const view = render();
	click(view, "attachment-remove-" + std::to_string(id));
	type(view, "attachment-remove-reason-" + std::to_string(id), "Parent asked us to");
	confirm(view, "attachment-remove-confirm-" + std::to_string(id));

	bool found = false;
	for(const auto& c: changes_for_last_event(db, task_a))
	{
		found = found || (c.field_name == "reason" && c.new_value == "Parent asked us to");
	}
	CHECK(found);
}

TEST_CASE("an archived task's attachment can be removed here", "[attachment_review]")
{
	// This screen is the caller that passes allow_archived. Without it the
	// page cannot serve its own purpose.
	const auto id = attach_with_file(task_a, "photo.jpg");
	REQUIRE(db.archive_task(task_a, 0, coach_id, "").has_value());
	auto* const view = render();
	click(view, "attachment-remove-" + std::to_string(id));
	confirm(view, "attachment-remove-confirm-" + std::to_string(id));

	CHECK(db.all_attachments().empty());
}

TEST_CASE("a viewer without take_down_attachments sees no Remove control",
          "[attachment_review]")
{
	// Belt to the route's braces: /admin is gated on administer_site, and
	// coach and admin are the only roles holding both that and
	// use_task_board — but the control's own guard must not depend on that
	// coincidence holding forever.
	const auto id = attach_to(task_a, "photo.jpg");
	auto* const view = render_as(student_session);
	CHECK(find_widget(view, "attachment-remove-" + std::to_string(id)) == nullptr);
}
```

Helper names are indicative — **use `tests/test_people_editor.cpp`'s own fixture and helpers**, since this screen is built the same way, and extend the fixture rather than weakening an assertion.

- [ ] **Step 3: Run and watch them fail**

- [ ] **Step 4: Build the screen**

Follow `people_editor`'s structure. Each row: the thumbnail (`<img src="/attachment/<id>.<kind>">` for `is_image()`, a text marker otherwise), the alt text, the filename, the uploader's display name, the size, the date, a link to the task, an "Archived" marker where `task_archived`, and — gated on `take_down_attachments` — a Remove button that reveals a confirm step with an optional reason field.

The heading level must match what `people_editor` uses, for the same heading-order reason recorded elsewhere in this project. Check it rather than assuming.

- [ ] **Step 5: Wire the route**

In `admin_shell.cpp`, beside the `/admin/media/people` check and matching its comment's reasoning:

```cpp
		if(path == "/admin/media/tasks")
		{
			return make_attachment_review(ctx);
		}
```

Exact match, before `find_screen`, for the same reason `/admin/media/people` is. Add a link from `media_editor.cpp` beside the existing one to `/media/people`.

- [ ] **Step 6: Run and watch them pass**

```
cmake --build build -j8 && ctest --test-dir build
```

- [ ] **Step 7: Break the code**

Remove the `take_down_attachments` guard from the Remove button. Rebuild.
Expected: "a viewer without take_down_attachments sees no Remove control" FAILS.

Restore, **`touch src/admin/attachment_review.cpp`**, rebuild, confirm green.

- [ ] **Step 8: Commit**

```bash
git add src/admin/attachment_review.hpp src/admin/attachment_review.cpp \
        src/admin/admin_shell.cpp src/admin/media_editor.cpp \
        tests/test_attachment_review.cpp tests/CMakeLists.txt
git commit -m "feat(admin): a review screen for every file attached to the board"
```

---

### Task 4: Accessibility coverage and documentation

**Files:**
- Modify: `e2e/specs/admin.spec.ts`
- Modify: `README.md`, `docs/known-issues.md`, `CLAUDE.md`

**Interfaces:** none.

- [ ] **Step 1: Add the axe test — with rows on screen**

**This is the step that matters most in this task.** Three controls on this site have been missed identically by the axe sweep — the reset form, the digest time select, the claim-link QR — each rendering on a route the sweep visits, **in a state the sweep never creates**. An empty attachment list is that state.

The test must: sign in as a coach, upload an attachment to a task, navigate to `/admin/media/tasks`, and run `AxeBuilder` with rows visible. Assert directly on the image's `alt` attribute too, since **axe reports nothing about an element that is absent** — that is the hole that let the other three through.

Read how `admin.spec.ts` uploads to `/admin/media` and how `tasks.spec.ts` attaches a file, and follow whichever fits. Use `clickSettled` for every click: `members.spec.ts`'s header records raw clicks as measured to fail under load, and these suites run `retries: 0`.

- [ ] **Step 2: Run it**

```
cd e2e && npm test
```
Expected: all pass, including the new scan.

- [ ] **Step 3: Prove the new scan has teeth**

Give the thumbnail a deliberately broken accessible state — remove the `alt` attribute entirely (not set it empty, which is valid here). Rebuild the binary, re-run.
Expected: axe FAILS on `image-alt`. If it does not, the scan is not reaching the rows and the fixture is wrong — say so rather than accepting a green run.

Restore, **`touch`**, rebuild, confirm green.

- [ ] **Step 4: Rewrite the departed-uploader entry in `docs/known-issues.md`**

The current entry frames the gap as departed uploaders leaving files behind, and points at purging their attachments on account removal. **That is the wrong fix** and the spec supersedes it.

Replace it with what is now true: the uploader is not the subject; a takedown is about who is *in* a file; account removal deliberately does not delete attachments and `resolve_name` already degrades the byline; and the real gap — nobody could find or remove a specific file — is closed by `/admin/media/tasks`.

- [ ] **Step 5: Record what the new screen does not do**

In the same file, in its voice:

- **The page is unpaged**, listing everything newest first. This is a club-sized board and `/admin/media` lists everything too. Name the number at which this needs paging — a few hundred rows — so whoever hits it knows it was a decision.
- **`delete_attachment` still refuses on archived tasks; `remove_attachment` takes an opt-in.** Record why the two exist: the rollback paths in `comment_thread.cpp` have no actor decision to make and run on a task that cannot be archived yet.
- **The page is a concentration of minors' photographs on one screen.** That is what makes it useful for review and also makes it the highest-value screen on the site for a compromised coach account. The alternative — no review page — does not reduce the exposure, it only means nobody can find a photo when asked to remove it.
- **Nothing scans `media/tasks/` for orphans.** A row whose file was hand-deleted, or a file whose row was, still has no automated path back into agreement. Removal through this screen keeps the two together; hand-editing does not.
- **No test covers the file really being gone in a deployed container.** The unlink is unit-tested against a temporary directory; `scripts/verify-deployment.sh` is where a real bind-mounted media directory exists, and a check there is worth doing.

- [ ] **Step 6: Update `README.md` and `CLAUDE.md`**

`README.md`, in the administering section: what `/admin/media/tasks` lists, who reaches it, that archived tasks are included, and that removal is permanent. `CLAUDE.md`: the new route in the module description.

- [ ] **Step 7: Grep for stale claims**

```bash
grep -rn "attachment" README.md docs/known-issues.md CLAUDE.md
```
Correct anything that still says there is no way to remove an attachment. **Verify each claim against the code before writing it down** — a doc that says something false is worse than one that says nothing.

- [ ] **Step 8: Commit**

```bash
git add e2e/ README.md docs/known-issues.md CLAUDE.md
git commit -m "docs(tasks): the review screen, and what it deliberately does not do"
```

---

## Self-Review

**1. Spec coverage.**

| Spec requirement | Task |
|---|---|
| Review page at `/admin/media/tasks`, dispatched like `/admin/media/people` | 3 |
| Everything listed, images as thumbnails | 1, 3 |
| Alt text, filename, uploader, size, date, task link | 1, 3 |
| Archived tasks included and marked | 1, 3 |
| Newest first, unpaged | 1, 4 |
| Coach-only; `comment_thread` unchanged | 2, 3 |
| Confirm step, no undo | 3 |
| Archived-task refusal lifted for this path | 2 |
| Actor check enforced below the widget | 2 — **see the recorded deviation** |
| Optional reason on the task timeline, no migration | 2 |
| Account removal does not delete attachments | Nothing to do; recorded in 4 |
| Axe-clean with optional alt text, scanned with rows present | 3, 4 |
| Documentation deliverables | 4 |

No gaps.

**2. Placeholder scan.** No "TBD" or "handle edge cases". Five places deliberately say *check the codebase rather than trust this plan*: the fixture helpers in Tasks 1–3, `archive_task`'s signature, `people_editor`'s heading level, the timeline-reading helper, and how the e2e suites upload a file. Each names what to check. Inventing helper names for large existing test files produces code that does not compile.

**3. Type consistency.** `attachment_review_entry` fields match between Tasks 1 and 3. `remove_attachment(id, actor_id, reason, allow_archived, media_dir)` has the same parameter order in Tasks 2 and 3. `take_down_attachments` is spelled identically in Tasks 2 and 3. Element ids (`attachment-thumb-<id>`, `attachment-remove-<id>`, `attachment-remove-confirm-<id>`, `attachment-remove-reason-<id>`) are consistent across Task 3 and Task 4.

**Two risks worth stating plainly.**

Task 2 Step 8's second mutation is expected to reveal that **nothing pins the event/removal atomicity**. The step says so and asks for a test rather than treating a green run as a pass — treat "no test failed" there as a finding.

Task 1's tests call `archive_task` with arguments taken from memory of `task_db.hpp`. If the real signature differs, that task fails at compile time immediately, which is the cheapest place for it to fail — but it may cost a round.
