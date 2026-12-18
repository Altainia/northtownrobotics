# Task Search Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A search box on the task board and on the Archive finds tasks by their title, description and checklists, every query word required, with plain plurals; the board hides what does not match in its own order, the Archive lists matches best first with where each matched, and the query is part of the address.

**Architecture:** One pure, Wt-free unit (`src/tasks/task_search.{hpp,cpp}`) normalises text and queries, derives plural forms, and scores a task (3 per word in the title, else 1 in the description or a checklist); the board and the Archive feed it `list_tasks(false)` / `list_archived_tasks()` and Part 1's `task_db::checklist_text()`, so search can never show a task its list would not. The query is a `/find/<q>` path segment (`board_filter::query`, `archive_query_from`), one spelling each, typed into place as Accounts' search is (filtered in place on every keystroke, the address written on Enter and on leaving the field) and posted through a "Search" button without JavaScript.

**Tech Stack:** C++23, Wt 4.15, Wt::Dbo/SQLite, Catch2/ctest (Wt::Test), Playwright e2e with axe.

**Spec:** `docs/superpowers/specs/2026-12-17-checklists-copy-search-design.md`, Part 3 only (Part 1 is merged; Part 2 is `2026-12-17-task-copy.md`).

**Branch:** `feat/task-search`, off `main` **after `feat/task-copy` has merged**: there is no code dependency, but both edit `tasks_routes.hpp`, `tasks_shell.cpp` and `tests/test_tasks_routing.cpp`, and the spec builds them in that order.

## Spec gaps — rulings

1. **One normalisation for every text and the query** (`search_text`): ASCII letters lower-cased, every other ASCII character that is not a letter or digit a space, every non-ASCII byte kept as typed. So the description's Markdown symbols are spaces (the spec), and a query's punctuation is too ("zip-ties" is the two words "zip" and "ties"), so the two sides always meet on the same terms.
2. **"Found as the start of a word or anywhere inside one"** is a substring test on the normalised text; a query word never holds a space, so it never spans two words.
3. **Plural forms** (`word_forms`): the word; ending "ies", also "…y"; else ending "es", also without "es" and without "s"; else ending "s" but not "ss", also without "s"; ending "y", also "…ies". A derived form shorter than 3 characters is dropped, so "is" or "as" never becomes a letter that matches everything. The "…s" plural of a word needs no form: the word is already inside it.
4. **A word typed twice counts once**, so "wheel wheel" scores as "wheel".
5. **A query with no words after normalisation** (only punctuation) matches every task, as a blank one does, but stays in the address and the box.
6. **The query's spelling** (`search_query_text`): trimmed, each run of ASCII whitespace one space, otherwise as typed; `/find/` followed by anything else (blank, padded, two spaces) is the 404. A `/` inside a query is kept (the query is the rest of the path, as Accounts'); `history_path.js` and `ui::bookmark_url` already encode `?`, `#` and `\`.
7. **Board segments**: `/tasks[/mine|/unassigned][/type/<id>][/find/<q>]`, in that order. The chips and the Type filter keep the query; "Show all tasks" clears everything.
8. **Where it matched** lists every place at least one word was found: "Found in the title.", "Found in the title and a checklist.", "Found in the title, the description and a checklist." (`text::join_and`; the spec's "in the title" / "in a checklist", plus "the description").
9. **"Most recently archived"** is the time of the task's last "archived" event (`task_db::archived_at()`, one query, as `finished_at`); a task with none sorts after those with one; then the higher id first.
10. **Without a query the Archive is unchanged** (board order); the ranking applies only while a query is in force.
11. **A column with no match says "No matching tasks."** only while a query is in force; with no card matching anywhere, the board's existing no-match block says `No tasks match “<q>”.` (with a query; "No tasks match these filters." without), keeping "Show all tasks".
12. **The count is spoken**: while a query is in force, a polite region says "1 task found." / "N tasks found." (`#board-search-status`, `#archive-search-status`), because hiding cards in place is otherwise silent; empty without a query.
13. **The box**: board `#board-search` labelled "Search tasks", placeholder "Search tasks…"; Archive `#archive-search` labelled "Search the archive"; `type="search"`, `autocomplete="off"`; the label visually hidden as Accounts'. Without scripts, "Search" (`#board-search-submit`, `#archive-search-submit`, secondary) redirects to `makeAbsoluteUrl(ui::bookmark_url(path))` (the timeline's rule).
14. **The Archive does not tick**: it stays on the 60 s period (it has no live view); the board's `/find/` paths are 5 s because `board_filter_from` accepts them.

## Questions for the user

None.

## Global Constraints

- **Who:** exactly who sees the board and the Archive today (the route's `use_task_board` gate in `northtown_app` is unchanged). The board searches only `list_tasks(false)` under the board's other filters, the Archive only `list_archived_tasks()`; search never adds a task the list would not show.
- Matching: every query word (or one of its forms) must be found in the task's title, description or any checklist name or item (`checklist_text()`); score 3 per word found in the title, else 1; the board keeps its own column order, the Archive sorts by score, then most recently archived. ASCII is lower-cased; other letters are compared as typed.
- Addresses: `/tasks[/mine|/unassigned][/type/<id>]/find/<q>` and `/tasks/archive/find/<q>`, built by `board_path` / `archive_path` and parsed by `board_filter_from` / `archive_query_from`, **one spelling each, anything else the 404**. Nothing is mounted under `/tasks/`. `ui::live_period_ms` treats every board path with `/find/` as a board path (5 s) through `board_filter_from`.
- Typing filters in place on every keystroke (Wt `textInput`), each press re-checking the sign-in first (`const auto held = m_check(); if(!held) { return; }`); the address is written with `setInternalPath(path, false)` on Enter and on blur, never per keystroke (each write is a history entry). A tick never touches the box's text.
- Buttons through `ui::add_button`; no `Wt::JSlot`, no new script; no `<details>`, `<dialog>` or `<summary>` created in an Ajax update (redraws into new containers); focus never moved by a redraw except through `ui::focus_in_place_if_lost`. Text through `ui::set_plain_text` / `ui::add_*` (titles and queries are person-typed); links through `ui::page_link`.
- Copy is American English; the query is quoted with “ ”.
- Build with `cmake --build build -j8`, never a bare `-j`. Never two builds or ctests at once, or a build during an e2e run.
- **Never** `pgrep -f` / `pkill -f`, and never an `until ! pgrep` / `while pgrep` waiter loop; wait on a PID or task id. Stop only processes you started.
- e2e: one file at a time, named with no `--project`, with `--no-deps` (`npx playwright test specs/task-search.spec.ts --no-deps -g "search fixture|<test>"`); for `a11y-states.spec.ts` no `--no-deps`, and `-g` must include "provisions a coach, a task". Never `--repeat-each`. **Never run `npm test`**: the controller runs it. The board is shared by every worker: search for words only this spec's tasks hold (`zq<uuid8>`).
- Every new control that appears only after an interaction gets an `a11y-states.spec.ts` entry, scanned in both palettes; every new signed-in route goes in `no-sideways-scroll.spec.ts`'s list.
- TDD: each test seen failing before the code that passes it. clang-format 21 on changed lines only (`git clang-format`; `scripts/format.sh FILE` for a file the branch adds); `ctest`'s `clang_format_check` must pass.
- Commit messages end with a blank line then `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. No push, no merge. **Never edit CLAUDE.md**: report suggested wording instead.

## Review Focus

1. **A query holding `?`, `#`, `/`, `\`, quotes or non-ASCII letters** survives Enter, a reload and a copied link, and filters the same afterwards. Task 2 (`"a search query round-trips through the board and archive paths"`) and Task 3 e2e (`"a query with ?, # and / survives a reload"`).
2. **Several words across fields**: one word in the title and one only in a checklist item matches; one word found nowhere excludes the task. Task 1 (`"search: every word must be found, in any field"`).
3. **Plural edges**: "batteries" finds "battery" and the reverse, "wheels" finds "wheel", "glasses" finds "glass", and "is" or "s" never match every task. Task 1 (`"search: plain plurals both ways, and short words stay whole"`).
4. **A tick while a typed query is not yet in the address**: a card edited elsewhere to match appears, one edited to stop matching goes, and the box keeps its text. Task 3 (`"live: a tick filters by the typed query and leaves the box alone"`).
5. **Search never widens the list**: a board search finds no archived task, an Archive search no live one, and a filter chip under a search keeps both. Task 3 (`"the board's search never shows an archived task"`) and Task 4 (`"the archive's search finds only archived tasks"`).

---

### Task 1: The matching rules

**Files:**
- Create: `src/tasks/task_search.hpp`, `src/tasks/task_search.cpp` (pure: no Wt, no database), `tests/test_task_search.cpp`
- Modify: `tests/CMakeLists.txt` (target `test_task_search`: `test_task_search.cpp` and `src/tasks/task_search.cpp`, Catch2 only; and `NTR_TASK_DB_SRC` gains `task_search.cpp`, its comment saying every screen that links the store may search)
- Test: `tests/test_task_search.cpp`

**Interfaces:**
- Consumes: `text::trim`, `text::join_and`.
- Produces, in `task_search.hpp` (namespace `tasks`):
  - `inline std::string search_query_text(std::string_view typed);` — header-only (so header-only `tasks_routes.hpp` can include it): trimmed, each run of ASCII whitespace one space.
  - `std::string search_text(std::string_view text);` — Spec gaps 1.
  - `std::vector<std::string> word_forms(std::string_view word);` — Spec gaps 3, the word first.
  - `struct search_query { std::vector<std::vector<std::string>> words; bool empty() const { return words.empty(); } };` and `search_query parse_query(std::string_view typed);` — `search_text`, split on spaces, duplicates dropped, each word's `word_forms`.
  - `struct search_hit { bool matched{false}; int score{0}; bool in_title{false}; bool in_description{false}; bool in_checklist{false}; friend bool operator==(const search_hit&, const search_hit&) = default; };`
  - `search_hit match_task(const search_query& query, std::string_view title, std::string_view description, std::string_view checklists);` — an empty query matches with score 0 and no places.
  - `std::string found_in_text(const search_hit& hit);` — Spec gaps 8; `""` when no place.
  - `std::string found_count_text(std::size_t n);` — `"1 task found."`, `"N tasks found."`.
  - `std::string no_match_text(std::string_view query);` — `"No tasks match “<query>”."`.

- [ ] **Step 1: Write the failing tests** in `tests/test_task_search.cpp` (`[task_search]`):
  ```cpp
  CHECK(tasks::search_query_text("  zip \t  ties ") == "zip ties");
  CHECK(tasks::search_text("**Zip-ties** (100) ×4") == "  zip ties    100  \xC3\x974");
  CHECK(tasks::word_forms("batteries") == std::vector<std::string>{"batteries", "battery"});
  CHECK(tasks::word_forms("glasses") == std::vector<std::string>{"glasses", "glass", "glasse"});
  CHECK(tasks::word_forms("wheels") == std::vector<std::string>{"wheels", "wheel"});
  CHECK(tasks::word_forms("battery") == std::vector<std::string>{"battery", "batteries"});
  CHECK(tasks::word_forms("is") == std::vector<std::string>{"is"});
  CHECK(tasks::word_forms("class") == std::vector<std::string>{"class"});
  ```
  and the cases:
  - `"search: every word must be found, in any field"` (Review Focus 2) — `match_task(parse_query("omni Spares"), "Order omni wheels", "", "Spares\nZip ties")` → matched, score 4, `in_title`, `in_checklist`; `parse_query("omni bearings")` against the same → not matched.
  - `"search: the start of a word or inside one, never across two"` — "heel" matches "wheels"; "zip ties" (two words) matches "zip-ties"; "pties" does not match "zip ties".
  - `"search: plain plurals both ways, and short words stay whole"` (Review Focus 3) — "batteries" matches "AA battery", "battery" matches "AA batteries", "wheels" matches "omni wheel", "glasses" matches "safety glass"; `parse_query("is")` matches "This list" (the word is inside "this") and not "Drill" (no form shorter than 3 is derived).
  - `"search: a word typed twice counts once"` — "wheel wheel" scores 3 on a title "Wheels".
  - `"search: Markdown symbols are spaces"` — description `"[Buy](https://example.com/zip) **now**"` matches "buy now", "example".
  - `"search: other letters are compared as typed"` — "Ünion" matches "Ünion Pacific", not "ünion".
  - `"search: a query of punctuation alone matches everything"` — `parse_query("#?").empty()`, `match_task(...).matched`.
  - `"search: where it matched, in words"` — `found_in_text({true, 3, true, false, false}) == "Found in the title."`, `{…, true, false, true}` → `"Found in the title and a checklist."`, all three → `"Found in the title, the description and a checklist."`; `found_count_text(1) == "1 task found."`, `found_count_text(4) == "4 tasks found."`; `no_match_text("wheels") == "No tasks match \xE2\x80\x9Cwheels\xE2\x80\x9D."`.
- [ ] **Step 2: Run** `cmake --build build -j8 --target test_task_search` — expect a compile failure (no header).
- [ ] **Step 3: Implement**; `cmake --build build -j8 && ctest --test-dir build -R task_search` — PASS; then `ctest --test-dir build -j8` — PASS.
- [ ] **Step 4: Commit**
  ```
  git add src/tasks/task_search.hpp src/tasks/task_search.cpp tests/test_task_search.cpp tests/CMakeLists.txt
  git commit -m "feat(tasks): search matching: words, plurals, weighting, in words

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 2: The search in the address

**Files:**
- Modify: `src/tasks/tasks_routes.hpp`, `src/widgets/live_period.hpp` (its comment only: the board's `/find/` paths), `src/tasks/tasks_shell.cpp` (the Archive's route reads its query), `src/tasks/archive_view.hpp/.cpp` (constructor takes the query; drawn unchanged until Task 4)
- Test: `tests/test_tasks_routing.cpp`, `tests/test_live_tick.cpp`, `tests/test_tasks_shell.cpp`

**Interfaces:**
- Consumes: Task 1's `search_query_text`.
- Produces, in `tasks_routes.hpp`:
  - `board_filter` gains `std::string query;` (last member; `operator==` stays defaulted). `board_path` appends `"/find/" + query` when it is not empty. `board_filter_from` loses `constexpr` (it now builds a string) and accepts, after the who and type segments, `/find/<rest>` where `rest` is not empty and `search_query_text(rest) == rest`; a bare `/tasks/find/<q>` is accepted the way a bare `/tasks/type/<id>` is.
  - `inline constexpr std::string_view archive_root = "/tasks/archive";`, `std::string archive_path(std::string_view query);` (`archive_root`, plus `"/find/" + query` when not empty), and `std::optional<std::string> archive_query_from(std::string_view path);` — `""` for `archive_root`, the query for `/tasks/archive/find/<q>` under the same rule, nullopt otherwise.
- `tasks_shell.cpp`: the Archive branch becomes `if(const auto query = archive_query_from(path); query.has_value())`, building `archive_view(ctx.tasks_store, ctx.users, check, *query)`.
- `archive_view(task_db& db, auth::user_db& users, ui::actor_check check, std::string query);` (Task 4 uses both).

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_tasks_routing.cpp`: extend `"every filter combination round-trips through its path"` with `{{all, nullopt, "wheels"}, "/tasks/find/wheels"}`, `{{mine, 3, "zip ties"}, "/tasks/mine/type/3/find/zip ties"}`, `{{unassigned, nullopt, "a/b"}, "/tasks/unassigned/find/a/b"}`; a new `"a search query round-trips through the board and archive paths"` (Review Focus 1) over the queries `"O?Brien"`, `"#12"`, `"back\\slash"`, `"“quoted”"`, `"Ünion"`, `"a/b/c"`: `board_filter_from(board_path({all, nullopt, q}))->query == q` and `archive_query_from(archive_path(q)) == q`; extend `"a path that is not exactly a filter is not a board"` with `"/tasks/find"`, `"/tasks/find/"`, `"/tasks/find/ x"`, `"/tasks/find/x "`, `"/tasks/find/a  b"`, `"/tasks/type/3/find/"`, `"/tasks/mine/find"`, and that `board_filter_from("/tasks/find/x/type/3")` is the query `"x/type/3"` with no type (the query is the rest of the path); and `"the archive's search has one spelling"`: `archive_path("") == "/tasks/archive"`, `archive_query_from("/tasks/archive") == ""`, nullopt for `"/tasks/archive/"`, `"/tasks/archive/find"`, `"/tasks/archive/find/"`, `"/tasks/archive/find/ x"`, `"/tasks/archive/x"`; `find_screen("/tasks/archive/find/x") == nullptr`; `task_id_from_path("/tasks/find/12") == 0`.
  - `tests/test_live_tick.cpp`: `CHECK(ui::live_period_ms("/tasks/find/wheels", true) == 5000); CHECK(ui::live_period_ms("/tasks/mine/type/3/find/a b", true) == 5000); CHECK(ui::live_period_ms("/tasks/archive/find/wheels", true) == 60000); CHECK(ui::live_period_ms("/tasks/find/ x", true) == 60000);`.
  - `tests/test_tasks_shell.cpp`: `"a board search path renders the board, and a misspelt one is the 404"` and `"/tasks/archive/find/<q> renders the archive"`, `"/tasks/archive/<anything else> is the 404"`.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R "tasks_routing|live_tick|tasks_shell|archive_view"` — FAIL.
- [ ] **Step 3: Implement**; run Step 2's command — PASS; `ctest --test-dir build -j8` — PASS.
- [ ] **Step 4: Commit**
  ```
  git add src/tasks/tasks_routes.hpp src/widgets/live_period.hpp src/tasks/tasks_shell.cpp src/tasks/archive_view.hpp src/tasks/archive_view.cpp tests/test_tasks_routing.cpp tests/test_live_tick.cpp tests/test_tasks_shell.cpp
  git commit -m "feat(tasks): /find/<q> on the board and the archive, one spelling each

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 3: Searching the board

**Files:**
- Modify: `src/tasks/board_view.hpp/.cpp` (the box, `matches`, `read_board`, the chips and Type filter, the empty-column and no-match words, the count), `resources/scss/_tasks.scss` (`.board-search`, `.board-column-empty`), `docs/known-issues.md` (under the task board: search scores every task in memory on each keystroke and each 5 s tick while a query is in force; fine at a few thousand tasks)
- Create: `e2e/specs/task-search.spec.ts`; Modify: `e2e/playwright.config.ts` (`SEARCH_ADMIN_USERNAME = 'e2e-search-admin'`, `searchAdminCredentials` password `'e2e-search-passphrase'`, `searchAdminClaimLinkFile`, `searchCoachCredentials = { username: 'e2e-search-coach', password: 'northtown-fixture-search' }`, `searchCoachStateFile`, the `--create-admin` line beside the copy one)
- Test: `tests/test_board_view.cpp`, `e2e/specs/task-search.spec.ts`

**Interfaces:**
- Consumes: Task 1's `parse_query`, `match_task`, `found_count_text`, `no_match_text`; Task 2's `board_filter::query`, `board_path`; `task_db::checklist_text()`; `ui::scripted_slot`; `ui::add_live_region` (or the polite text `status_region` uses).
- Produces: board seams `void search_typed_for_test(const std::string& typed); void search_entered_for_test(); std::string search_status_for_test() const; std::string chip_href_for_test(const std::string& label) const;`.
- `board_view` keeps `search_query m_query` (from `m_options.filter.query` at construction, and from the box after each keystroke). `read_board` reads `m_db.checklist_text()` only while `!m_query.empty()`, and `matches(task)` also requires `match_task(m_query, task.title, task.description, text).matched`.
- The box (Spec gaps 13) sits in `.board-filters` after the Type filter, in `div.board-search`. `textInput` → re-check, `m_options.filter.query = search_query_text(typed)`, `m_query = parse_query(...)`, `rebuild()`, then each chip's `setLink(ui::page_link(board_path({who, type, query})))` and the status. `enterPressed` and `blurred` → `setInternalPath(board_path(m_options.filter), false)` when it differs. Without scripts, `#board-search-submit` redirects (Spec gaps 13). The Type filter's Apply reads `m_options.filter` at the press (keeping the query).
- Each column, while a query is in force and the column shows no card, holds `p.board-column-empty` "No matching tasks." after its list. `draw_no_match` says `no_match_text(query)` when the query is not blank, else its current sentence. `#board-search-status` (polite) holds `found_count_text(n)` while a query is in force, else empty.
- `live_update` is unchanged in shape: it reloads through `read_board`, so it filters by the typed query; it never writes to the box.

- [ ] **Step 1: Write the failing widget tests** in `tests/test_board_view.cpp` (`[board_view][search]`; tasks "Order omni wheels" (To do), "Pack spares" with a checklist item "AA batteries" (In progress), "Paint the pit" (Done), and an archived "Old wheels"):
  - `"a search in the address shows only matching cards, in their own order"` — `board_options{.filter = {all, nullopt, "wheels"}}` → only "Order omni wheels" drawn; In progress and Done each hold `No matching tasks.`; `search_status_for_test() == "1 task found."`.
  - `"the board's search never shows an archived task"` (Review Focus 5) — "Old wheels" not drawn.
  - `"typing filters in place and the chips keep the query"` — `search_typed_for_test("battery")` → only "Pack spares"; `chip_href_for_test("Mine")` ends `/tasks/mine/find/battery`; the internal path unchanged until `search_entered_for_test()`, then `/tasks/find/battery`.
  - `"nothing matching says so with the query"` — `"zzz"` → the no-match block holds `No tasks match “zzz”.` and "Show all tasks".
  - `"emptying the box shows every card again and writes the plain address"`.
  - `"live: a tick filters by the typed query and leaves the box alone"` (Review Focus 4, `live_board`) — typed "spares" (not entered); elsewhere rename "Paint the pit" to "Paint spares bin" and "Pack spares" to "Pack kit" through `update_task`; `b.tick()` → "Paint spares bin" drawn, "Pack kit" gone, the box's value still "spares".
  - `"without scripts Search posts to the address"` — `env.setAjax(false)`, the box set to `"zip  ties "`, Search → a redirect to `…/tasks/find/zip%20ties` (one space).
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R board_view` — FAIL. **Step 3: Implement**, update `docs/known-issues.md`; run — PASS; `ctest --test-dir build -j8` — PASS.
- [ ] **Step 4: Write the e2e spec** `e2e/specs/task-search.spec.ts`: a `fixture` describe (`mode: 'serial', retries: 0`) with `"search fixture: the admin claims its link"` and `"search fixture: makes the search coach"`; each test makes its own tasks with a word `zq<uuid8>` in a title, a description or a checklist item. Tests:
  - `"typing filters the board in place, and Enter puts it in the address"` — fill `#board-search` with the word: only its cards remain, an empty column says "No matching tasks.", `#board-search-status` "1 task found."; the URL unchanged until Enter, then `/tasks/find/<word>`; a reload keeps the filter and the box's text.
  - `"a word found only in a checklist finds the task"` and `"two words must both be found"`.
  - `"a query with ?, # and / survives a reload"` (Review Focus 1) — the title `zq<id> O?Brien #3 a/b`, the query `zq<id> O?Brien #3 a/b`, Enter, reload, copy `page.url()` into a new page of the same context: the card is the only match both times.
  - `"Mine keeps the search"` — press the Mine chip: URL `/tasks/mine/find/<word>`.
  - `"without scripts Search posts and redirects"` (`markUnscripted`).
  Run `cd e2e && npx playwright test specs/task-search.spec.ts --no-deps -g "search fixture|filters the board|only in a checklist|both be found|survives a reload|Mine keeps|without scripts Search"` — PASS.
- [ ] **Step 5: Commit**
  ```
  git add src/tasks/board_view.hpp src/tasks/board_view.cpp resources/scss/_tasks.scss docs/known-issues.md tests/test_board_view.cpp e2e/playwright.config.ts e2e/specs/task-search.spec.ts
  git commit -m "feat(tasks): search the board in place, by its address and without scripts

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 4: Searching the Archive

**Files:**
- Modify: `src/tasks/task_db.hpp/.cpp` (`archived_at`), `src/tasks/archive_view.hpp/.cpp`, `resources/scss/_tasks.scss` (`.archive-search`, `.archive-found`), `tests/CMakeLists.txt` (`test_archive_view` gains what the view now builds: `widgets/button.cpp`, `widgets/scripted_slot` if compiled, `widgets/toast.cpp` / status sources as the compiler asks)
- Test: `tests/test_archive_view.cpp`, `tests/test_task_db.cpp`, `e2e/specs/task-search.spec.ts`

**Interfaces:**
- Consumes: Task 1; Task 2's `archive_path`, the constructor's `check` and `query`; `task_db::checklist_text()`.
- Produces: `std::map<long long, Wt::WDateTime> task_db::archived_at();` — task id → the `occurred_at` of its latest `"archived"` event, one query (as `finished_at`). Archive seams `void search_typed_for_test(const std::string& typed); void search_entered_for_test(); std::vector<long long> listed_for_test() const; std::string search_status_for_test() const;`.
- The view draws its heading, then `div.archive-search` (Spec gaps 13), the polite `#archive-search-status`, then the list in a container it redraws in place (a new `ul` each time). With a query: only matches, sorted by score descending, then `archived_at` descending (none last), then id descending; each `li` adds `p#archive-found-<id>.archive-found` with `found_in_text(hit)`. No match: `p#archive-no-match` `no_match_text(query)`. Without a query: today's list and empty sentence, unchanged. Typing and the address as the board's (Task 3).

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_task_db.cpp`: `"archived_at is the latest archive of each archived task"` — archive, unarchive, archive again: the second time; a never-archived task absent.
  - `tests/test_archive_view.cpp` (`[archive_view]`; archived tasks: "Pack for Regionals" with a checklist item "AA batteries" archived first, "Battery charger" archived second, "Pack spares" whose description mentions batteries archived third, and a live "Battery box"):
    - `"the archive's search finds only archived tasks"` (Review Focus 5) — query "battery": "Battery box" not listed.
    - `"results are best first, then most recently archived"` — `listed_for_test() == {charger, spares, regionals}` (3, then two 1s by archive time).
    - `"each result says where it matched"` — `archive-found-<charger>` "Found in the title."; `<regionals>` "Found in a checklist."; `<spares>` "Found in the description.".
    - `"no match says so with the query"`, `"typing filters in place and Enter writes the address"` (`/tasks/archive/find/battery`), `"without a query the list is unchanged"`, `"without scripts Search posts to the address"`.
- [ ] **Step 2: Run** `cmake --build build -j8 && ctest --test-dir build -R "archive_view|task_db"` — FAIL. **Step 3: Implement**; run — PASS; `ctest --test-dir build -j8` — PASS.
- [ ] **Step 4: Write the e2e test** `"the archive is searched best first, saying where each matched"` in `task-search.spec.ts` (two tasks with the word, one in its title, one in a checklist, both archived through the editor; `/tasks/archive`, type the word: the title match first, each with its "Found in …" line; Enter, reload, same). Run `npx playwright test specs/task-search.spec.ts --no-deps -g "search fixture|archive is searched"` — PASS.
- [ ] **Step 5: Commit**
  ```
  git add src/tasks/task_db.hpp src/tasks/task_db.cpp src/tasks/archive_view.hpp src/tasks/archive_view.cpp resources/scss/_tasks.scss tests/CMakeLists.txt tests/test_archive_view.cpp tests/test_task_db.cpp e2e/specs/task-search.spec.ts
  git commit -m "feat(tasks): search the archive, best first, saying where each matched

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

### Task 5: Accessibility states and the sideways-scroll sweep

**Files:**
- Modify: `e2e/specs/a11y-states.spec.ts`, `e2e/specs/no-sideways-scroll.spec.ts`
- Test: the same

**Interfaces:**
- Consumes: the registry, lane `'tasks'`, Part 1's `checklistTaskPath(page, scheme)` / `checklistTaskTitle(scheme)` (its task holds a checklist item, so a query of one of its item's words finds it, and a word nobody holds finds nothing).
- Produces, all `session: 'coach'`, `lane: 'tasks'`:
  - `'the board searched, in place'` — type the checklist task's item word into `#board-search`: `['#board-search', '#board-search-status:not(:empty)', '.board-column-empty']`.
  - `'the board searched with no match'` — `/tasks/find/zqnomatch`: `['.board-no-match-text']`.
  - `'the archive searched'` — an archived task of the same scheme made once (`A11y archived search (<scheme>)`, archived through its editor; reused when present), `/tasks/archive/find/<its word>`: `['#archive-search', '[id^="archive-found-"]', '#archive-search-status:not(:empty)']`; `'the archive searched with no match'`: `['#archive-no-match']`.
  - `'the board search without scripts'` (`scripted: false`) — `['#board-search', '#board-search-submit']`; `'the archive search without scripts'` (`scripted: false`) — `['#archive-search-submit']`.
- In `no-sideways-scroll.spec.ts`'s list: `'/tasks/find/wheels'`, `'/tasks/mine/find/wheels'`, `'/tasks/archive/find/wheels'`.

- [ ] **Step 1: Add the states and routes**, run `cd e2e && npx playwright test specs/a11y-states.spec.ts -g "provisions a coach, a task|searched|search without scripts"` — fix any violation in the widget and re-run until PASS in both schemes.
- [ ] **Step 2: Run** `npx playwright test specs/no-sideways-scroll.spec.ts --no-deps` — PASS.
- [ ] **Step 3: Commit**
  ```
  git add e2e/specs/a11y-states.spec.ts e2e/specs/no-sideways-scroll.spec.ts
  git commit -m "test(a11y): board and archive search states, in both palettes

  Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
  ```

---

## Self-review notes (for the reviewer)

- Spec coverage: Where (Task 2 addresses, Task 3 board box, Task 4 archive box), the 5 s period for board `/find/` paths (Task 2), typing in place and the no-JS Search (Tasks 3–4), matching and plurals (Task 1), weighting (Task 1), board order kept and "No matching tasks." (Task 3), archive ranking and "where it matched" (Task 4), "No tasks match “<q>”." (Tasks 3–4), who (unchanged gates; Review Focus 5).
- Suggested CLAUDE.md wording (do not edit it): "Task search (spec `2026-12-17-checklists-copy-search-design.md`, Part 3) is complete: `src/tasks/task_search.{hpp,cpp}` (pure: `search_text`, `word_forms`, `parse_query`, `match_task`, 3 per word in the title else 1, `found_in_text`); the board's `#board-search` and the Archive's `#archive-search` filter in place as typed, the address written on Enter and blur, as `/tasks[/mine|/unassigned][/type/<id>]/find/<q>` (`board_filter::query`) and `/tasks/archive/find/<q>` (`archive_path` / `archive_query_from`), one spelling each; the board keeps its order and says "No matching tasks." per empty column; the Archive ranks by score then `task_db::archived_at()`, each result saying where it matched; a board `/find/` path ticks every 5 s." Add `/find/` to `ui::live_period_ms`'s list in the dynamic-updates paragraph.
