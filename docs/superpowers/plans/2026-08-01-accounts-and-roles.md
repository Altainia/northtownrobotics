# Accounts and Roles Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the `/members` placeholder with real accounts — sign-in, five roles, coach/admin-driven provisioning by single-use claim link, and complete account removal.

**Architecture:** A new `src/auth/` module owns every auth table behind one class, `auth::user_db`, on a new `db::migrator` domain `"auth"`. Authority is a stored `role` string mapped to capability bits by one pure function. `/members` stays a tier-1 page and gains a `members_gate` section renderer; `/claim/<token>` is the one new code-owned route. Session state is an application-owned cookie holding a random token whose SHA-256 hash is the only thing stored.

**Tech Stack:** C++23, Wt 4.13.1, Wt::Dbo + SQLite, `Wt::Auth::BCryptHashFunction` (hashing only — not the Wt::Auth widget or session stack), OpenSSL (`RAND_bytes`, `EVP_sha256`), Catch2 v3, Playwright + axe-core.

**Spec:** `docs/superpowers/specs/2026-08-01-accounts-and-roles-design.md`

## Global Constraints

Every task's requirements implicitly include this section.

- **C++23.** `std::expected` and `std::optional` are available and used below.
- **Formatting matches the existing codebase:** tabs for indentation, Allman braces, `snake_case` for types and functions, `m_` prefix on members, comments that explain *why*.
- **Only `src/auth/user_db.cpp` touches the auth tables.** Widgets and pages call `user_db`.
- **The database never stores a usable credential.** Passwords are bcrypt hashes; session and claim tokens are stored as SHA-256 hex of a random value that exists in plaintext only in the cookie or the printed link.
- **bcrypt cost 12** — `Wt::Auth::BCryptHashFunction`'s default; construct it as `Wt::Auth::BCryptHashFunction{12}` explicitly so the cost is visible at the call site.
- **No `email` column on `user`.** No SMTP anywhere in this sub-project.
- **Password policy is NIST SP 800-63B:** minimum 8 characters, reject a bundled common list and anything containing the username, **no composition rules and no expiry**.
- **Session lifetime is 14 days, absolute, no sliding renewal.** Claim tokens expire after 7 days and are single-use.
- **Cookie name is `northtown_session`.** `HttpOnly`, `SameSite=Strict`, `Path=/`, and `Secure` **derived from `WEnvironment::urlScheme() == "https"`** — never hardcoded.
- **Accessibility is not optional.** Every control gets a real `<label>` bound with `setBuddy()`, errors live in an `aria-describedby` target and are never signalled by colour alone, focus moves to the error summary on failure, and confirmations go through an `aria-live` region. Forms must work with JavaScript disabled.
- **Never nest a `<form>` element.** Wt's progressive-bootstrap fallback already wraps the page body in one. Use a `<div>` with a form style class, exactly as `contact_form_section.cpp` documents at lines 83–95.
- **Per `CLAUDE.md`, every test in this plan is verified by deleting or breaking the code it covers and confirming the test fails.** Earlier rounds of this project shipped tests that passed against broken code. Each task has an explicit step for this; it is not optional and not a formality.
- **Run `ctest --test-dir build --output-on-failure` before every commit.**

---

## File Structure

**Created — `src/auth/`**

| File | Responsibility |
|---|---|
| `capability.hpp` | `capability` bits, `capability_set`, `can()` |
| `role.hpp` | `role` enum, string conversion, `capabilities_for(role)` |
| `password_rules.hpp` / `.cpp` | NIST checks and their user-facing messages. No I/O, no database |
| `user.hpp` | `user_record` Dbo mapping |
| `session_token.hpp` | `session_token_record` Dbo mapping |
| `claim_token.hpp` | `claim_token_record` Dbo mapping |
| `auth_event.hpp` | `auth_event_record` Dbo mapping |
| `session_data.hpp` | Per-session view of the signed-in user |
| `user_db.hpp` / `.cpp` | The only file touching the auth tables |

`password_rules.{hpp,cpp}` is not in the spec's file table. It is a split out of `user_db` so the policy is testable without a database — the spec's table lists responsibilities, not every internal file.

**Created — elsewhere**

| File | Responsibility |
|---|---|
| `src/widgets/render_context.hpp` | Bundles the dependencies section renderers receive |
| `src/widgets/members_section.{hpp,cpp}` | Login form, account panel, admin user list |
| `src/pages/claim_page.{hpp,cpp}` | Redeem a claim link and establish a credential |
| `tests/test_auth_role.cpp` | Role/capability table |
| `tests/test_password_rules.cpp` | Policy checks |
| `tests/test_user_db.cpp` | Everything `user_db` does |
| `tests/test_members_section.cpp` | Widget-level rendering by session state |
| `e2e/specs/members.spec.ts` | Sign-in, sign-out, claim cycle, no-JS |

**Modified**

| File | Change |
|---|---|
| `CMakeLists.txt` | `find_package(OpenSSL REQUIRED)`, link `OpenSSL::Crypto` |
| `tests/CMakeLists.txt` | Four new test executables |
| `src/contact/contact_guard.{hpp,cpp}` | Rate limiter evicts empty entries |
| `src/widgets/section_renderers.{hpp,cpp}` | Take `render_context`; add `members_gate` |
| `src/pages/content_page.{hpp,cpp}` | Take `render_context` |
| `src/northtown_app.{hpp,cpp}` | Session restore, cookie handling, `/claim/` routing |
| `src/main.cpp` | `--create-admin` |
| `src/paths.hpp` | `claim_prefix` |
| `src/content/seed_loader.cpp` | Reserve the `claim` slug |
| `resources/scss/` | Styles for the new components |
| `e2e/playwright.config.ts` | Provision a test admin before the server starts |
| `README.md`, `docs/known-issues.md`, `CLAUDE.md` | Documentation |

---

## Task 1: Roles and capabilities

Pure headers, no I/O, no database. This is the authority model the whole sub-project checks against.

**Files:**
- Create: `src/auth/capability.hpp`
- Create: `src/auth/role.hpp`
- Test: `tests/test_auth_role.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing.
- Produces: `auth::role` (`student`, `parent`, `mentor`, `coach`, `admin`); `auth::to_string(role) -> std::string_view`; `auth::role_from_string(std::string_view) -> std::optional<role>`; `auth::capability::manage_users`; `auth::capability_set` (alias for `std::uint32_t`); `auth::capabilities_for(role) -> capability_set`; `auth::can(capability_set, capability) -> bool`; `auth::all_roles` (a `std::array<role, 5>`).

- [ ] **Step 1: Write the failing test**

Create `tests/test_auth_role.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "auth/role.hpp"

TEST_CASE("only coach and admin can manage users")
{
	CHECK(auth::can(auth::capabilities_for(auth::role::coach), auth::capability::manage_users));
	CHECK(auth::can(auth::capabilities_for(auth::role::admin), auth::capability::manage_users));

	// Mentors deliberately hold nothing. Being a mentor is not grounds for
	// creating accounts, changing another member's role, or deleting one —
	// the subset of mentors who should do that are given `coach` instead.
	CHECK_FALSE(auth::can(auth::capabilities_for(auth::role::mentor), auth::capability::manage_users));
	CHECK_FALSE(auth::can(auth::capabilities_for(auth::role::student), auth::capability::manage_users));
	CHECK_FALSE(auth::can(auth::capabilities_for(auth::role::parent), auth::capability::manage_users));
}

TEST_CASE("student, parent and mentor hold no capabilities at all")
{
	for(const auto r: {auth::role::student, auth::role::parent, auth::role::mentor})
	{
		CHECK(auth::capabilities_for(r) == 0);
	}
}

TEST_CASE("every role round-trips through its string form")
{
	for(const auto r: auth::all_roles)
	{
		const auto text = auth::to_string(r);
		CHECK_FALSE(text.empty());

		const auto parsed = auth::role_from_string(text);
		REQUIRE(parsed.has_value());
		CHECK(*parsed == r);
	}
}

TEST_CASE("an unknown role string is rejected, not coerced to a default")
{
	// The database stores roles as text. A value that is not one of the five
	// is a corrupt row, and silently reading it as `student` would grant a
	// quiet demotion or — worse, if the default ever changed — a promotion.
	CHECK_FALSE(auth::role_from_string("").has_value());
	CHECK_FALSE(auth::role_from_string("superuser").has_value());
	CHECK_FALSE(auth::role_from_string("Admin").has_value());
	CHECK_FALSE(auth::role_from_string("admin ").has_value());
}

TEST_CASE("all_roles lists every enumerator exactly once")
{
	// Guards the table-driven tests above: if a sixth role is added to the
	// enum but not to all_roles, those loops would silently stop covering it.
	CHECK(auth::all_roles.size() == 5);

	for(std::size_t i = 0; i < auth::all_roles.size(); ++i)
	{
		for(std::size_t j = i + 1; j < auth::all_roles.size(); ++j)
		{
			CHECK(auth::all_roles[i] != auth::all_roles[j]);
		}
	}
}
```

- [ ] **Step 2: Register the test executable**

Add to the end of `tests/CMakeLists.txt`:

```cmake
# test_auth_role — the authority model: role/capability mapping, no I/O
add_executable(test_auth_role test_auth_role.cpp)
target_include_directories(test_auth_role PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_auth_role PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_auth_role)
```

- [ ] **Step 3: Run the test to verify it fails**

```bash
cmake -S . -B build && cmake --build build -j 2>&1 | tail -20
```

Expected: compile FAILS with `auth/role.hpp: No such file or directory`.

- [ ] **Step 4: Write `capability.hpp`**

```cpp
#pragma once

#include <cstdint>

namespace auth
{
	// A capability is a thing the code checks for. Roles are what a person is;
	// capabilities are what the code asks about. Nothing outside role.hpp maps
	// between them, so adding a capability in sub-project 3 or 4 means editing
	// capabilities_for() and nothing else.
	enum class capability : std::uint32_t
	{
		manage_users = 1U << 0,
	};

	using capability_set = std::uint32_t;

	constexpr capability_set to_set(capability c)
	{
		return static_cast<capability_set>(c);
	}

	constexpr bool can(capability_set held, capability wanted)
	{
		return (held & to_set(wanted)) != 0;
	}
} // namespace auth
```

- [ ] **Step 5: Write `role.hpp`**

```cpp
#pragma once

#include <array>
#include <optional>
#include <string_view>

#include "capability.hpp"

namespace auth
{
	// Five roles. `coach` is not in the sub-project 1 spec's list of four: it
	// exists because provisioning accounts is a distinct responsibility from
	// mentoring and from administering the site, and FIRST already treats head
	// coach as separate from mentor.
	enum class role
	{
		student,
		parent,
		mentor,
		coach,
		admin,
	};

	// Every enumerator, for table-driven tests and for the admin UI's role
	// picker. A role missing here is a role nothing iterates over.
	inline constexpr std::array<role, 5> all_roles{
	  role::student, role::parent, role::mentor, role::coach, role::admin};

	constexpr std::string_view to_string(role r)
	{
		switch(r)
		{
		case role::student:
			return "student";
		case role::parent:
			return "parent";
		case role::mentor:
			return "mentor";
		case role::coach:
			return "coach";
		case role::admin:
			return "admin";
		}
		return "";
	}

	// Human-readable, for the admin user list.
	constexpr std::string_view role_label(role r)
	{
		switch(r)
		{
		case role::student:
			return "Student";
		case role::parent:
			return "Parent";
		case role::mentor:
			return "Mentor";
		case role::coach:
			return "Coach";
		case role::admin:
			return "Admin";
		}
		return "";
	}

	// nullopt for anything that is not exactly one of the five. Roles are stored
	// as text, so a corrupt or hand-edited row must not be coerced into a
	// default — a silent coercion is a silent change of authority.
	constexpr std::optional<role> role_from_string(std::string_view text)
	{
		for(const auto r: all_roles)
		{
			if(to_string(r) == text)
			{
				return r;
			}
		}
		return std::nullopt;
	}

	// The single mapping from what someone is to what the code lets them do.
	//
	// It is honestly thin: there is one capability in this sub-project, and
	// coach and admin both hold it. Inventing sub-project 3's capabilities now
	// to make this look busier would be guessing at requirements that
	// sub-project has not established.
	constexpr capability_set capabilities_for(role r)
	{
		switch(r)
		{
		case role::coach:
		case role::admin:
			return to_set(capability::manage_users);
		case role::student:
		case role::parent:
		case role::mentor:
			return 0;
		}
		return 0;
	}
} // namespace auth
```

- [ ] **Step 6: Run the test to verify it passes**

```bash
cmake --build build -j && ctest --test-dir build -R test_auth_role --output-on-failure
```

Expected: PASS, 5 test cases.

- [ ] **Step 7: Verify the tests can actually fail**

Temporarily change `capabilities_for`'s `case role::mentor:` to fall through to the `coach`/`admin` branch, rebuild, and re-run.

Expected: "only coach and admin can manage users" and "student, parent and mentor hold no capabilities at all" both FAIL. Revert the change and confirm they pass again.

This step is not a formality — `CLAUDE.md` records that earlier rounds of this project shipped tests that passed against broken code.

- [ ] **Step 8: Commit**

```bash
git add src/auth/capability.hpp src/auth/role.hpp tests/test_auth_role.cpp tests/CMakeLists.txt
git commit -m "feat(auth): add the role and capability model

Five roles, one capability. Code never branches on a role; it asks whether
the session holds a capability, and capabilities_for() is the only mapping
between the two. A user therefore cannot be put into an incoherent
authority state, and sub-projects 3 and 4 add a capability by editing one
function rather than every call site.

role_from_string() rejects unknown text rather than defaulting. Roles are
stored as text, and coercing a corrupt row to a default would be a silent
change of authority."
```

---

## Task 2: Password rules

NIST SP 800-63B, isolated from the database so the policy is testable on its own.

**Files:**
- Create: `src/auth/password_rules.hpp`
- Create: `src/auth/password_rules.cpp`
- Test: `tests/test_password_rules.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing.
- Produces: `auth::password_problem` (`none`, `too_short`, `too_common`, `contains_username`); `auth::min_password_length` (`std::size_t`, 8); `auth::check_password(const std::string& password, const std::string& username) -> password_problem`; `auth::password_message(password_problem) -> std::string_view`.

- [ ] **Step 1: Write the failing test**

Create `tests/test_password_rules.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "auth/password_rules.hpp"

TEST_CASE("a password shorter than the floor is rejected")
{
	CHECK(auth::check_password("short7c", "alice") == auth::password_problem::too_short);
	CHECK(auth::check_password("", "alice") == auth::password_problem::too_short);
}

TEST_CASE("a password exactly at the floor is accepted")
{
	// Boundary: 8 characters is the NIST minimum and must pass, not fail.
	const std::string exactly_eight = "hj3knw2q";
	REQUIRE(exactly_eight.size() == auth::min_password_length);
	CHECK(auth::check_password(exactly_eight, "alice") == auth::password_problem::none);
}

TEST_CASE("a common password is rejected however it is capitalised")
{
	CHECK(auth::check_password("password", "alice") == auth::password_problem::too_common);
	CHECK(auth::check_password("PASSWORD", "alice") == auth::password_problem::too_common);
	CHECK(auth::check_password("Password", "alice") == auth::password_problem::too_common);
	CHECK(auth::check_password("12345678", "alice") == auth::password_problem::too_common);
	CHECK(auth::check_password("qwertyui", "alice") == auth::password_problem::too_common);
}

TEST_CASE("a password containing the username is rejected regardless of case")
{
	CHECK(auth::check_password("alice-and-bob", "alice") == auth::password_problem::contains_username);
	CHECK(auth::check_password("xxALICExx-99", "alice") == auth::password_problem::contains_username);
	CHECK(auth::check_password("my-Alice-key", "ALICE") == auth::password_problem::contains_username);
}

TEST_CASE("there are no composition rules")
{
	// NIST SP 800-63B: composition rules produce weaker passwords, not
	// stronger ones. A long all-lowercase passphrase must pass. If someone
	// "improves" this by demanding a digit or a symbol, this test is what
	// tells them the omission was deliberate.
	CHECK(auth::check_password("correct horse battery staple", "alice") == auth::password_problem::none);
	CHECK(auth::check_password("thequickbrownfoxjumps", "alice") == auth::password_problem::none);
}

TEST_CASE("an empty username does not reject every password")
{
	// A guard against the substring check degenerating: every string contains
	// the empty string, so an unguarded find("") would reject everything.
	CHECK(auth::check_password("a-fine-passphrase", "") == auth::password_problem::none);
}

TEST_CASE("every problem has a non-empty message except none")
{
	CHECK(auth::password_message(auth::password_problem::none).empty());

	for(const auto p: {auth::password_problem::too_short,
	                   auth::password_problem::too_common,
	                   auth::password_problem::contains_username})
	{
		CHECK_FALSE(auth::password_message(p).empty());
	}
}
```

- [ ] **Step 2: Register the test executable**

Add to `tests/CMakeLists.txt`:

```cmake
# test_password_rules — NIST SP 800-63B policy, no database involved
add_executable(test_password_rules test_password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp)
target_include_directories(test_password_rules PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_password_rules PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_password_rules)
```

- [ ] **Step 3: Run the test to verify it fails**

```bash
cmake -S . -B build && cmake --build build -j 2>&1 | tail -20
```

Expected: compile FAILS with `auth/password_rules.hpp: No such file or directory`.

- [ ] **Step 4: Write `password_rules.hpp`**

```cpp
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace auth
{
	enum class password_problem
	{
		none,
		too_short,
		too_common,
		contains_username,
	};

	// NIST SP 800-63B's floor for a user-chosen secret.
	inline constexpr std::size_t min_password_length = 8;

	// Deliberately three rules and no more. NIST SP 800-63B recommends AGAINST
	// composition requirements ("must contain a symbol") and AGAINST forced
	// expiry, because both push people toward predictable transformations of a
	// weak base. A school is likely to ask for exactly those two things; the
	// tests record that leaving them out was a decision.
	password_problem check_password(const std::string& password, const std::string& username);

	// User-facing text. Unlike the abuse controls on the contact form, these are
	// genuine user errors on an authenticated flow, so they say what to fix.
	std::string_view password_message(password_problem problem);
} // namespace auth
```

- [ ] **Step 5: Write `password_rules.cpp`**

```cpp
#include "password_rules.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <string>

namespace
{
	std::string lowercased(std::string_view text)
	{
		std::string out;
		out.reserve(text.size());
		for(const unsigned char c: text)
		{
			out.push_back(static_cast<char>(std::tolower(c)));
		}
		return out;
	}

	// A deliberately small list: the point is to catch the handful of choices a
	// hurried teenager actually makes, not to reimplement a breach corpus.
	// Entries shorter than min_password_length are still listed — the length
	// check runs first, but keeping them documents the intent if that floor
	// ever moves.
	constexpr std::array common_passwords{
	  "password",   "password1", "password123", "12345678",   "123456789",  "1234567890",
	  "qwerty",     "qwertyui",  "qwerty123",   "letmein",    "welcome",    "welcome1",
	  "iloveyou",   "admin",     "administrator", "abc12345", "monkey",     "dragon",
	  "sunshine",   "princess",  "football",    "baseball",   "robotics",   "robotics1",
	  "northtown",  "stinger",   "sting-r",     "team5098",   "changeme",   "trustno1",
	};
} // namespace

namespace auth
{
	password_problem check_password(const std::string& password, const std::string& username)
	{
		if(password.size() < min_password_length)
		{
			return password_problem::too_short;
		}

		const auto lowered = lowercased(password);

		if(std::ranges::find(common_passwords, lowered) != common_passwords.end())
		{
			return password_problem::too_common;
		}

		// Every string contains the empty string, so an unguarded find() here
		// would reject every password whenever the username is blank.
		if(!username.empty() && lowered.find(lowercased(username)) != std::string::npos)
		{
			return password_problem::contains_username;
		}

		return password_problem::none;
	}

	std::string_view password_message(password_problem problem)
	{
		switch(problem)
		{
		case password_problem::none:
			return "";
		case password_problem::too_short:
			return "Please choose a password of at least 8 characters. A short phrase you can "
			       "remember works well — there are no requirements about symbols or capitals.";
		case password_problem::too_common:
			return "That password is one of the most commonly used ones, so it is among the first "
			       "anyone would try. Please choose something else.";
		case password_problem::contains_username:
			return "Please choose a password that does not contain your username.";
		}
		return "";
	}
} // namespace auth
```

- [ ] **Step 6: Run the test to verify it passes**

```bash
cmake --build build -j && ctest --test-dir build -R test_password_rules --output-on-failure
```

Expected: PASS, 7 test cases.

- [ ] **Step 7: Verify the tests can actually fail**

Make two temporary breaks, one at a time, rebuilding and re-running each:

1. Change `password.size() < min_password_length` to `password.size() < 4`. Expected: "a password shorter than the floor is rejected" FAILS.
2. Remove the `!username.empty() &&` guard. Expected: "an empty username does not reject every password" FAILS.

Revert both and confirm everything passes.

- [ ] **Step 8: Commit**

```bash
git add src/auth/password_rules.hpp src/auth/password_rules.cpp tests/test_password_rules.cpp tests/CMakeLists.txt
git commit -m "feat(auth): add NIST SP 800-63B password rules

Length floor, a small common-password list, and rejection of anything
containing the username. Deliberately no composition requirements and no
expiry: SP 800-63B recommends against both, because they push people toward
predictable transformations of a weak base.

A school is likely to ask for exactly those two things, so there is a test
named for the omission rather than a silent absence."
```

---

## Task 3: Auth entities and `user_db` construction

The Dbo mappings, the `"auth"` migrator domain, and the read-only surface. No credentials yet.

**Files:**
- Create: `src/auth/user.hpp`, `src/auth/session_token.hpp`, `src/auth/claim_token.hpp`, `src/auth/auth_event.hpp`, `src/auth/session_data.hpp`
- Create: `src/auth/user_db.hpp`, `src/auth/user_db.cpp`
- Test: `tests/test_user_db.cpp`
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `auth::role`, `auth::capabilities_for` (Task 1).
- Produces: `auth::user_entry { long long id; std::string username; std::string display_name; role user_role; bool has_password; }`; `auth::session_data { bool logged_in; long long user_id; std::string username; std::string display_name; role user_role; capability_set capabilities; }`; `auth::create_error` (`none`, `username_taken`, `invalid_username`); `auth::created_account { long long user_id; std::string claim_token; }`; `auth::user_db(const std::string& db_path)`; `user_db::create_user(username, display_name, role, actor_id) -> std::expected<created_account, create_error>`; `user_db::find_user(username) -> std::optional<user_entry>`; `user_db::find_user_by_id(id) -> std::optional<user_entry>`; `user_db::list_users() -> std::vector<user_entry>`; `user_db::user_count() -> std::size_t`; `user_db::manager_count() -> std::size_t`.

- [ ] **Step 1: Add OpenSSL to the build**

In `CMakeLists.txt`, after `find_package(PkgConfig REQUIRED)` (line 8), add:

```cmake
# Random token generation (RAND_bytes) and token hashing (EVP_sha256) for
# src/auth. Password hashing is Wt::Auth::BCryptHashFunction, not this.
find_package(OpenSSL REQUIRED)
```

And extend the link line (currently lines 23–25) to:

```cmake
target_link_libraries(northtown PRIVATE
  Wt::Wt Wt::HTTP wtdbo wtdbosqlite3 PkgConfig::CMARK OpenSSL::Crypto
)
```

- [ ] **Step 2: Write the failing test**

Create `tests/test_user_db.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "auth/user_db.hpp"

TEST_CASE("a fresh database has no users")
{
	auth::user_db db{":memory:"};
	CHECK(db.user_count() == 0);
	CHECK(db.manager_count() == 0);
	CHECK(db.list_users().empty());
	CHECK_FALSE(db.find_user("nobody").has_value());
}

TEST_CASE("creating a user stores its role and display name")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice Example", auth::role::coach, 0);
	REQUIRE(created.has_value());
	CHECK(created->user_id > 0);

	const auto found = db.find_user("alice");
	REQUIRE(found.has_value());
	CHECK(found->id == created->user_id);
	CHECK(found->username == "alice");
	CHECK(found->display_name == "Alice Example");
	CHECK(found->user_role == auth::role::coach);

	// Created with no password: the claim link is how one gets set.
	CHECK_FALSE(found->has_password);
}

TEST_CASE("creating a user mints a claim token")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice", auth::role::student, 0);
	REQUIRE(created.has_value());

	// 32 random bytes, hex-encoded. The raw value is returned once and never
	// stored — only its SHA-256 hash goes to the database.
	CHECK(created->claim_token.size() == 64);
	CHECK(created->claim_token.find_first_not_of("0123456789abcdef") == std::string::npos);
}

TEST_CASE("two users get different claim tokens")
{
	auth::user_db db{":memory:"};

	const auto a = db.create_user("alice", "Alice", auth::role::student, 0);
	const auto b = db.create_user("bob", "Bob", auth::role::student, 0);
	REQUIRE(a.has_value());
	REQUIRE(b.has_value());

	CHECK(a->claim_token != b->claim_token);
}

TEST_CASE("a duplicate username is refused")
{
	auth::user_db db{":memory:"};

	REQUIRE(db.create_user("alice", "Alice", auth::role::student, 0).has_value());

	const auto again = db.create_user("alice", "Alice Two", auth::role::admin, 0);
	REQUIRE_FALSE(again.has_value());
	CHECK(again.error() == auth::create_error::username_taken);

	// And the refusal did not half-create anything.
	CHECK(db.user_count() == 1);
	CHECK(db.find_user("alice")->user_role == auth::role::student);
}

TEST_CASE("an implausible username is refused")
{
	auth::user_db db{":memory:"};

	for(const auto* const bad: {"", "   ", "Alice", "al ice", "alice@example.com", "../etc/passwd"})
	{
		const auto result = db.create_user(bad, "Display", auth::role::student, 0);
		INFO("username: " << bad);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error() == auth::create_error::invalid_username);
	}

	CHECK(db.user_count() == 0);
}

TEST_CASE("manager_count counts only roles holding manage_users")
{
	auth::user_db db{":memory:"};

	db.create_user("student1", "S", auth::role::student, 0);
	db.create_user("parent1", "P", auth::role::parent, 0);
	db.create_user("mentor1", "M", auth::role::mentor, 0);
	CHECK(db.manager_count() == 0);

	db.create_user("coach1", "C", auth::role::coach, 0);
	CHECK(db.manager_count() == 1);

	db.create_user("admin1", "A", auth::role::admin, 0);
	CHECK(db.manager_count() == 2);
}

TEST_CASE("list_users is ordered by username")
{
	auth::user_db db{":memory:"};

	db.create_user("carol", "C", auth::role::student, 0);
	db.create_user("alice", "A", auth::role::student, 0);
	db.create_user("bob", "B", auth::role::student, 0);

	const auto users = db.list_users();
	REQUIRE(users.size() == 3);
	CHECK(users[0].username == "alice");
	CHECK(users[1].username == "bob");
	CHECK(users[2].username == "carol");
}

TEST_CASE("the auth domain is stamped so migrations can follow")
{
	auth::user_db db{":memory:"};
	CHECK(db.schema_version() >= 1);
}
```

- [ ] **Step 3: Register the test executable**

Add to `tests/CMakeLists.txt`:

```cmake
# test_user_db — accounts, credentials, tokens, and the guards on removal.
# OpenSSL::Crypto supplies RAND_bytes and EVP_sha256 for token handling.
add_executable(test_user_db test_user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_user_db PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_user_db PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_user_db)
```

- [ ] **Step 4: Run the test to verify it fails**

```bash
cmake -S . -B build && cmake --build build -j 2>&1 | tail -20
```

Expected: compile FAILS with `auth/user_db.hpp: No such file or directory`.

- [ ] **Step 5: Write the Dbo entity headers**

`src/auth/user.hpp`:

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// An account. There is deliberately no email column: nothing in this
// sub-project sends mail, and an email address is person-identifying data with
// no current use. When a second sign-in method arrives, its email lives on that
// method's own row, for display only.
struct user_record
{
	std::string   username;
	std::string   display_name;
	// Empty means no password set. That is a VALID state, not a broken one: an
	// account exists between creation and claim with no credential at all.
	// Ask user_db::has_usable_credential() rather than testing this directly.
	std::string   password_hash;
	// Stored as text, not an integer. The database gets read by hand — it is
	// currently the only way to read a contact submission — and 'mentor' is
	// legible where 2 is not. Unknown values are rejected at read.
	std::string   role_name;
	Wt::WDateTime created_at;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, username, "username");
		Wt::Dbo::field(a, display_name, "display_name");
		Wt::Dbo::field(a, password_hash, "password_hash");
		Wt::Dbo::field(a, role_name, "role_name");
		Wt::Dbo::field(a, created_at, "created_at");
	}
};
```

`src/auth/session_token.hpp`:

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// One signed-in browser. token_hash is the SHA-256 of a random value that
// exists in plaintext only in the user's cookie, so a database copy grants no
// sessions.
struct session_token_record
{
	std::string   token_hash;
	long long     user_id{0};
	Wt::WDateTime expires_at;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, token_hash, "token_hash");
		Wt::Dbo::field(a, user_id, "user_id");
		Wt::Dbo::field(a, expires_at, "expires_at");
	}
};
```

`src/auth/claim_token.hpp`:

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// A single-use invitation to finish setting up an account. Same hashing rule as
// session tokens: the raw value is printed or shown once and never stored.
//
// The row is deleted when a credential is actually established, not when the
// link is opened — so opening the link and abandoning it does not burn it.
struct claim_token_record
{
	std::string   token_hash;
	long long     user_id{0};
	Wt::WDateTime expires_at;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, token_hash, "token_hash");
		Wt::Dbo::field(a, user_id, "user_id");
		Wt::Dbo::field(a, expires_at, "expires_at");
	}
};
```

`src/auth/auth_event.hpp`:

```cpp
#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// An administrative act. Rows reference people by id and NEVER by name, so
// deleting an account removes the person's name from the database completely
// while leaving the history of what was done intact. A deleted user renders as
// "(deleted user)".
//
// event_type is drawn from a fixed vocabulary: created, claimed,
// password_changed, role_changed, deleted. Failed sign-ins go to the server
// log, not here — this is an audit trail of administrative acts and must not
// grow with traffic.
struct auth_event_record
{
	long long     actor_id{0}; // 0 = the system (e.g. --create-admin)
	long long     subject_id{0};
	std::string   event_type;
	Wt::WDateTime occurred_at;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, actor_id, "actor_id");
		Wt::Dbo::field(a, subject_id, "subject_id");
		Wt::Dbo::field(a, event_type, "event_type");
		Wt::Dbo::field(a, occurred_at, "occurred_at");
	}
};
```

`src/auth/session_data.hpp`:

```cpp
#pragma once

#include <string>

#include "role.hpp"

namespace auth
{
	// What one browser session knows about who is using it. Capabilities are
	// derived from the role at load time rather than stored, so a role change
	// cannot leave a stale capability set behind in the database.
	struct session_data
	{
		bool           logged_in{false};
		long long      user_id{0};
		std::string    username;
		std::string    display_name;
		role           user_role{role::student};
		capability_set capabilities{0};
	};
} // namespace auth
```

- [ ] **Step 6: Write `user_db.hpp`**

```cpp
#pragma once

#include <Wt/Dbo/Session.h>

#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "role.hpp"
#include "session_data.hpp"

namespace auth
{
	struct user_entry
	{
		long long   id{0};
		std::string username;
		std::string display_name;
		role        user_role{role::student};
		// False between creation and claim. Ask has_usable_credential() for the
		// real "can this person sign in?" question — that is the function a
		// second sign-in method extends.
		bool        has_password{false};
	};

	enum class create_error
	{
		none,
		username_taken,
		invalid_username,
	};

	struct created_account
	{
		long long   user_id{0};
		// Raw, returned once, never stored. Hand it over out-of-band.
		std::string claim_token;
	};

	// The only class that touches the auth tables.
	class user_db
	{
	public:
		explicit user_db(const std::string& db_path);

		// ── Provisioning ──────────────────────────────────────────────────────
		// Creates an account with no password and mints a claim token for it.
		// actor_id is the acting user, or 0 for the system (--create-admin).
		std::expected<created_account, create_error> create_user(const std::string& username,
		                                                         const std::string& display_name,
		                                                         role               user_role,
		                                                         long long          actor_id);

		// ── Reads ─────────────────────────────────────────────────────────────
		std::optional<user_entry> find_user(const std::string& username);
		std::optional<user_entry> find_user_by_id(long long user_id);
		std::vector<user_entry>   list_users(); // ordered by username
		std::size_t               user_count();
		// How many accounts hold manage_users. The last-manager guard reads this.
		std::size_t               manager_count();

		int schema_version();

	private:
		// Assumes the caller holds a transaction.
		std::optional<user_entry> entry_from_id_locked(long long user_id);
		void                      record_event_locked(long long          actor_id,
		                                              long long          subject_id,
		                                              const std::string& event_type);

		Wt::Dbo::Session m_dbo;
	};

	// Lowercase ASCII letters, digits, and '.', '-', '_'; 1-64 characters.
	// Usernames appear in URLs and in printed claim links, so anything needing
	// escaping is refused rather than encoded.
	bool valid_username(const std::string& username);
} // namespace auth
```

- [ ] **Step 7: Write `user_db.cpp`**

```cpp
#include "user_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <array>
#include <cctype>
#include <iostream>
#include <memory>
#include <stdexcept>

#include "auth_event.hpp"
#include "claim_token.hpp"
#include "db/migrator.hpp"
#include "session_token.hpp"
#include "user.hpp"

namespace
{
	constexpr int claim_token_days = 7;

	std::string to_hex(const unsigned char* bytes, std::size_t length)
	{
		static constexpr std::array<char, 16> digits{
		  '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};

		std::string out;
		out.reserve(length * 2);
		for(std::size_t i = 0; i < length; ++i)
		{
			out.push_back(digits[bytes[i] >> 4]);
			out.push_back(digits[bytes[i] & 0x0F]);
		}
		return out;
	}

	// 32 bytes of CSPRNG output, hex-encoded to 64 characters. Throwing on
	// failure is correct: a token generated from a failed RNG call would be
	// predictable, and returning one silently is worse than not serving.
	std::string random_token_hex()
	{
		std::array<unsigned char, 32> bytes{};
		if(RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1)
		{
			throw std::runtime_error{"auth: RAND_bytes failed; refusing to mint a predictable token"};
		}
		return to_hex(bytes.data(), bytes.size());
	}

	std::string sha256_hex(const std::string& input)
	{
		std::array<unsigned char, EVP_MAX_MD_SIZE> hash{};
		unsigned int                               length = 0;
		EVP_Digest(input.data(), input.size(), hash.data(), &length, EVP_sha256(), nullptr);
		return to_hex(hash.data(), length);
	}
} // namespace

namespace auth
{
	bool valid_username(const std::string& username)
	{
		if(username.empty() || username.size() > 64)
		{
			return false;
		}
		for(const unsigned char c: username)
		{
			const bool allowed = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
			if(!allowed)
			{
				return false;
			}
		}
		return true;
	}

	user_db::user_db(const std::string& db_path)
	{
		m_dbo.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
		m_dbo.mapClass<user_record>("auth_user");
		m_dbo.mapClass<session_token_record>("auth_session_token");
		m_dbo.mapClass<claim_token_record>("auth_claim_token");
		m_dbo.mapClass<auth_event_record>("auth_event");

		// db::migrator::run calls createTables() itself on a brand-new database
		// and stamps the baseline. Calling createTables() here first would hide
		// that, leaving the domain permanently at version 0 — see contact_db.
		db::migrator::run(m_dbo, "auth", {});
	}

	int user_db::schema_version()
	{
		return db::migrator::current_version(m_dbo, "auth");
	}

	std::optional<user_entry> user_db::entry_from_id_locked(long long user_id)
	{
		const auto r = m_dbo.find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!r)
		{
			return std::nullopt;
		}

		const auto parsed = role_from_string(r->role_name);
		if(!parsed.has_value())
		{
			// A role this build does not know about. Refusing to guess is the
			// point: coercing it to a default would silently change what this
			// person can do.
			std::cerr << "auth: user id " << user_id << " has unknown role '" << r->role_name
			          << "'; treating the account as unreadable\n";
			return std::nullopt;
		}

		user_entry entry;
		entry.id           = r.id();
		entry.username     = r->username;
		entry.display_name = r->display_name;
		entry.user_role    = *parsed;
		entry.has_password = !r->password_hash.empty();
		return entry;
	}

	void user_db::record_event_locked(long long actor_id, long long subject_id, const std::string& event_type)
	{
		auto e         = std::make_unique<auth_event_record>();
		e->actor_id    = actor_id;
		e->subject_id  = subject_id;
		e->event_type  = event_type;
		e->occurred_at = Wt::WDateTime::currentDateTime();
		m_dbo.add(std::move(e));
	}

	std::expected<created_account, create_error> user_db::create_user(const std::string& username,
	                                                                 const std::string& display_name,
	                                                                 role               user_role,
	                                                                 long long          actor_id)
	{
		if(!valid_username(username))
		{
			return std::unexpected{create_error::invalid_username};
		}

		Wt::Dbo::Transaction t{m_dbo};

		if(m_dbo.find<user_record>().where("username = ?").bind(username).resultValue())
		{
			return std::unexpected{create_error::username_taken};
		}

		auto u           = std::make_unique<user_record>();
		u->username      = username;
		u->display_name  = display_name;
		u->password_hash = ""; // set on claim, not here
		u->role_name     = std::string{to_string(user_role)};
		u->created_at    = Wt::WDateTime::currentDateTime();

		const auto ptr = m_dbo.add(std::move(u));
		// Flush so the auto-generated id is populated before the claim token
		// references it — Dbo only flushes before a query or a commit.
		m_dbo.flush();

		const auto raw     = random_token_hex();
		auto       token   = std::make_unique<claim_token_record>();
		token->token_hash  = sha256_hex(raw);
		token->user_id     = ptr.id();
		token->expires_at  = Wt::WDateTime::currentDateTime().addDays(claim_token_days);
		m_dbo.add(std::move(token));

		record_event_locked(actor_id, ptr.id(), "created");

		t.commit();

		return created_account{ptr.id(), raw};
	}

	std::optional<user_entry> user_db::find_user(const std::string& username)
	{
		Wt::Dbo::Transaction t{m_dbo};
		const auto           r = m_dbo.find<user_record>().where("username = ?").bind(username).resultValue();
		if(!r)
		{
			return std::nullopt;
		}
		return entry_from_id_locked(r.id());
	}

	std::optional<user_entry> user_db::find_user_by_id(long long user_id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		return entry_from_id_locked(user_id);
	}

	std::vector<user_entry> user_db::list_users()
	{
		Wt::Dbo::Transaction t{m_dbo};

		std::vector<user_entry> out;
		for(const auto& r: m_dbo.find<user_record>().orderBy("username").resultList())
		{
			if(auto entry = entry_from_id_locked(r.id()); entry.has_value())
			{
				out.push_back(std::move(*entry));
			}
		}
		return out;
	}

	std::size_t user_db::user_count()
	{
		Wt::Dbo::Transaction t{m_dbo};
		return static_cast<std::size_t>(m_dbo.find<user_record>().resultList().size());
	}

	std::size_t user_db::manager_count()
	{
		Wt::Dbo::Transaction t{m_dbo};

		std::size_t count = 0;
		for(const auto& r: m_dbo.find<user_record>().resultList())
		{
			const auto parsed = role_from_string(r->role_name);
			if(parsed.has_value() && can(capabilities_for(*parsed), capability::manage_users))
			{
				++count;
			}
		}
		return count;
	}
} // namespace auth
```

- [ ] **Step 8: Run the test to verify it passes**

```bash
cmake -S . -B build && cmake --build build -j && ctest --test-dir build -R test_user_db --output-on-failure
```

Expected: PASS, 9 test cases.

- [ ] **Step 9: Verify the tests can actually fail**

Two temporary breaks, one at a time:

1. In `create_user`, remove the `if(m_dbo.find<user_record>()...)` duplicate check. Expected: "a duplicate username is refused" FAILS.
2. In `manager_count`, drop the `can(...)` condition so every role counts. Expected: "manager_count counts only roles holding manage_users" FAILS.

Revert both.

- [ ] **Step 10: Commit**

```bash
git add CMakeLists.txt tests/CMakeLists.txt src/auth tests/test_user_db.cpp
git commit -m "feat(auth): add auth entities and user_db provisioning

Four Dbo tables on a new migrator domain, and the read surface over them.
Creating a user stores no password and mints a single-use claim token: the
raw value is returned once, and only its SHA-256 hash reaches the database.

Roles are stored as text and rejected rather than coerced when unreadable.
The database is inspected by hand, so 'mentor' beats 2 — and a corrupt row
that silently became 'student' would be a silent change of authority.

auth_event references people by id only, never by name, so deleting an
account can remove the name completely while leaving the history intact."
```

---

## Task 4: Claim redemption and the credential invariant

**Files:**
- Modify: `src/auth/user_db.hpp`, `src/auth/user_db.cpp`
- Test: `tests/test_user_db.cpp` (append)

**Interfaces:**
- Consumes: Task 3's `user_db`, Task 2's `check_password`.
- Produces: `auth::claim_error` (`none`, `invalid_token`, `weak_password`); `auth::claim_result { claim_error error; password_problem problem; long long user_id; }`; `user_db::claim_token_user(const std::string& raw_token) -> std::optional<long long>`; `user_db::redeem_claim(const std::string& raw_token, const std::string& password) -> claim_result`; `user_db::has_usable_credential(long long user_id) -> bool`; `user_db::mint_claim_token(long long user_id) -> std::optional<std::string>`.

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_user_db.cpp`:

```cpp
TEST_CASE("has_usable_credential is false before claim and true after")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice", auth::role::student, 0);
	REQUIRE(created.has_value());

	// This is the function a second sign-in method extends. Today it has one
	// term; when Google sign-in lands it gains "|| has_google_identity(id)".
	CHECK_FALSE(db.has_usable_credential(created->user_id));

	const auto result = db.redeem_claim(created->claim_token, "a-fine-passphrase");
	REQUIRE(result.error == auth::claim_error::none);
	CHECK(result.user_id == created->user_id);

	CHECK(db.has_usable_credential(created->user_id));
	CHECK(db.find_user("alice")->has_password);
}

TEST_CASE("removing a credential is refused while a password is the only one")
{
	// The guard is a real function, not a suppressed branch at the call site.
	// That is what makes the second sign-in method additive: enabling removal
	// means editing this body, not hunting for a disabled condition.
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice", auth::role::student, 0);
	REQUIRE(created.has_value());

	CHECK_FALSE(db.can_remove_credential(created->user_id));

	REQUIRE(db.redeem_claim(created->claim_token, "a-fine-passphrase").error == auth::claim_error::none);
	CHECK(db.has_usable_credential(created->user_id));
	// Still false with a password set: it is the ONLY credential.
	CHECK_FALSE(db.can_remove_credential(created->user_id));
}

TEST_CASE("a claim token is single use")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice", auth::role::student, 0);
	REQUIRE(created.has_value());

	REQUIRE(db.redeem_claim(created->claim_token, "a-fine-passphrase").error == auth::claim_error::none);

	const auto again = db.redeem_claim(created->claim_token, "another-passphrase");
	CHECK(again.error == auth::claim_error::invalid_token);
}

TEST_CASE("opening a claim link without finishing does not consume it")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice", auth::role::student, 0);
	REQUIRE(created.has_value());

	// The claim page calls this to decide whether to render the form. A member
	// who opens the link, gets distracted, and comes back tomorrow must still
	// be able to use it.
	CHECK(db.claim_token_user(created->claim_token) == created->user_id);
	CHECK(db.claim_token_user(created->claim_token) == created->user_id);

	CHECK(db.redeem_claim(created->claim_token, "a-fine-passphrase").error == auth::claim_error::none);
}

TEST_CASE("a rejected password does not consume the claim token either")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice", auth::role::student, 0);
	REQUIRE(created.has_value());

	const auto weak = db.redeem_claim(created->claim_token, "short");
	CHECK(weak.error == auth::claim_error::weak_password);
	CHECK(weak.problem == auth::password_problem::too_short);

	// Still unclaimed, and still usable.
	CHECK_FALSE(db.has_usable_credential(created->user_id));
	CHECK(db.redeem_claim(created->claim_token, "a-fine-passphrase").error == auth::claim_error::none);
}

TEST_CASE("the password policy applies at claim time")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice", auth::role::student, 0);
	REQUIRE(created.has_value());

	const auto contains = db.redeem_claim(created->claim_token, "alice-in-wonderland");
	CHECK(contains.error == auth::claim_error::weak_password);
	CHECK(contains.problem == auth::password_problem::contains_username);
}

TEST_CASE("an unknown claim token is refused")
{
	auth::user_db db{":memory:"};

	const std::string not_a_token(64, 'a');
	CHECK_FALSE(db.claim_token_user(not_a_token).has_value());
	CHECK(db.redeem_claim(not_a_token, "a-fine-passphrase").error == auth::claim_error::invalid_token);

	// Nothing is disclosed by shape either: an empty or malformed value takes
	// the same path as a well-formed one that simply does not exist.
	CHECK_FALSE(db.claim_token_user("").has_value());
	CHECK(db.redeem_claim("nonsense", "a-fine-passphrase").error == auth::claim_error::invalid_token);
}

TEST_CASE("minting a fresh claim token replaces the previous one")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice", auth::role::student, 0);
	REQUIRE(created.has_value());

	// This is the password-reset path: a coach mints a new link. The old one
	// must stop working, or a leaked first link would outlive the reset.
	const auto reminted = db.mint_claim_token(created->user_id);
	REQUIRE(reminted.has_value());
	CHECK(*reminted != created->claim_token);

	CHECK_FALSE(db.claim_token_user(created->claim_token).has_value());
	CHECK(db.claim_token_user(*reminted) == created->user_id);
}

TEST_CASE("minting a claim token for a missing user fails")
{
	auth::user_db db{":memory:"};
	CHECK_FALSE(db.mint_claim_token(4242).has_value());
}
```

- [ ] **Step 2: Run to verify it fails**

```bash
cmake --build build -j 2>&1 | tail -20
```

Expected: compile FAILS — `has_usable_credential`, `redeem_claim`, `claim_token_user`, `mint_claim_token` are not members of `auth::user_db`.

- [ ] **Step 3: Declare the new surface in `user_db.hpp`**

Add `#include "password_rules.hpp"` to the includes, and inside `namespace auth` before `class user_db`:

```cpp
	enum class claim_error
	{
		none,
		invalid_token,
		weak_password,
	};

	struct claim_result
	{
		claim_error      error{claim_error::none};
		// Meaningful only when error == weak_password.
		password_problem problem{password_problem::none};
		long long        user_id{0};
	};
```

And inside the class's public section, after the provisioning block:

```cpp
		// Replaces any existing claim token for this user, so a re-issued link
		// invalidates the previous one. nullopt if there is no such user.
		std::optional<std::string> mint_claim_token(long long user_id);

		// The user a valid, unexpired token belongs to. Does NOT consume it:
		// the claim page calls this to decide whether to render its form, and
		// opening a link without finishing must not burn it.
		std::optional<long long> claim_token_user(const std::string& raw_token);

		// Establish a password and consume the token. The token is consumed only
		// on success — a rejected password leaves the link usable.
		claim_result redeem_claim(const std::string& raw_token, const std::string& password);

		// "Can this person sign in?" — the question every caller should ask
		// instead of testing password_hash directly. Today it has one term.
		// A second sign-in method adds a term here and nowhere else.
		bool has_usable_credential(long long user_id);

		// True when removing the password would still leave the account a way
		// to sign in. With one credential type that is never true, so this
		// returns false unconditionally and the UI offers no removal control.
		//
		// It is a real function rather than a disabled branch at the call site
		// because that is what makes the second sign-in method additive:
		// enabling removal means editing this body and implementing
		// unset_password, not hunting for a suppressed condition in a widget.
		bool can_remove_credential(long long user_id);
```

And in the private section:

```cpp
		// The unexpired claim row for a raw token, or an unset ptr. Assumes the
		// caller holds a transaction.
		Wt::Dbo::ptr<claim_token_record> claim_row_locked(const std::string& raw_token);
```

This needs `#include "claim_token.hpp"` in the header.

- [ ] **Step 4: Implement in `user_db.cpp`**

Add `#include "password_rules.hpp"` and `#include <Wt/Auth/HashFunction.h>` to the includes, and these members:

```cpp
	Wt::Dbo::ptr<claim_token_record> user_db::claim_row_locked(const std::string& raw_token)
	{
		if(raw_token.empty())
		{
			return {};
		}

		const auto row =
		  m_dbo.find<claim_token_record>().where("token_hash = ?").bind(sha256_hex(raw_token)).resultValue();
		if(!row)
		{
			return {};
		}
		if(row->expires_at < Wt::WDateTime::currentDateTime())
		{
			return {};
		}
		return row;
	}

	std::optional<std::string> user_db::mint_claim_token(long long user_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		if(!m_dbo.find<user_record>().where("id = ?").bind(user_id).resultValue())
		{
			return std::nullopt;
		}

		// One live claim link per account. Re-issuing is the password-reset
		// path, and a reset that left the previous link working would not be
		// much of a reset.
		for(auto row: m_dbo.find<claim_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}

		const auto raw    = random_token_hex();
		auto       token  = std::make_unique<claim_token_record>();
		token->token_hash = sha256_hex(raw);
		token->user_id    = user_id;
		token->expires_at = Wt::WDateTime::currentDateTime().addDays(claim_token_days);
		m_dbo.add(std::move(token));

		t.commit();
		return raw;
	}

	std::optional<long long> user_db::claim_token_user(const std::string& raw_token)
	{
		Wt::Dbo::Transaction t{m_dbo};

		const auto row = claim_row_locked(raw_token);
		if(!row)
		{
			return std::nullopt;
		}
		return row->user_id;
	}

	claim_result user_db::redeem_claim(const std::string& raw_token, const std::string& password)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto row = claim_row_locked(raw_token);
		if(!row)
		{
			return claim_result{claim_error::invalid_token, password_problem::none, 0};
		}

		const auto user = m_dbo.find<user_record>().where("id = ?").bind(row->user_id).resultValue();
		if(!user)
		{
			// The account was deleted between minting and redemption.
			return claim_result{claim_error::invalid_token, password_problem::none, 0};
		}

		if(const auto problem = check_password(password, user->username); problem != password_problem::none)
		{
			// Deliberately before the token is consumed: a member who types a
			// too-short password must be able to try again on the same link.
			return claim_result{claim_error::weak_password, problem, 0};
		}

		const Wt::Auth::BCryptHashFunction bcrypt{12};
		user.modify()->password_hash = bcrypt.compute(password, "");

		const long long user_id = row->user_id;
		row.remove();

		record_event_locked(user_id, user_id, "claimed");

		t.commit();
		return claim_result{claim_error::none, password_problem::none, user_id};
	}

	bool user_db::has_usable_credential(long long user_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		const auto user = m_dbo.find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return false;
		}

		// One term today. When a second sign-in method lands, it adds a term
		// here — and every "can this person sign in?" caller picks it up
		// without changing.
		return !user->password_hash.empty();
	}

	bool user_db::can_remove_credential(long long /*user_id*/)
	{
		// A password is the only credential that exists, so removing it would
		// always leave the account unreachable. When a second method lands,
		// this becomes "more than one credential is present" — and
		// unset_password gets written behind it.
		return false;
	}
```

- [ ] **Step 5: Run to verify it passes**

```bash
cmake --build build -j && ctest --test-dir build -R test_user_db --output-on-failure
```

Expected: PASS, 17 test cases.

- [ ] **Step 6: Verify the tests can actually fail**

1. In `redeem_claim`, move `row.remove()` to before the `check_password` block. Expected: "a rejected password does not consume the claim token either" FAILS.
2. In `mint_claim_token`, remove the loop that deletes existing rows. Expected: "minting a fresh claim token replaces the previous one" FAILS.

Revert both.

- [ ] **Step 7: Commit**

```bash
git add src/auth/user_db.hpp src/auth/user_db.cpp tests/test_user_db.cpp
git commit -m "feat(auth): add claim redemption and has_usable_credential

The claim token is consumed only when a credential is actually established
— not when the link is opened, and not when the chosen password is
rejected. Both of those would strand a member behind a burnt link for
doing nothing wrong.

has_usable_credential() is the question callers should ask instead of
testing password_hash. It has one term today; a second sign-in method adds
a term there and nowhere else, which is what makes that work additive.

Re-minting replaces any existing token, because the reset path is a coach
issuing a fresh link and a reset that leaves the old link working is not
a reset."
```

---

## Task 5: Sign-in

**Files:**
- Modify: `src/auth/user_db.hpp`, `src/auth/user_db.cpp`
- Test: `tests/test_user_db.cpp` (append)

**Interfaces:**
- Consumes: Task 3's `user_db`, Task 4's `redeem_claim`.
- Produces: `user_db::authenticate(const std::string& username, const std::string& password, session_data& out) -> bool`; `user_db::load_session(long long user_id, session_data& out) -> bool`.

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_user_db.cpp` — add `#include <chrono>` at the top of the file:

```cpp
namespace
{
	// Create a user and finish their claim, so they can actually sign in.
	long long make_signed_up_user(auth::user_db&     db,
	                              const std::string& username,
	                              const std::string& display_name,
	                              auth::role         user_role,
	                              const std::string& password)
	{
		const auto created = db.create_user(username, display_name, user_role, 0);
		REQUIRE(created.has_value());
		REQUIRE(db.redeem_claim(created->claim_token, password).error == auth::claim_error::none);
		return created->user_id;
	}
} // namespace

TEST_CASE("a correct password signs the user in and fills the session")
{
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice Example", auth::role::coach, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));

	CHECK(session.logged_in);
	CHECK(session.user_id == id);
	CHECK(session.username == "alice");
	CHECK(session.display_name == "Alice Example");
	CHECK(session.user_role == auth::role::coach);

	// Capabilities are derived at load time, never stored, so a role change
	// cannot leave a stale capability set behind in the database.
	CHECK(auth::can(session.capabilities, auth::capability::manage_users));
}

TEST_CASE("a wrong password is refused and leaves the session untouched")
{
	auth::user_db db{":memory:"};
	make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	auth::session_data session;
	CHECK_FALSE(db.authenticate("alice", "not-the-password", session));
	CHECK_FALSE(session.logged_in);
	CHECK(session.user_id == 0);
}

TEST_CASE("an unclaimed account cannot sign in with an empty password")
{
	auth::user_db db{":memory:"};

	// Between creation and claim the stored hash is empty. If the verify path
	// treated an empty hash as "matches empty input", a brand-new account
	// would be signable-into by anyone who knew the username.
	const auto created = db.create_user("alice", "Alice", auth::role::admin, 0);
	REQUIRE(created.has_value());

	auth::session_data session;
	CHECK_FALSE(db.authenticate("alice", "", session));
	CHECK_FALSE(db.authenticate("alice", "anything", session));
	CHECK_FALSE(session.logged_in);
}

TEST_CASE("an unknown username is refused")
{
	auth::user_db db{":memory:"};

	auth::session_data session;
	CHECK_FALSE(db.authenticate("nobody", "a-fine-passphrase", session));
	CHECK_FALSE(session.logged_in);
}

TEST_CASE("an unknown username still pays the hashing cost")
{
	// The timing oracle this guards against: returning early for a username
	// that does not exist makes "no such user" measurably faster than "wrong
	// password", which discloses which usernames are real. altinf returns
	// early here; this is a deliberate departure from it.
	//
	// The bound is loose on purpose. bcrypt at cost 12 takes hundreds of
	// milliseconds and an early return takes microseconds, so the gap this
	// detects is orders of magnitude — a 50% floor is nowhere near the noise.
	auth::user_db db{":memory:"};
	make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	auth::session_data session;

	const auto start_known = std::chrono::steady_clock::now();
	db.authenticate("alice", "wrong-password-here", session);
	const auto known_elapsed = std::chrono::steady_clock::now() - start_known;

	const auto start_unknown = std::chrono::steady_clock::now();
	db.authenticate("no-such-user", "wrong-password-here", session);
	const auto unknown_elapsed = std::chrono::steady_clock::now() - start_unknown;

	CHECK(unknown_elapsed * 2 >= known_elapsed);
}

TEST_CASE("load_session fills a session without checking a password")
{
	// The path a restored cookie takes: the token was already verified, so
	// there is no password to check.
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.load_session(id, session));
	CHECK(session.logged_in);
	CHECK(session.username == "alice");
	CHECK(session.user_role == auth::role::mentor);
	CHECK_FALSE(auth::can(session.capabilities, auth::capability::manage_users));
}

TEST_CASE("load_session fails for a user that no longer exists")
{
	auth::user_db db{":memory:"};

	auth::session_data session;
	CHECK_FALSE(db.load_session(4242, session));
	CHECK_FALSE(session.logged_in);
}
```

- [ ] **Step 2: Run to verify it fails**

```bash
cmake --build build -j 2>&1 | tail -20
```

Expected: compile FAILS — `authenticate` and `load_session` are not members of `auth::user_db`.

- [ ] **Step 3: Declare in `user_db.hpp`**

In the public section, after the claim block:

```cpp
		// ── Sign-in ───────────────────────────────────────────────────────────
		// Fills `out` and returns true on success. On failure `out` is left
		// untouched. A wrong password and an unknown username are
		// indistinguishable to the caller AND take comparable time.
		bool authenticate(const std::string& username, const std::string& password, session_data& out);

		// Fill a session for an already-authenticated user — the path a restored
		// cookie takes. False if the user is gone.
		bool load_session(long long user_id, session_data& out);
```

In the private section:

```cpp
		// Populate `out` from a user id. Assumes the caller holds a transaction.
		bool fill_session_locked(long long user_id, session_data& out);
```

- [ ] **Step 4: Implement in `user_db.cpp`**

Add to the anonymous namespace:

```cpp
	// A real bcrypt hash of a value nobody can supply, verified against when the
	// username does not exist so the failure path costs the same as a genuine
	// wrong password. Computed once, lazily: bcrypt at cost 12 is expensive
	// enough that doing it per-request would itself be a denial-of-service
	// lever.
	const std::string& dummy_password_hash()
	{
		static const std::string hash = Wt::Auth::BCryptHashFunction{12}.compute(
		  "there is no account with this username", "");
		return hash;
	}
```

And the members:

```cpp
	bool user_db::fill_session_locked(long long user_id, session_data& out)
	{
		const auto entry = entry_from_id_locked(user_id);
		if(!entry.has_value())
		{
			return false;
		}

		out.logged_in    = true;
		out.user_id      = entry->id;
		out.username     = entry->username;
		out.display_name = entry->display_name;
		out.user_role    = entry->user_role;
		// Derived, never stored: a role change takes effect on the next load
		// rather than leaving a stale capability set in the database.
		out.capabilities = capabilities_for(entry->user_role);
		return true;
	}

	bool user_db::authenticate(const std::string& username, const std::string& password, session_data& out)
	{
		Wt::Dbo::Transaction t{m_dbo};

		const auto                        user = m_dbo.find<user_record>().where("username = ?").bind(username).resultValue();
		const Wt::Auth::BCryptHashFunction bcrypt{12};

		if(!user || user->password_hash.empty())
		{
			// Verify against a dummy hash rather than returning here. An early
			// return would make "no such user" and "no password set yet"
			// measurably faster than "wrong password", which tells an attacker
			// which usernames are real and which accounts are unclaimed.
			// The result is discarded — it can never be true.
			(void)bcrypt.verify(password, "", dummy_password_hash());
			return false;
		}

		if(!bcrypt.verify(password, "", user->password_hash))
		{
			return false;
		}

		return fill_session_locked(user.id(), out);
	}

	bool user_db::load_session(long long user_id, session_data& out)
	{
		Wt::Dbo::Transaction t{m_dbo};
		return fill_session_locked(user_id, out);
	}
```

- [ ] **Step 5: Run to verify it passes**

```bash
cmake --build build -j && ctest --test-dir build -R test_user_db --output-on-failure
```

Expected: PASS, 24 test cases. This suite now takes several seconds — bcrypt at cost 12 is deliberately slow.

- [ ] **Step 6: Verify the tests can actually fail**

1. Replace the dummy-hash block with a bare `return false;`. Expected: "an unknown username still pays the hashing cost" FAILS.
2. Remove the `|| user->password_hash.empty()` condition. Expected: "an unclaimed account cannot sign in with an empty password" FAILS (bcrypt verify against an empty hash must not succeed, but the guard is what makes that certain rather than incidental).

Revert both.

- [ ] **Step 7: Commit**

```bash
git add src/auth/user_db.hpp src/auth/user_db.cpp tests/test_user_db.cpp
git commit -m "feat(auth): add password sign-in

An unknown username, and an account whose claim link has not been used
yet, both verify against a dummy bcrypt hash instead of returning early.
altinf returns early there; the early return is a timing oracle that
discloses which usernames are real and which accounts are unclaimed, so
this deliberately departs from it.

Capabilities are derived from the role when a session is filled rather
than stored on it, so a role change cannot leave a stale capability set
behind."
```

---

## Task 6: Session tokens

**Files:**
- Modify: `src/auth/user_db.hpp`, `src/auth/user_db.cpp`
- Test: `tests/test_user_db.cpp` (append)

**Interfaces:**
- Consumes: Task 5's `fill_session_locked`.
- Produces: `auth::session_lifetime_days` (`int`, 14); `auth::claim_lifetime_days` (`int`, 7); `user_db::create_session_token(long long user_id, int lifetime_days = session_lifetime_days) -> std::string`; `user_db::verify_session_token(const std::string& raw_token, session_data& out) -> bool`; `user_db::delete_session_token(const std::string& raw_token) -> void`; `user_db::mint_claim_token(long long user_id, int lifetime_days = claim_lifetime_days) -> std::optional<std::string>` (parameter added to Task 4's signature).

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_user_db.cpp`:

```cpp
TEST_CASE("a session token round-trips into a filled session")
{
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::admin, "a-fine-passphrase");

	const auto raw = db.create_session_token(id);
	CHECK(raw.size() == 64);
	CHECK(raw.find_first_not_of("0123456789abcdef") == std::string::npos);

	auth::session_data session;
	REQUIRE(db.verify_session_token(raw, session));
	CHECK(session.logged_in);
	CHECK(session.user_id == id);
	CHECK(session.username == "alice");
	CHECK(auth::can(session.capabilities, auth::capability::manage_users));
}

TEST_CASE("two sign-ins get different session tokens")
{
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	// Signing in on a phone must not invalidate the session on a laptop, and
	// the two must not share a token.
	const auto first  = db.create_session_token(id);
	const auto second = db.create_session_token(id);
	CHECK(first != second);

	auth::session_data session;
	CHECK(db.verify_session_token(first, session));
	CHECK(db.verify_session_token(second, session));
}

TEST_CASE("an expired session token is refused")
{
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	// The lifetime is a parameter purely so this can be tested without waiting
	// fourteen days. Production always uses the default.
	const auto raw = db.create_session_token(id, -1);

	auth::session_data session;
	CHECK_FALSE(db.verify_session_token(raw, session));
	CHECK_FALSE(session.logged_in);
}

TEST_CASE("signing out deletes the row, not just the cookie")
{
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	const auto raw = db.create_session_token(id);
	auth::session_data session;
	REQUIRE(db.verify_session_token(raw, session));

	db.delete_session_token(raw);

	// A copied cookie stops working at sign-out rather than at expiry. If
	// sign-out only cleared the browser's copy, a stolen value would stay
	// valid for the rest of the fourteen days.
	auth::session_data after;
	CHECK_FALSE(db.verify_session_token(raw, after));
	CHECK_FALSE(after.logged_in);
}

TEST_CASE("deleting an unknown session token is harmless")
{
	auth::user_db db{":memory:"};
	CHECK_NOTHROW(db.delete_session_token(std::string(64, 'b')));
	CHECK_NOTHROW(db.delete_session_token(""));
}

TEST_CASE("an unknown or malformed session token is refused")
{
	auth::user_db db{":memory:"};

	auth::session_data session;
	CHECK_FALSE(db.verify_session_token(std::string(64, 'c'), session));
	CHECK_FALSE(db.verify_session_token("", session));
	CHECK_FALSE(db.verify_session_token("nonsense", session));
}

TEST_CASE("an expired claim token is refused")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice", auth::role::student, 0);
	REQUIRE(created.has_value());

	const auto expired = db.mint_claim_token(created->user_id, -1);
	REQUIRE(expired.has_value());

	CHECK_FALSE(db.claim_token_user(*expired).has_value());
	CHECK(db.redeem_claim(*expired, "a-fine-passphrase").error == auth::claim_error::invalid_token);
}
```

- [ ] **Step 2: Run to verify it fails**

```bash
cmake --build build -j 2>&1 | tail -20
```

Expected: compile FAILS — `create_session_token`, `verify_session_token`, `delete_session_token` are not members, and `mint_claim_token` takes one argument.

- [ ] **Step 3: Declare in `user_db.hpp`**

Near the top of `namespace auth`, beside the other constants:

```cpp
	// Absolute, with no sliding renewal. Deliberately shorter than the 30 days
	// altinf uses: these are high-school students, frequently on shared school
	// computers.
	inline constexpr int session_lifetime_days = 14;

	// Long enough for a member to get to a computer, short enough that a link
	// handed over and forgotten does not stay live for a season.
	inline constexpr int claim_lifetime_days = 7;
```

Change the `mint_claim_token` declaration to:

```cpp
		// `lifetime_days` exists so expiry is testable without waiting a week;
		// every production caller takes the default.
		std::optional<std::string> mint_claim_token(long long user_id, int lifetime_days = claim_lifetime_days);
```

And add to the public section:

```cpp
		// ── Sessions ──────────────────────────────────────────────────────────
		// Returns the raw token to put in the cookie; stores only its SHA-256.
		// `lifetime_days` exists for the same testing reason as above.
		std::string create_session_token(long long user_id, int lifetime_days = session_lifetime_days);

		bool verify_session_token(const std::string& raw_token, session_data& out);

		// Sign-out. Deletes the stored row, so a copied cookie dies here rather
		// than at expiry. Silently does nothing for an unknown token.
		void delete_session_token(const std::string& raw_token);
```

- [ ] **Step 4: Implement in `user_db.cpp`**

Remove the now-unused `constexpr int claim_token_days = 7;` from the anonymous namespace, and in `create_user` change the claim expiry line to use the new constant:

```cpp
		token->expires_at  = Wt::WDateTime::currentDateTime().addDays(claim_lifetime_days);
```

Update `mint_claim_token`'s signature and expiry line:

```cpp
	std::optional<std::string> user_db::mint_claim_token(long long user_id, int lifetime_days)
	{
		// ... unchanged body, except:
		token->expires_at = Wt::WDateTime::currentDateTime().addDays(lifetime_days);
```

Then add:

```cpp
	std::string user_db::create_session_token(long long user_id, int lifetime_days)
	{
		Wt::Dbo::Transaction t{m_dbo};

		const auto raw    = random_token_hex();
		auto       token  = std::make_unique<session_token_record>();
		token->token_hash = sha256_hex(raw);
		token->user_id    = user_id;
		token->expires_at = Wt::WDateTime::currentDateTime().addDays(lifetime_days);
		m_dbo.add(std::move(token));

		t.commit();
		return raw;
	}

	bool user_db::verify_session_token(const std::string& raw_token, session_data& out)
	{
		if(raw_token.empty())
		{
			return false;
		}

		Wt::Dbo::Transaction t{m_dbo};

		const auto row =
		  m_dbo.find<session_token_record>().where("token_hash = ?").bind(sha256_hex(raw_token)).resultValue();
		if(!row || row->expires_at < Wt::WDateTime::currentDateTime())
		{
			return false;
		}

		return fill_session_locked(row->user_id, out);
	}

	void user_db::delete_session_token(const std::string& raw_token)
	{
		if(raw_token.empty())
		{
			return;
		}

		Wt::Dbo::Transaction t{m_dbo};

		auto row = m_dbo.find<session_token_record>().where("token_hash = ?").bind(sha256_hex(raw_token)).resultValue();
		if(row)
		{
			row.remove();
		}
		t.commit();
	}
```

- [ ] **Step 5: Run to verify it passes**

```bash
cmake --build build -j && ctest --test-dir build -R test_user_db --output-on-failure
```

Expected: PASS, 31 test cases.

- [ ] **Step 6: Verify the tests can actually fail**

1. In `verify_session_token`, drop the `|| row->expires_at < ...` condition. Expected: "an expired session token is refused" FAILS.
2. In `delete_session_token`, replace `row.remove()` with nothing. Expected: "signing out deletes the row, not just the cookie" FAILS.

Revert both.

- [ ] **Step 7: Commit**

```bash
git add src/auth/user_db.hpp src/auth/user_db.cpp tests/test_user_db.cpp
git commit -m "feat(auth): add session tokens

Fourteen days, absolute, no sliding renewal — deliberately shorter than
altinf's thirty, because these are high-school students on shared school
computers.

Sign-out deletes the stored row rather than only clearing the browser's
copy, so a cookie that has been copied stops working at sign-out instead
of surviving the rest of the fortnight.

Both token lifetimes become parameters defaulting to the constants, purely
so expiry is testable without waiting a week."
```

---

## Task 7: Role changes, removal, and the guards

**Files:**
- Modify: `src/auth/user_db.hpp`, `src/auth/user_db.cpp`
- Test: `tests/test_user_db.cpp` (append)

**Interfaces:**
- Consumes: Tasks 3–6.
- Produces: `auth::admin_error` (`none`, `not_found`, `self_removal`, `last_manager`); `auth::auth_event_entry { long long actor_id; long long subject_id; std::string event_type; Wt::WDateTime occurred_at; }`; `user_db::change_role(long long user_id, role new_role, long long actor_id) -> admin_error`; `user_db::remove_user(long long user_id, long long actor_id) -> admin_error`; `user_db::events_for(long long subject_id) -> std::vector<auth_event_entry>`; `user_db::session_token_count() -> std::size_t`; `user_db::claim_token_count() -> std::size_t`.

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_user_db.cpp`:

```cpp
TEST_CASE("changing a role changes what the next session can do")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    id       = make_signed_up_user(db, "alice", "Alice", auth::role::student, "another-passphrase");

	CHECK(db.change_role(id, auth::role::coach, admin_id) == auth::admin_error::none);

	auth::session_data session;
	REQUIRE(db.load_session(id, session));
	CHECK(session.user_role == auth::role::coach);
	CHECK(auth::can(session.capabilities, auth::capability::manage_users));
}

TEST_CASE("changing the role of a missing user fails")
{
	auth::user_db db{":memory:"};
	CHECK(db.change_role(4242, auth::role::coach, 0) == auth::admin_error::not_found);
}

TEST_CASE("the last manage_users holder cannot be demoted")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");

	// Demoting the only account that can administer accounts leaves the site
	// with no way back in short of database surgery.
	CHECK(db.change_role(admin_id, auth::role::mentor, admin_id) == auth::admin_error::last_manager);
	CHECK(db.find_user("root")->user_role == auth::role::admin);

	// With a second manager present it is allowed.
	const auto coach_id = make_signed_up_user(db, "coach", "Coach", auth::role::coach, "another-passphrase");
	CHECK(db.manager_count() == 2);
	CHECK(db.change_role(admin_id, auth::role::mentor, coach_id) == auth::admin_error::none);
	CHECK(db.manager_count() == 1);
}

TEST_CASE("promoting the last manager to another managing role is allowed")
{
	// The guard is about the COUNT of managers, not about the identity of the
	// role. Coach -> admin keeps one manager and must not be refused.
	auth::user_db db{":memory:"};
	const auto    coach_id = make_signed_up_user(db, "coach", "Coach", auth::role::coach, "a-fine-passphrase");

	CHECK(db.change_role(coach_id, auth::role::admin, coach_id) == auth::admin_error::none);
	CHECK(db.find_user("coach")->user_role == auth::role::admin);
}

TEST_CASE("removing a user removes their tokens too")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    id       = make_signed_up_user(db, "alice", "Alice", auth::role::student, "another-passphrase");

	const auto session_raw = db.create_session_token(id);
	REQUIRE(db.mint_claim_token(id).has_value());
	REQUIRE(db.session_token_count() == 1);
	REQUIRE(db.claim_token_count() == 1);

	CHECK(db.remove_user(id, admin_id) == auth::admin_error::none);

	CHECK_FALSE(db.find_user("alice").has_value());
	CHECK(db.session_token_count() == 0);
	CHECK(db.claim_token_count() == 0);

	// Their live session dies with them.
	auth::session_data session;
	CHECK_FALSE(db.verify_session_token(session_raw, session));
}

TEST_CASE("removal keeps the audit trail but not the name")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    id       = make_signed_up_user(db, "alice", "Alice Example", auth::role::student, "another-passphrase");

	REQUIRE(db.remove_user(id, admin_id) == auth::admin_error::none);

	// The history of what was done survives and still names the actor by id.
	const auto events = db.events_for(id);
	REQUIRE_FALSE(events.empty());
	CHECK(events.back().event_type == "deleted");
	CHECK(events.back().actor_id == admin_id);

	// But nothing in it holds the removed person's name. This is the
	// account-side half of the takedown guarantee the media manifest already
	// makes for staff and alumni.
	for(const auto& e: events)
	{
		CHECK(e.event_type.find("Alice") == std::string::npos);
		CHECK(e.event_type.find("alice") == std::string::npos);
	}
	CHECK_FALSE(db.find_user_by_id(id).has_value());
}

TEST_CASE("a user cannot remove their own account")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    id       = make_signed_up_user(db, "alice", "Alice", auth::role::student, "another-passphrase");

	// Removal is always someone else's act. That prevents an admin locking
	// the site out, and it makes the path identical to the one a member
	// already uses to ask for their photo or alumni entry to be removed.
	CHECK(db.remove_user(id, id) == auth::admin_error::self_removal);
	CHECK(db.find_user("alice").has_value());

	CHECK(db.remove_user(admin_id, admin_id) == auth::admin_error::self_removal);
	CHECK(db.find_user("root").has_value());
}

TEST_CASE("the last manage_users holder cannot be removed")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    coach_id = make_signed_up_user(db, "coach", "Coach", auth::role::coach, "another-passphrase");

	CHECK(db.remove_user(admin_id, coach_id) == auth::admin_error::none);
	CHECK(db.manager_count() == 1);

	// Now `coach` is the only one left, and nobody else can remove them.
	const auto other_id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "third-passphrase");
	CHECK(db.remove_user(coach_id, other_id) == auth::admin_error::last_manager);
	CHECK(db.find_user("coach").has_value());
}

TEST_CASE("removing a missing user fails")
{
	auth::user_db db{":memory:"};
	CHECK(db.remove_user(4242, 1) == auth::admin_error::not_found);
}

TEST_CASE("the audit trail records creation, claim and role change in order")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");

	const auto created = db.create_user("alice", "Alice", auth::role::student, admin_id);
	REQUIRE(created.has_value());
	REQUIRE(db.redeem_claim(created->claim_token, "another-passphrase").error == auth::claim_error::none);
	REQUIRE(db.change_role(created->user_id, auth::role::mentor, admin_id) == auth::admin_error::none);

	const auto events = db.events_for(created->user_id);
	REQUIRE(events.size() == 3);
	CHECK(events[0].event_type == "created");
	CHECK(events[0].actor_id == admin_id);
	CHECK(events[1].event_type == "claimed");
	// A claim is the member's own act, so they are their own actor.
	CHECK(events[1].actor_id == created->user_id);
	CHECK(events[2].event_type == "role_changed");
	CHECK(events[2].actor_id == admin_id);
}
```

- [ ] **Step 2: Run to verify it fails**

```bash
cmake --build build -j 2>&1 | tail -20
```

Expected: compile FAILS — `admin_error`, `change_role`, `remove_user`, `events_for`, `session_token_count`, `claim_token_count` are undeclared.

- [ ] **Step 3: Declare in `user_db.hpp`**

Add `#include <Wt/WDateTime.h>` and, inside `namespace auth` before the class:

```cpp
	enum class admin_error
	{
		none,
		not_found,
		// Removal is always someone else's act.
		self_removal,
		// Would leave nobody able to administer accounts.
		last_manager,
	};

	// One administrative act. Actors and subjects are ids, never names, so a
	// removed account leaves no trace of who it belonged to.
	struct auth_event_entry
	{
		long long     actor_id{0};
		long long     subject_id{0};
		std::string   event_type;
		Wt::WDateTime occurred_at;
	};
```

In the public section:

```cpp
		// ── Administration ────────────────────────────────────────────────────
		admin_error change_role(long long user_id, role new_role, long long actor_id);

		// Hard delete: the user row, its session tokens, and its claim tokens,
		// in one transaction. auth_event rows survive and reference ids only.
		admin_error remove_user(long long user_id, long long actor_id);

		// Oldest first.
		std::vector<auth_event_entry> events_for(long long subject_id);

		// Present for tests and for operational inspection.
		std::size_t session_token_count();
		std::size_t claim_token_count();
```

In the private section:

```cpp
		// How many accounts hold manage_users, ignoring `excluding_user_id`
		// (pass 0 to count all). Assumes the caller holds a transaction.
		std::size_t manager_count_locked(long long excluding_user_id);
```

- [ ] **Step 4: Implement in `user_db.cpp`**

Refactor `manager_count()` to share the locked helper, then add the rest:

```cpp
	std::size_t user_db::manager_count_locked(long long excluding_user_id)
	{
		std::size_t count = 0;
		for(const auto& r: m_dbo.find<user_record>().resultList())
		{
			if(r.id() == excluding_user_id)
			{
				continue;
			}
			const auto parsed = role_from_string(r->role_name);
			if(parsed.has_value() && can(capabilities_for(*parsed), capability::manage_users))
			{
				++count;
			}
		}
		return count;
	}

	std::size_t user_db::manager_count()
	{
		Wt::Dbo::Transaction t{m_dbo};
		return manager_count_locked(0);
	}

	admin_error user_db::change_role(long long user_id, role new_role, long long actor_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto user = m_dbo.find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return admin_error::not_found;
		}

		const bool keeps_managing = can(capabilities_for(new_role), capability::manage_users);
		// The guard is about how many managers remain, not about which role is
		// being left: coach -> admin keeps the count and must be allowed.
		if(!keeps_managing && manager_count_locked(user_id) == 0)
		{
			return admin_error::last_manager;
		}

		user.modify()->role_name = std::string{to_string(new_role)};
		record_event_locked(actor_id, user_id, "role_changed");

		t.commit();
		return admin_error::none;
	}

	admin_error user_db::remove_user(long long user_id, long long actor_id)
	{
		// Checked before anything else: an admin who deletes themselves takes
		// the site's last way in with them, and a member who wants to be gone
		// asks a coach — the same path they already use for a photo or an
		// alumni entry.
		if(user_id == actor_id)
		{
			return admin_error::self_removal;
		}

		Wt::Dbo::Transaction t{m_dbo};

		auto user = m_dbo.find<user_record>().where("id = ?").bind(user_id).resultValue();
		if(!user)
		{
			return admin_error::not_found;
		}

		const auto parsed = role_from_string(user->role_name);
		const bool manages =
		  parsed.has_value() && can(capabilities_for(*parsed), capability::manage_users);
		if(manages && manager_count_locked(user_id) == 0)
		{
			return admin_error::last_manager;
		}

		for(auto row: m_dbo.find<session_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}
		for(auto row: m_dbo.find<claim_token_record>().where("user_id = ?").bind(user_id).resultList())
		{
			row.remove();
		}

		user.remove();

		// Recorded after the removal and by id only. The trail keeps what was
		// done; it deliberately keeps nothing about who it was done to.
		record_event_locked(actor_id, user_id, "deleted");

		t.commit();
		return admin_error::none;
	}

	std::vector<auth_event_entry> user_db::events_for(long long subject_id)
	{
		Wt::Dbo::Transaction t{m_dbo};

		std::vector<auth_event_entry> out;
		for(const auto& r:
		    m_dbo.find<auth_event_record>().where("subject_id = ?").bind(subject_id).orderBy("id").resultList())
		{
			auth_event_entry entry;
			entry.actor_id    = r->actor_id;
			entry.subject_id  = r->subject_id;
			entry.event_type  = r->event_type;
			entry.occurred_at = r->occurred_at;
			out.push_back(std::move(entry));
		}
		return out;
	}

	std::size_t user_db::session_token_count()
	{
		Wt::Dbo::Transaction t{m_dbo};
		return static_cast<std::size_t>(m_dbo.find<session_token_record>().resultList().size());
	}

	std::size_t user_db::claim_token_count()
	{
		Wt::Dbo::Transaction t{m_dbo};
		return static_cast<std::size_t>(m_dbo.find<claim_token_record>().resultList().size());
	}
```

- [ ] **Step 5: Run to verify it passes**

```bash
cmake --build build -j && ctest --test-dir build -R test_user_db --output-on-failure
```

Expected: PASS, 41 test cases.

- [ ] **Step 6: Verify the tests can actually fail**

Three temporary breaks, one at a time:

1. Remove the `if(user_id == actor_id)` guard. Expected: "a user cannot remove their own account" FAILS.
2. Change `manager_count_locked(user_id)` to `manager_count_locked(0)` in `change_role`. Expected: "the last manage_users holder cannot be demoted" FAILS — the excluded-self version is what makes the count mean "remaining".
3. Remove the session-token deletion loop in `remove_user`. Expected: "removing a user removes their tokens too" FAILS.

Revert all three.

- [ ] **Step 7: Commit**

```bash
git add src/auth/user_db.hpp src/auth/user_db.cpp tests/test_user_db.cpp
git commit -m "feat(auth): add role changes, hard delete, and the lockout guards

Removal is a hard delete of the user row and every token belonging to it,
in one transaction. auth_event rows survive and reference ids only, so a
graduating student who asks to be removed is removed — the account-side
half of the guarantee the media manifest already makes for staff and
alumni.

Two acts are refused because both can leave the site with no way back in:
deleting your own account, and demoting or deleting the last account
holding manage_users. The second counts remaining managers rather than
inspecting the role being left, so coach -> admin is allowed."
```

---

## Task 8: The rate limiter stops leaking

`docs/known-issues.md` records that `rate_limiter` never evicts empty deques, growing one map entry per distinct IP forever. Sign-in is about to become a second consumer with a much higher call rate, so this stops being deferred debt.

**Files:**
- Modify: `src/contact/contact_guard.hpp`, `src/contact/contact_guard.cpp`
- Test: `tests/test_contact_guard.cpp` (append)

**Interfaces:**
- Consumes: nothing new.
- Produces: `contact::rate_limiter::tracked_keys() -> std::size_t`.

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_contact_guard.cpp`:

```cpp
TEST_CASE("the limiter forgets addresses that have gone quiet")
{
	// Without eviction this map grows by one entry per distinct address and
	// never shrinks. The site is meant to run for months, and sign-in is a far
	// busier caller than the contact form ever was.
	contact::rate_limiter limiter{5};

	constexpr long long hour = 3600LL * 1000;
	constexpr long long t0   = 1'000'000'000;

	for(int i = 0; i < 100; ++i)
	{
		limiter.allow("198.51.100." + std::to_string(i), t0);
	}
	CHECK(limiter.tracked_keys() == 100);

	// Two hours later a single new address arrives. The hundred stale entries
	// are gone by the time it is recorded.
	limiter.allow("203.0.113.1", t0 + (2 * hour));
	CHECK(limiter.tracked_keys() == 1);
}

TEST_CASE("a sweep does not forget an address that is still inside its window")
{
	contact::rate_limiter limiter{5};

	constexpr long long hour = 3600LL * 1000;
	constexpr long long t0   = 1'000'000'000;

	limiter.allow("198.51.100.1", t0);
	// Just over an hour later a sweep is due: .1's only attempt has aged out,
	// but .2's is being recorded right now and must survive it.
	limiter.allow("198.51.100.2", t0 + hour + 1);
	CHECK(limiter.tracked_keys() == 1);

	// And the surviving address still counts against its cap — an eviction
	// that quietly reset someone's counter would be a way around the limit.
	for(int i = 0; i < 4; ++i)
	{
		CHECK(limiter.allow("198.51.100.2", t0 + hour + 2 + i));
	}
	CHECK_FALSE(limiter.allow("198.51.100.2", t0 + hour + 10));
}
```

- [ ] **Step 2: Run to verify it fails**

```bash
cmake --build build -j 2>&1 | tail -20
```

Expected: compile FAILS — `tracked_keys` is not a member of `contact::rate_limiter`.

- [ ] **Step 3: Declare in `contact_guard.hpp`**

Replace the class body's public and private sections with:

```cpp
	public:
		explicit rate_limiter(int max_per_hour);

		// Records the attempt and reports whether it is within the cap.
		// Thread-safe.
		bool allow(const std::string& ip, long long now_ms);

		// How many distinct keys are currently tracked. Present so the eviction
		// below is testable — an unbounded map is invisible from allow() alone.
		std::size_t tracked_keys() const;

	private:
		// Drop keys whose attempts have all aged out. Runs at most once an hour,
		// so the O(n) pass is amortised to nothing; without it the map grows by
		// one entry per distinct address and never shrinks, and this process is
		// meant to run for months. Assumes the caller holds the lock.
		void sweep_locked(long long now_ms);

		int                                                    m_max_per_hour;
		mutable std::mutex                                     m_mutex;
		long long                                              m_last_sweep_ms{0};
		std::unordered_map<std::string, std::deque<long long>> m_attempts;
```

Note `m_mutex` becomes `mutable` so `tracked_keys()` can be `const`.

- [ ] **Step 4: Implement in `contact_guard.cpp`**

Replace `allow` and add the two new members:

```cpp
	void rate_limiter::sweep_locked(long long now_ms)
	{
		if(now_ms - m_last_sweep_ms < an_hour_ms)
		{
			return;
		}
		m_last_sweep_ms = now_ms;

		for(auto it = m_attempts.begin(); it != m_attempts.end();)
		{
			auto& attempts = it->second;
			while(!attempts.empty() && now_ms - attempts.front() >= an_hour_ms)
			{
				attempts.pop_front();
			}
			it = attempts.empty() ? m_attempts.erase(it) : std::next(it);
		}
	}

	bool rate_limiter::allow(const std::string& ip, long long now_ms)
	{
		// Called concurrently from Wt's request threads — see the header.
		const std::scoped_lock guard{m_mutex};

		sweep_locked(now_ms);

		auto& attempts = m_attempts[ip];

		while(!attempts.empty() && now_ms - attempts.front() >= an_hour_ms)
		{
			attempts.pop_front();
		}

		if(static_cast<int>(attempts.size()) >= m_max_per_hour)
		{
			return false;
		}

		attempts.push_back(now_ms);
		return true;
	}

	std::size_t rate_limiter::tracked_keys() const
	{
		const std::scoped_lock guard{m_mutex};
		return m_attempts.size();
	}
```

Add `#include <iterator>` for `std::next`.

- [ ] **Step 5: Run to verify it passes**

```bash
cmake --build build -j && ctest --test-dir build -R test_contact_guard --output-on-failure
```

Expected: PASS, including the pre-existing concurrency test.

- [ ] **Step 6: Verify the tests can actually fail**

Change `it = attempts.empty() ? m_attempts.erase(it) : std::next(it);` to `it = std::next(it);`.

Expected: "the limiter forgets addresses that have gone quiet" FAILS. Revert.

- [ ] **Step 7: Commit**

```bash
git add src/contact/contact_guard.hpp src/contact/contact_guard.cpp tests/test_contact_guard.cpp
git commit -m "fix(contact): evict rate-limiter entries that have gone quiet

known-issues records this as slow, deferred growth: one map entry per
distinct address, forever. Sign-in is about to become a second consumer
with a far higher call rate, so it stops being deferrable.

The sweep runs at most once an hour, which amortises the O(n) pass to
nothing, and it prunes before deciding rather than dropping live counters
— an eviction that reset someone's counter would be a way around the cap
rather than a fix."
```

---

## Task 9: `render_context`

`render_section()` already takes six parameters. Auth would make it eight. This bundles them so sub-project 3 adds a dependency without another signature change.

**Files:**
- Create: `src/widgets/render_context.hpp`
- Modify: `src/widgets/section_renderers.hpp`, `src/widgets/section_renderers.cpp`
- Modify: `src/pages/content_page.hpp`, `src/pages/content_page.cpp`
- Modify: `src/northtown_app.cpp`
- Modify: `tests/CMakeLists.txt` (test_contact_form_section gains no new sources; only call sites change)

**Interfaces:**
- Consumes: `auth::user_db`, `auth::session_data` (Tasks 3–7).
- Produces: `struct render_context`; `render_section(const section_entry&, const render_context&) -> std::unique_ptr<Wt::WWidget>`; `content_page(const page_entry&, const render_context&)`.

This task is a pure refactor: no behaviour changes and no new tests. The existing suite passing unchanged **is** the test.

- [ ] **Step 1: Create `src/widgets/render_context.hpp`**

```cpp
#pragma once

#include <functional>
#include <string>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_db.hpp"
#include "contact/contact_guard.hpp"
#include "content/content_db.hpp"
#include "media/media_db.hpp"

// Everything a section renderer might need, in one place.
//
// This exists because render_section() had six parameters and auth would have
// made it eight. Bundling them means a renderer that needs nothing new is
// untouched when a dependency is added, and sub-project 3 can add one without
// another signature change across every call site.
//
// Holds references: it is built on the stack by the page controller and lives
// only for the duration of the render.
struct render_context
{
	content_db&           content;
	media_db&             media;
	contact_db&           contact_store;
	contact::rate_limiter& contact_limiter;
	auth::user_db&        users;
	// The viewer's session. Mutable because signing in and out through the
	// members gate updates it in place.
	auth::session_data&   session;
	contact::rate_limiter& login_limiter;
	std::string           source_ip;

	// Called with the raw session token when a sign-in succeeds, so the
	// application can set the cookie. Widgets do not touch cookies themselves —
	// that keeps them constructible in a test without a live WApplication.
	std::function<void(const std::string& raw_session_token)> on_signed_in;

	// Called on sign-out, so the application can clear the cookie.
	std::function<void()> on_signed_out;
};
```

- [ ] **Step 2: Change `section_renderers.hpp`**

Replace the declaration with:

```cpp
#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "content/page.hpp"
#include "render_context.hpp"

// Maps section_entry::type to a widget. Adding a section type means adding a
// renderer here — page controllers never change.
//
// Known types: "hero", "text", "cards", "gallery", "schedule", "upcoming",
// "alumni", "staff", "sponsors", "contact_form", "members_gate". An unknown
// type renders nothing and logs, so a bad fixture value degrades to a missing
// section rather than a broken page.
std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, const render_context& ctx);
```

- [ ] **Step 3: Change `section_renderers.cpp`**

Change the function signature and the four call sites that used the individual parameters:

```cpp
std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, const render_context& ctx)
{
	if(section.type == "hero")
	{
		return render_hero(section, ctx.media);
	}
	if(section.type == "text")
	{
		return render_text(section, ctx.media);
	}
	if(section.type == "cards")
	{
		return render_cards(section, ctx.media);
	}
	if(section.type == "gallery")
	{
		return render_gallery(section, ctx.media);
	}
	if(section.type == "schedule" || section.type == "upcoming")
	{
		return make_schedule_section(section, ctx.content);
	}
	if(section.type == "alumni")
	{
		return make_alumni_section(section, ctx.media);
	}
	if(section.type == "staff")
	{
		return make_staff_section(section, ctx.media);
	}
	if(section.type == "sponsors")
	{
		return make_sponsors_section(section, ctx.content, ctx.media);
	}
	if(section.type == "contact_form")
	{
		return make_contact_form_section(section, ctx.contact_store, ctx.contact_limiter, ctx.source_ip);
	}

	std::cerr << "content: unknown section type '" << section.type << "' on page_id " << section.page_id << "\n";
	return nullptr;
}
```

The private `render_*` helpers keep taking `media_db&` — they need one dependency each, and handing them the whole context would be the opposite of the point.

- [ ] **Step 4: Change `content_page.hpp` and `.cpp`**

Header:

```cpp
#pragma once

#include <Wt/WContainerWidget.h>

#include "content/page.hpp"
#include "widgets/render_context.hpp"

// One route's rendered content: the h1, then its sections in order.
class content_page: public Wt::WContainerWidget
{
public:
	content_page(const page_entry& page, const render_context& ctx);
};
```

Implementation:

```cpp
#include "content_page.hpp"

#include <Wt/WText.h>

#include "widgets/section_renderers.hpp"

content_page::content_page(const page_entry& page, const render_context& ctx)
{
	// Exactly one h1 per page, and it is the page title.
	auto* const heading = addNew<Wt::WText>(page.title);
	heading->setInline(false);
	heading->setHtmlTagName("h1");
	heading->setStyleClass("page-title");

	for(const auto& section: ctx.content.load_sections(page.id))
	{
		if(auto widget = render_section(section, ctx); widget)
		{
			addWidget(std::move(widget));
		}
	}
}
```

- [ ] **Step 5: Update `northtown_app.cpp`**

`northtown_app` does not own a `user_db` or `session_data` yet — Task 12 adds them. For now, add the members so the context can be built, without any cookie handling.

In `northtown_app.hpp`, add `#include "auth/user_db.hpp"` and these members:

```cpp
	std::unique_ptr<auth::user_db> m_users;
	auth::session_data             m_session;
	// Sign-in attempts, capped per-IP and per-username. Shared across sessions
	// for the same reason the contact limiter is.
	static contact::rate_limiter&  shared_login_limiter();
	// Built fresh per render so it always reflects the current session.
	render_context                 make_render_context();
```

plus `#include "widgets/render_context.hpp"`.

In `northtown_app.cpp`, construct `m_users` in the initialiser list alongside the others, add the limiter accessor beside `shared_limiter()`:

```cpp
	// Sign-in attempts. A separate limiter from the contact form's: different
	// cap, and mixing them would let contact spam lock out sign-in.
	contact::rate_limiter& shared_login_limiter_impl()
	{
		static contact::rate_limiter limiter{10};
		return limiter;
	}
```

and add:

```cpp
contact::rate_limiter& northtown_app::shared_login_limiter()
{
	return shared_login_limiter_impl();
}

render_context northtown_app::make_render_context()
{
	return render_context{*m_content,
	                      *m_media,
	                      *m_contact,
	                      shared_limiter(),
	                      *m_users,
	                      m_session,
	                      shared_login_limiter(),
	                      m_source_ip,
	                      [](const std::string&) {},
	                      [] {}};
}
```

The two callbacks stay no-ops until Task 12 wires cookies. Then change `show_page`:

```cpp
	m_shell->content()->addNew<content_page>(page, make_render_context());
```

- [ ] **Step 6: Update `tests/CMakeLists.txt`**

`test_contact_form_section` calls `make_contact_form_section` directly, not `render_section`, so it needs no change. But `test_robot_routing` and any test linking `content_page.cpp` now pull in `auth/user_db.cpp` transitively. Check and fix:

```bash
cmake --build build -j 2>&1 | grep -E "undefined reference|error:" | head -20
```

For any test that now fails to link, add `${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp` and `${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp` to its source list and `OpenSSL::Crypto` to its libraries.

- [ ] **Step 7: Run the whole suite**

```bash
cmake -S . -B build && cmake --build build -j && ctest --test-dir build --output-on-failure
```

Expected: every pre-existing test PASSES, unchanged. This is a refactor; a behaviour change here is a bug.

- [ ] **Step 8: Run the e2e suite too**

```bash
cd e2e && npm test
```

Expected: PASS. The refactor touches every rendered page, so the route sweep and axe scans are the real check that nothing moved.

- [ ] **Step 9: Commit**

```bash
git add src/widgets/render_context.hpp src/widgets/section_renderers.hpp src/widgets/section_renderers.cpp \
        src/pages/content_page.hpp src/pages/content_page.cpp \
        src/northtown_app.hpp src/northtown_app.cpp tests/CMakeLists.txt
git commit -m "refactor: bundle renderer dependencies into render_context

render_section() took six parameters and auth would have made it eight.
Renderers that need nothing new are now untouched when a dependency is
added, and sub-project 3 can add one without another pass over every call
site.

Pure refactor: no behaviour change, no new tests. The existing suite
passing unchanged, including the e2e route sweep and axe scans, is the
test."
```

---

## Task 10: Shared accessible form fields

The label/error/`aria-describedby` wiring in `contact_form_section.cpp` is about to be needed by three more forms. One copy, not four.

**Files:**
- Create: `src/widgets/form_field.hpp`, `src/widgets/form_field.cpp`
- Modify: `src/widgets/contact_form_section.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing.
- Produces: `struct form_field { Wt::WFormWidget* control; Wt::WText* error; }`; `add_form_field(Wt::WContainerWidget* parent, const std::string& id, const std::string& label_text, std::unique_ptr<Wt::WFormWidget> control, bool required) -> form_field`; `add_error_summary(Wt::WContainerWidget* parent, const std::string& id) -> Wt::WText*`; `add_live_region(Wt::WContainerWidget* parent) -> Wt::WText*`; `clear_field_error(const form_field&)`; `set_field_error(const form_field&, const std::string& message)`.

- [ ] **Step 1: Create `src/widgets/form_field.hpp`**

```cpp
#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WFormWidget.h>
#include <Wt/WText.h>

#include <memory>
#include <string>

// A labelled control plus the element its errors go in.
//
// Extracted from contact_form_section so the sign-in, claim and account forms
// share one implementation of the accessibility wiring rather than four
// near-copies. The rules it encodes are the ones that break silently: a real
// <label> bound with setBuddy() rather than a placeholder standing in for one,
// errors in an element the control names through aria-describedby, and never a
// colour-only signal.
struct form_field
{
	Wt::WFormWidget* control{nullptr};
	Wt::WText*       error{nullptr};
};

form_field add_form_field(Wt::WContainerWidget*            parent,
                          const std::string&               id,
                          const std::string&               label_text,
                          std::unique_ptr<Wt::WFormWidget> control,
                          bool                             required);

// The element focus moves to when a submission fails, so a screen-reader user
// learns it failed rather than silently re-reading the fields. Starts hidden.
Wt::WText* add_error_summary(Wt::WContainerWidget* parent, const std::string& id);

// Politely announced confirmations.
Wt::WText* add_live_region(Wt::WContainerWidget* parent);

void clear_field_error(const form_field& field);
void set_field_error(const form_field& field, const std::string& message);
```

- [ ] **Step 2: Create `src/widgets/form_field.cpp`**

Move the body of the anonymous-namespace `add_field` from `contact_form_section.cpp` (lines 22–63) verbatim, renamed, plus the new helpers:

```cpp
#include "form_field.hpp"

#include <Wt/WLabel.h>

form_field add_form_field(Wt::WContainerWidget*            parent,
                          const std::string&               id,
                          const std::string&               label_text,
                          std::unique_ptr<Wt::WFormWidget> control,
                          bool                             required)
{
	auto* const group = parent->addNew<Wt::WContainerWidget>();
	group->setStyleClass("field");

	// WLabel is not a container (it derives from WInteractWidget, not
	// WContainerWidget), so the "(required)" marker cannot be a child widget.
	// It is embedded in the label's own text instead, relying on WLabel's
	// default XHTML text format; label_text is always a caller's hard-coded
	// string, never user input, so that is safe.
	auto* const label = group->addNew<Wt::WLabel>(label_text);

	auto* const widget = group->addWidget(std::move(control));
	widget->setId(id);
	label->setBuddy(widget);

	if(required)
	{
		widget->setAttributeValue("required", "required");
		label->setText(Wt::WString::fromUTF8(label_text + " <span class=\"field-required\">(required)</span>"));
	}

	auto* const error = group->addNew<Wt::WText>("");
	error->setId(id + "-error");
	error->setInline(false);
	error->setStyleClass("field-error");
	widget->setAttributeValue("aria-describedby", id + "-error");

	return form_field{widget, error};
}

Wt::WText* add_error_summary(Wt::WContainerWidget* parent, const std::string& id)
{
	auto* const summary = parent->addNew<Wt::WText>("");
	summary->setId(id);
	summary->setInline(false);
	summary->setStyleClass("form-summary");
	// tabindex=-1 makes it programmatically focusable without putting it in
	// the tab order; role=alert makes the text announced when it appears.
	summary->setAttributeValue("tabindex", "-1");
	summary->setAttributeValue("role", "alert");
	summary->hide();
	return summary;
}

Wt::WText* add_live_region(Wt::WContainerWidget* parent)
{
	auto* const live = parent->addNew<Wt::WText>("");
	live->setInline(false);
	live->setStyleClass("form-success");
	live->setAttributeValue("role", "status");
	live->setAttributeValue("aria-live", "polite");
	return live;
}

void clear_field_error(const form_field& field)
{
	field.error->setText("");
	field.control->removeStyleClass("has-error");
	field.control->setAttributeValue("aria-invalid", "");
}

void set_field_error(const form_field& field, const std::string& message)
{
	// Text, a style class AND aria-invalid: the style class alone would be a
	// colour-only signal, which is exactly what WCAG 1.4.1 forbids.
	field.error->setText(message);
	field.control->addStyleClass("has-error");
	field.control->setAttributeValue("aria-invalid", "true");
}
```

- [ ] **Step 3: Rewrite `contact_form_section.cpp` to use it**

Delete the anonymous-namespace `struct field` and `add_field` (lines 22–63), add `#include "form_field.hpp"`, and replace the uses:

- `const auto name = add_field(form, "contact-name", …)` → `add_form_field(form, …)`, and the local type becomes `form_field`.
- The summary block (lines 99–105) → `auto* const summary = add_error_summary(form, "form-summary");`
- The live-region block (lines 129–134) → `auto* const live = add_live_region(form);`
- The reset loop's three lines → `clear_field_error(*f);`
- Each error-setting trio → `set_field_error(email, "Please enter a valid email address.");` and `set_field_error(*f, "This field is required.");`

- [ ] **Step 4: Add the new source to every test that links `contact_form_section.cpp`**

In `tests/CMakeLists.txt`, add `${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp` to `test_contact_form_section`'s source list.

- [ ] **Step 5: Run the suite**

```bash
cmake -S . -B build && cmake --build build -j && ctest --test-dir build --output-on-failure
```

Expected: PASS, unchanged. `test_contact_form_section`'s honeypot assertions still hold — the honeypot is built inline in `contact_form_section.cpp`, not through `add_form_field`, and stays there.

- [ ] **Step 6: Run e2e**

```bash
cd e2e && npm test
```

Expected: PASS. `contact.spec.ts` asserts on `label[for=…]`, `#contact-name-error` and `aria-invalid` — exactly the wiring this moved.

- [ ] **Step 7: Commit**

```bash
git add src/widgets/form_field.hpp src/widgets/form_field.cpp src/widgets/contact_form_section.cpp tests/CMakeLists.txt
git commit -m "refactor: extract the accessible form-field helper

Three more forms are about to need the label/error/aria-describedby
wiring. One copy beats four near-copies, particularly for the rules that
break silently — a real label rather than a placeholder, errors in an
element the control names, and never a colour-only signal.

Pure refactor; contact.spec.ts asserts on exactly this wiring and passes
unchanged."
```

---

## Task 11: The members gate — sign in, sign out, account panel

**Files:**
- Create: `src/widgets/members_section.hpp`, `src/widgets/members_section.cpp`
- Create: `tests/test_members_section.cpp`
- Modify: `src/widgets/section_renderers.cpp`, `tests/CMakeLists.txt`
- Modify: `content/pages.json`

**Interfaces:**
- Consumes: Tasks 3–9's `auth::user_db`, `auth::session_data`; Task 10's form helpers.
- Produces: `class members_section : public Wt::WContainerWidget`; `make_members_section(const section_entry&, auth::user_db&, auth::session_data&, contact::rate_limiter&, std::string source_ip, std::function<void(const std::string&)> on_signed_in, std::function<void()> on_signed_out) -> std::unique_ptr<Wt::WWidget>`.

**Lifetime note that will otherwise cause a use-after-free:** `render_context` is built on the stack by `northtown_app::show_page` and dies when `content_page`'s constructor returns. `make_members_section` therefore takes its dependencies individually — long-lived references for `user_db`, `session_data` and the limiter, and **copies** of `source_ip` and both callbacks. Never capture the `render_context` itself in a widget's event handler.

- [ ] **Step 1: Write the failing tests**

Create `tests/test_members_section.cpp`:

```cpp
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "auth/user_db.hpp"
#include "widgets/members_section.hpp"

namespace
{
	Wt::WWidget* find_by_id(Wt::WWidget* widget, const std::string& id)
	{
		if(widget->id() == id)
		{
			return widget;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_by_id(container->widget(i), id))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	Wt::WWidget* find_by_style_class(Wt::WWidget* widget, const std::string& style_class)
	{
		if(widget->hasStyleClass(style_class))
		{
			return widget;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_by_style_class(container->widget(i), style_class))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	section_entry members_gate_section()
	{
		section_entry section;
		section.type    = "members_gate";
		section.heading = "Members";
		return section;
	}

	long long make_signed_up_user(auth::user_db&     db,
	                              const std::string& username,
	                              auth::role         user_role,
	                              const std::string& password)
	{
		const auto created = db.create_user(username, "Display Name", user_role, 0);
		REQUIRE(created.has_value());
		REQUIRE(db.redeem_claim(created->claim_token, password).error == auth::claim_error::none);
		return created->user_id;
	}
} // namespace

TEST_CASE("signed out, the gate renders a sign-in form and no account panel")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter limiter{10};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	REQUIRE(find_by_id(widget.get(), "signin-username") != nullptr);
	REQUIRE(find_by_id(widget.get(), "signin-password") != nullptr);
	CHECK(find_by_style_class(widget.get(), "account-panel") == nullptr);
}

TEST_CASE("the password field is a password input, not a text input")
{
	// A text input here would show the password on screen and offer it to a
	// password manager as a username.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter limiter{10};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	auto* const password = dynamic_cast<Wt::WLineEdit*>(find_by_id(widget.get(), "signin-password"));
	REQUIRE(password != nullptr);
	CHECK(password->echoMode() == Wt::EchoMode::Password);
	CHECK(password->attributeValue("autocomplete").toUTF8() == "current-password");
}

TEST_CASE("both sign-in controls have real labels bound to them")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter limiter{10};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	for(const auto* const id: {"signin-username", "signin-password"})
	{
		auto* const control = dynamic_cast<Wt::WFormWidget*>(find_by_id(widget.get(), id));
		INFO("control: " << id);
		REQUIRE(control != nullptr);
		// setBuddy() is what emits <label for=...>. Without it the label is
		// decorative text and the control is unlabelled to a screen reader.
		REQUIRE(control->label() != nullptr);
		CHECK_FALSE(control->label()->text().toUTF8().empty());
		CHECK(control->attributeValue("aria-describedby").toUTF8() == std::string{id} + "-error");
	}
}

TEST_CASE("signed in, the gate renders the account panel and no sign-in form")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter limiter{10};
	make_signed_up_user(db, "alice", auth::role::student, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	REQUIRE(find_by_style_class(widget.get(), "account-panel") != nullptr);
	CHECK(find_by_id(widget.get(), "signin-username") == nullptr);
	CHECK(find_by_id(widget.get(), "signin-password") == nullptr);
}

TEST_CASE("the account panel lists sign-in methods")
{
	// A list of exactly one row today: "Password — set". It is deliberately a
	// list, because that is where "Remove password" and "Link Google account"
	// appear later — so that work adds a row rather than redesigning the panel.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter limiter{10};
	make_signed_up_user(db, "alice", auth::role::student, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	REQUIRE(find_by_style_class(widget.get(), "signin-methods") != nullptr);
}

TEST_CASE("removing a password is never offered while it is the only credential")
{
	// The panel asks user_db::can_remove_credential() rather than deciding
	// for itself, so the day a second sign-in method makes removal legal, the
	// button appears without this widget changing.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter limiter{10};
	make_signed_up_user(db, "alice", auth::role::student, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	CHECK(find_by_style_class(widget.get(), "remove-credential") == nullptr);
}

TEST_CASE("the admin user list appears only for a session holding manage_users")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter limiter{10};
	make_signed_up_user(db, "alice", auth::role::student, "a-fine-passphrase");
	make_signed_up_user(db, "coach", auth::role::coach, "another-passphrase");

	// A rendering bug here is an authorization bug, which is why this is
	// pinned at the widget level rather than left to the e2e suite.
	auth::session_data student;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", student));
	const auto student_view = make_members_section(
	  members_gate_section(), db, student, limiter, "203.0.113.10", [](const std::string&) {}, [] {});
	CHECK(find_by_style_class(student_view.get(), "user-admin") == nullptr);

	auth::session_data coach;
	REQUIRE(db.authenticate("coach", "another-passphrase", coach));
	const auto coach_view = make_members_section(
	  members_gate_section(), db, coach, limiter, "203.0.113.10", [](const std::string&) {}, [] {});
	CHECK(find_by_style_class(coach_view.get(), "user-admin") != nullptr);
}

TEST_CASE("a mentor sees no admin user list")
{
	// Mentors deliberately hold nothing. This is the rendering half of that
	// decision — the capability table alone would not catch a widget that
	// checked the role directly.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter limiter{10};
	make_signed_up_user(db, "mentor", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("mentor", "a-fine-passphrase", session));

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	CHECK(find_by_style_class(widget.get(), "user-admin") == nullptr);
}

TEST_CASE("the sign-in form has an error summary that starts hidden")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter limiter{10};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	auto* const summary = find_by_id(widget.get(), "signin-summary");
	REQUIRE(summary != nullptr);
	CHECK(summary->attributeValue("role").toUTF8() == "alert");
	CHECK(summary->attributeValue("tabindex").toUTF8() == "-1");
	CHECK(summary->isHidden());
}

TEST_CASE("the gate is not a nested form element")
{
	// Wt's progressive-bootstrap fallback already wraps the page body in one
	// <form>. A second, nested one is invalid HTML, silently dropped by the
	// parser, and it desyncs the DOM from what Wt's bootstrap script expects
	// — which breaks every click handler on the page, not just this one.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter limiter{10};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	auto* const form = find_by_style_class(widget.get(), "members-form");
	REQUIRE(form != nullptr);
	auto* const container = dynamic_cast<Wt::WContainerWidget*>(form);
	REQUIRE(container != nullptr);
	CHECK(container->htmlTagName() != "form");
}
```

- [ ] **Step 2: Register the test executable**

Add to `tests/CMakeLists.txt`:

```cmake
# test_members_section — which controls render for which session. A rendering
# bug in this widget is an authorization bug, so it is pinned at unit level
# rather than left to the e2e suite.
add_executable(test_members_section test_members_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/members_section.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/user_admin_widget.cpp
  ${CMAKE_SOURCE_DIR}/src/widgets/form_field.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_guard.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_members_section PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_members_section PRIVATE Catch2::Catch2WithMain Wt::Wt Wt::Test wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_members_section)
```

`user_admin_widget.cpp` is Task 12's file. Write a minimal stub now so this task links, and fill it in there:

`src/widgets/user_admin_widget.hpp`:

```cpp
#pragma once

#include <Wt/WContainerWidget.h>

#include <memory>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"

// The account-administration panel, rendered only for a session holding
// manage_users. Task 12 fills this in; it exists now so the members gate has
// something to delegate to.
std::unique_ptr<Wt::WWidget> make_user_admin_widget(auth::user_db& users, auth::session_data& session);
```

`src/widgets/user_admin_widget.cpp`:

```cpp
#include "user_admin_widget.hpp"

std::unique_ptr<Wt::WWidget> make_user_admin_widget(auth::user_db& /*users*/, auth::session_data& /*session*/)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setStyleClass("user-admin");
	return container;
}
```

- [ ] **Step 3: Run to verify it fails**

```bash
cmake -S . -B build && cmake --build build -j 2>&1 | tail -20
```

Expected: compile FAILS with `widgets/members_section.hpp: No such file or directory`.

- [ ] **Step 4: Write `src/widgets/members_section.hpp`**

```cpp
#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WWidget.h>

#include <functional>
#include <memory>
#include <string>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_guard.hpp"
#include "content/page.hpp"

// The /members gate. Renders the sign-in form when signed out, the account
// panel when signed in, and delegates to the admin panel when the session
// holds manage_users.
//
// Dependencies are taken individually rather than as a render_context: that
// struct is a stack temporary owned by the page controller and is gone by the
// time any click handler here runs. The references below outlive the widget;
// source_ip and the callbacks are copied.
class members_section: public Wt::WContainerWidget
{
public:
	members_section(const section_entry&                      section,
	                auth::user_db&                            users,
	                auth::session_data&                       session,
	                contact::rate_limiter&                    login_limiter,
	                std::string                               source_ip,
	                std::function<void(const std::string&)>   on_signed_in,
	                std::function<void()>                     on_signed_out);

private:
	// Tears down and rebuilds the body, so signing in or out swaps the whole
	// panel without a page load — and renders identically on a fresh request.
	void rebuild();
	void build_signin_form();
	void build_account_panel();

	std::string                             m_heading;
	auth::user_db&                          m_users;
	auth::session_data&                     m_session;
	contact::rate_limiter&                  m_login_limiter;
	std::string                             m_source_ip;
	std::function<void(const std::string&)> m_on_signed_in;
	std::function<void()>                   m_on_signed_out;
	Wt::WContainerWidget*                   m_body{nullptr};
};

std::unique_ptr<Wt::WWidget> make_members_section(const section_entry&                    section,
                                                  auth::user_db&                          users,
                                                  auth::session_data&                     session,
                                                  contact::rate_limiter&                  login_limiter,
                                                  std::string                             source_ip,
                                                  std::function<void(const std::string&)> on_signed_in,
                                                  std::function<void()>                   on_signed_out);
```

- [ ] **Step 5: Write `src/widgets/members_section.cpp`**

```cpp
#include "members_section.hpp"

#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <chrono>
#include <iostream>
#include <utility>

#include "form_field.hpp"
#include "user_admin_widget.hpp"

namespace
{
	long long now_ms()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(
		         std::chrono::system_clock::now().time_since_epoch())
		  .count();
	}

	// One message for every sign-in failure. Distinguishing "no such user"
	// from "wrong password" would hand out a list of real usernames, and
	// naming the rate limiter would tell someone exactly how to pace around
	// it. The dummy-hash path in user_db::authenticate makes the timing match
	// too, so the two are indistinguishable in both channels.
	constexpr auto signin_failure_message =
	  "We could not sign you in. Check your username and password and try again.";
} // namespace

members_section::members_section(const section_entry&                    section,
                                 auth::user_db&                          users,
                                 auth::session_data&                     session,
                                 contact::rate_limiter&                  login_limiter,
                                 std::string                             source_ip,
                                 std::function<void(const std::string&)> on_signed_in,
                                 std::function<void()>                   on_signed_out):
  m_heading{section.heading},
  m_users{users},
  m_session{session},
  m_login_limiter{login_limiter},
  m_source_ip{std::move(source_ip)},
  m_on_signed_in{std::move(on_signed_in)},
  m_on_signed_out{std::move(on_signed_out)}
{
	setHtmlTagName("section");
	setStyleClass("section section-members");

	if(!m_heading.empty())
	{
		auto* const heading = addNew<Wt::WText>(m_heading);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

	m_body = addNew<Wt::WContainerWidget>();
	rebuild();
}

void members_section::rebuild()
{
	m_body->clear();

	if(m_session.logged_in)
	{
		build_account_panel();
	}
	else
	{
		build_signin_form();
	}
}

void members_section::build_signin_form()
{
	// Deliberately NOT a <form> element: Wt's progressive-bootstrap fallback
	// already wraps the page body in one, and HTML forbids nesting them. See
	// the long comment in contact_form_section.cpp for what breaks.
	auto* const form = m_body->addNew<Wt::WContainerWidget>();
	form->setStyleClass("members-form");

	auto* const summary = add_error_summary(form, "signin-summary");

	const auto username =
	  add_form_field(form, "signin-username", "Username", std::make_unique<Wt::WLineEdit>(), true);
	const auto password =
	  add_form_field(form, "signin-password", "Password", std::make_unique<Wt::WLineEdit>(), true);

	username.control->setAttributeValue("autocomplete", "username");
	// Password echo off, and named so a password manager offers the right
	// credential rather than treating it as a new one.
	dynamic_cast<Wt::WLineEdit*>(password.control)->setEchoMode(Wt::EchoMode::Password);
	password.control->setAttributeValue("autocomplete", "current-password");

	auto* const submit = form->addNew<Wt::WPushButton>("Sign in");
	submit->setStyleClass("button button-primary");

	submit->clicked().connect([this, summary, username, password] {
		clear_field_error(username);
		clear_field_error(password);
		summary->hide();

		const auto typed_username = username.control->valueText().toUTF8();
		const auto typed_password = password.control->valueText().toUTF8();

		const auto fail = [&] {
			summary->setText(signin_failure_message);
			summary->show();
			// Focus moves here so a screen-reader user learns the attempt
			// failed rather than silently re-reading the fields.
			summary->setFocus();
		};

		// Capped per-IP AND per-username, so guessing one account from many
		// addresses is limited as well as many accounts from one address. Two
		// key namespaces in one limiter rather than two limiter instances.
		const auto now = now_ms();
		if(!m_login_limiter.allow("ip:" + m_source_ip, now) ||
		   !m_login_limiter.allow("user:" + typed_username, now))
		{
			// Logged with the reason; shown without it.
			std::cerr << "auth: sign-in rate limit reached for " << m_source_ip << "\n";
			fail();
			return;
		}

		auth::session_data candidate;
		if(!m_users.authenticate(typed_username, typed_password, candidate))
		{
			fail();
			return;
		}

		m_session = candidate;
		m_on_signed_in(m_users.create_session_token(candidate.user_id));
		rebuild();
	});
}

void members_section::build_account_panel()
{
	auto* const panel = m_body->addNew<Wt::WContainerWidget>();
	panel->setStyleClass("account-panel");

	auto* const who = panel->addNew<Wt::WText>();
	who->setInline(false);
	who->setStyleClass("account-identity");
	// Plain text, not XHTML: a display name is set by whoever provisioned the
	// account and is the one string here that a person typed.
	who->setText(Wt::WString::fromUTF8(m_session.display_name.empty() ? m_session.username
	                                                                 : m_session.display_name));
	who->setTextFormat(Wt::TextFormat::Plain);

	auto* const role_text = panel->addNew<Wt::WText>();
	role_text->setInline(false);
	role_text->setStyleClass("account-role");
	role_text->setText(Wt::WString::fromUTF8(std::string{auth::role_label(m_session.user_role)}));

	// A list of exactly one row today. It is a list because that is where
	// "Remove password" and "Link Google account" go later — so that work adds
	// a row rather than redesigning this panel.
	auto* const methods_heading = panel->addNew<Wt::WText>("Sign-in methods");
	methods_heading->setInline(false);
	methods_heading->setHtmlTagName("h3");

	auto* const methods = panel->addNew<Wt::WContainerWidget>();
	methods->setStyleClass("signin-methods");
	methods->setHtmlTagName("ul");

	auto* const password_row = methods->addNew<Wt::WContainerWidget>();
	password_row->setHtmlTagName("li");
	password_row->addNew<Wt::WText>("Password — set");

	// Removal is offered only when it would leave the account another way to
	// sign in. can_remove_credential() answers that, and today it always says
	// no — so no button renders, and the call site does not have to know why.
	if(m_users.can_remove_credential(m_session.user_id))
	{
		auto* const remove = password_row->addNew<Wt::WPushButton>("Remove password");
		remove->setStyleClass("button remove-credential");
	}

	auto* const sign_out = panel->addNew<Wt::WPushButton>("Sign out");
	sign_out->setStyleClass("button button-secondary");
	sign_out->clicked().connect([this] {
		m_on_signed_out();
		m_session = auth::session_data{};
		rebuild();
	});

	if(auth::can(m_session.capabilities, auth::capability::manage_users))
	{
		panel->addWidget(make_user_admin_widget(m_users, m_session));
	}
}

std::unique_ptr<Wt::WWidget> make_members_section(const section_entry&                    section,
                                                  auth::user_db&                          users,
                                                  auth::session_data&                     session,
                                                  contact::rate_limiter&                  login_limiter,
                                                  std::string                             source_ip,
                                                  std::function<void(const std::string&)> on_signed_in,
                                                  std::function<void()>                   on_signed_out)
{
	return std::make_unique<members_section>(section,
	                                         users,
	                                         session,
	                                         login_limiter,
	                                         std::move(source_ip),
	                                         std::move(on_signed_in),
	                                         std::move(on_signed_out));
}
```

`can_remove_credential()` (Task 4) is what "write the guard, not the button" means here: a real, tested function that today always answers no, rather than a suppressed condition at the call site. Task 18 records it in `known-issues.md` so it is found when the second method lands.

- [ ] **Step 6: Register the renderer**

In `section_renderers.cpp`, add `#include "members_section.hpp"` and, before the unknown-type fallback:

```cpp
	if(section.type == "members_gate")
	{
		// Copies source_ip and the callbacks: ctx is a stack temporary that is
		// gone by the time a click handler runs.
		return make_members_section(section,
		                            ctx.users,
		                            ctx.session,
		                            ctx.login_limiter,
		                            ctx.source_ip,
		                            ctx.on_signed_in,
		                            ctx.on_signed_out);
	}
```

- [ ] **Step 7: Switch the `/members` fixture to the new section type**

In `content/pages.json`, replace the `members` page's single section with:

```json
    {
      "type": "members_gate",
      "heading": ""
    }
```

Leave `"published": true` — it already is, and the page must stay reachable.

- [ ] **Step 8: Run to verify it passes**

```bash
cmake -S . -B build && cmake --build build -j && ctest --test-dir build --output-on-failure
```

Expected: PASS, including 10 new test cases in `test_members_section`.

- [ ] **Step 9: Verify the tests can actually fail**

Three temporary breaks, one at a time:

1. In `build_account_panel`, change the capability check to `if(true)`. Expected: "the admin user list appears only for a session holding manage_users" and "a mentor sees no admin user list" both FAIL.
2. In `build_signin_form`, remove the `setEchoMode(Wt::EchoMode::Password)` line. Expected: "the password field is a password input, not a text input" FAILS.
3. In `rebuild`, always call `build_signin_form()`. Expected: "signed in, the gate renders the account panel and no sign-in form" FAILS.

Revert all three.

- [ ] **Step 10: Commit**

```bash
git add src/widgets/members_section.hpp src/widgets/members_section.cpp \
        src/widgets/user_admin_widget.hpp src/widgets/user_admin_widget.cpp \
        src/widgets/section_renderers.cpp content/pages.json \
        tests/test_members_section.cpp tests/CMakeLists.txt
git commit -m "feat(auth): add the members gate

/members stays a tier-1 page and gains a members_gate section type, so the
gate arrives by adding a renderer rather than by special-casing a route.
The gate is the page; there is no separate /login.

Sign-in failures share one message and one timing profile whatever the
cause, and the rate limiter is keyed per-IP and per-username so guessing
one account from many addresses is capped too.

The account panel renders sign-in methods as a list of one. That is where
'Remove password' and 'Link Google account' go later; the removal guard is
written and compiles, and renders no button, because with one credential
type it could only ever refuse."
```

---

## Task 12: The admin user list

**Files:**
- Modify: `src/widgets/user_admin_widget.hpp`, `src/widgets/user_admin_widget.cpp`
- Test: `tests/test_members_section.cpp` (append)

**Interfaces:**
- Consumes: Tasks 3–7's `user_db`, Task 10's form helpers.
- Produces: `class user_admin_widget : public Wt::WContainerWidget`; `make_user_admin_widget(auth::user_db&, auth::session_data&) -> std::unique_ptr<Wt::WWidget>` (unchanged signature; the stub is filled in).

- [ ] **Step 1: Write the failing tests**

Add three includes at the **top** of `tests/test_members_section.cpp`, with the others rather than mid-file:

```cpp
#include <Wt/WComboBox.h>
#include <Wt/WMouseEvent.h>

#include "widgets/user_admin_widget.hpp"
```

Then append the cases. The first goes in the file's existing anonymous namespace, beside `find_by_id`:

```cpp
	int count_by_style_class(Wt::WWidget* widget, const std::string& style_class)
	{
		int found = widget->hasStyleClass(style_class) ? 1 : 0;
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				found += count_by_style_class(container->widget(i), style_class);
			}
		}
		return found;
	}
```

The remaining cases go at the end of the file:

```cpp
TEST_CASE("the admin list shows one row per account")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	make_signed_up_user(db, "coach", auth::role::coach, "a-fine-passphrase");
	make_signed_up_user(db, "alice", auth::role::student, "another-passphrase");
	make_signed_up_user(db, "bob", auth::role::mentor, "third-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("coach", "a-fine-passphrase", session));

	const auto widget = make_user_admin_widget(db, session);
	CHECK(count_by_style_class(widget.get(), "user-row") == 3);
}

TEST_CASE("the create-account form offers every role")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	make_signed_up_user(db, "coach", auth::role::coach, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("coach", "a-fine-passphrase", session));

	const auto  widget = make_user_admin_widget(db, session);
	auto* const picker = dynamic_cast<Wt::WComboBox*>(find_by_id(widget.get(), "new-user-role"));
	REQUIRE(picker != nullptr);
	// Every enumerator, so adding a sixth role does not silently become
	// un-assignable through the only UI that assigns roles.
	CHECK(picker->count() == static_cast<int>(auth::all_roles.size()));
}

TEST_CASE("creating an account through the panel shows the claim link once")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	make_signed_up_user(db, "coach", auth::role::coach, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("coach", "a-fine-passphrase", session));

	const auto widget = make_user_admin_widget(db, session);

	dynamic_cast<Wt::WLineEdit*>(find_by_id(widget.get(), "new-user-username"))->setValueText("alice");
	dynamic_cast<Wt::WLineEdit*>(find_by_id(widget.get(), "new-user-display-name"))->setValueText("Alice");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(widget.get(), "create-user-submit"))->clicked().emit(Wt::WMouseEvent{});

	REQUIRE(db.find_user("alice").has_value());

	// The raw token exists exactly once, in this response. There is no way to
	// see it again — the database holds only its hash — so the panel has to
	// show it rather than merely confirm success.
	auto* const link = find_by_style_class(widget.get(), "claim-link");
	REQUIRE(link != nullptr);
	CHECK(dynamic_cast<Wt::WText*>(link)->text().toUTF8().find("/claim/") != std::string::npos);
}

TEST_CASE("a rejected username reports the reason and creates nothing")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	make_signed_up_user(db, "coach", auth::role::coach, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("coach", "a-fine-passphrase", session));

	const auto widget = make_user_admin_widget(db, session);

	dynamic_cast<Wt::WLineEdit*>(find_by_id(widget.get(), "new-user-username"))->setValueText("Alice Smith");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(widget.get(), "create-user-submit"))->clicked().emit(Wt::WMouseEvent{});

	CHECK(db.user_count() == 1); // just the coach
	auto* const summary = find_by_id(widget.get(), "user-admin-summary");
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isHidden());
	CHECK_FALSE(dynamic_cast<Wt::WText*>(summary)->text().toUTF8().empty());
}

TEST_CASE("a duplicate username is reported rather than silently ignored")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	make_signed_up_user(db, "coach", auth::role::coach, "a-fine-passphrase");
	make_signed_up_user(db, "alice", auth::role::student, "another-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("coach", "a-fine-passphrase", session));

	const auto widget = make_user_admin_widget(db, session);

	dynamic_cast<Wt::WLineEdit*>(find_by_id(widget.get(), "new-user-username"))->setValueText("alice");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(widget.get(), "create-user-submit"))->clicked().emit(Wt::WMouseEvent{});

	CHECK(db.user_count() == 2);
	CHECK_FALSE(find_by_id(widget.get(), "user-admin-summary")->isHidden());
}

TEST_CASE("the panel offers no delete control for the acting user's own row")
{
	// remove_user refuses self-removal, so a button offering it would be a
	// control that always fails. The refusal is enforced in user_db either
	// way; this is the UI not pretending otherwise.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    coach_id = make_signed_up_user(db, "coach", auth::role::coach, "a-fine-passphrase");
	make_signed_up_user(db, "alice", auth::role::student, "another-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("coach", "a-fine-passphrase", session));

	const auto widget = make_user_admin_widget(db, session);

	CHECK(find_by_id(widget.get(), "delete-user-" + std::to_string(coach_id)) == nullptr);
	CHECK(find_by_id(widget.get(), "delete-user-" + std::to_string(db.find_user("alice")->id)) != nullptr);
}

TEST_CASE("deleting an account through the panel removes it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	make_signed_up_user(db, "coach", auth::role::coach, "a-fine-passphrase");
	const auto alice_id = make_signed_up_user(db, "alice", auth::role::student, "another-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("coach", "a-fine-passphrase", session));

	const auto widget = make_user_admin_widget(db, session);

	dynamic_cast<Wt::WPushButton*>(find_by_id(widget.get(), "delete-user-" + std::to_string(alice_id)))
	  ->clicked()
	  .emit(Wt::WMouseEvent{});

	CHECK_FALSE(db.find_user("alice").has_value());
	CHECK(count_by_style_class(widget.get(), "user-row") == 1);
}

TEST_CASE("a refused deletion reports why and changes nothing")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    coach_id = make_signed_up_user(db, "coach", auth::role::coach, "a-fine-passphrase");
	make_signed_up_user(db, "other", auth::role::coach, "another-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("coach", "a-fine-passphrase", session));

	// Remove the second manager directly, leaving the acting coach as the
	// last one. Their row then has no delete control, and the guard in
	// user_db is what stops it regardless.
	REQUIRE(db.remove_user(db.find_user("other")->id, coach_id) == auth::admin_error::none);
	CHECK(db.manager_count() == 1);

	const auto widget = make_user_admin_widget(db, session);
	CHECK(find_by_id(widget.get(), "delete-user-" + std::to_string(coach_id)) == nullptr);
}
```

Add `#include <Wt/WComboBox.h>` and `#include <Wt/WMouseEvent.h>` to the test file's includes.

- [ ] **Step 2: Run to verify it fails**

```bash
cmake --build build -j && ctest --test-dir build -R test_members_section --output-on-failure 2>&1 | tail -20
```

Expected: the new cases FAIL — the stub renders an empty container, so `find_by_id("new-user-username")` returns null and the `REQUIRE`s trip.

- [ ] **Step 3: Rewrite `src/widgets/user_admin_widget.hpp`**

```cpp
#pragma once

#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <memory>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"

// Account administration, rendered only for a session holding manage_users.
// The capability check lives in the caller (members_section); this widget
// assumes it has already passed, and user_db enforces every guard again
// regardless — a UI that hides a control is a courtesy, not a boundary.
class user_admin_widget: public Wt::WContainerWidget
{
public:
	user_admin_widget(auth::user_db& users, auth::session_data& session);

private:
	void build();
	void build_create_form(Wt::WContainerWidget* parent);
	void build_user_list(Wt::WContainerWidget* parent);
	void report(const std::string& message);

	auth::user_db&        m_users;
	auth::session_data&   m_session;
	Wt::WContainerWidget* m_body{nullptr};
	Wt::WText*            m_summary{nullptr};
	// The one place a raw claim token is ever visible. Cleared on any rebuild.
	std::string           m_last_claim_path;
};

std::unique_ptr<Wt::WWidget> make_user_admin_widget(auth::user_db& users, auth::session_data& session);
```

- [ ] **Step 4: Rewrite `src/widgets/user_admin_widget.cpp`**

```cpp
#include "user_admin_widget.hpp"

#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>

#include <string>

#include "form_field.hpp"
#include "paths.hpp"

user_admin_widget::user_admin_widget(auth::user_db& users, auth::session_data& session):
  m_users{users}, m_session{session}
{
	setStyleClass("user-admin");

	auto* const heading = addNew<Wt::WText>("Accounts");
	heading->setInline(false);
	heading->setHtmlTagName("h3");

	m_summary = add_error_summary(this, "user-admin-summary");
	m_body    = addNew<Wt::WContainerWidget>();
	build();
}

void user_admin_widget::report(const std::string& message)
{
	m_summary->setText(Wt::WString::fromUTF8(message));
	m_summary->setTextFormat(Wt::TextFormat::Plain);
	m_summary->show();
	m_summary->setFocus();
}

void user_admin_widget::build()
{
	m_body->clear();
	build_create_form(m_body);
	build_user_list(m_body);
}

void user_admin_widget::build_create_form(Wt::WContainerWidget* parent)
{
	auto* const form = parent->addNew<Wt::WContainerWidget>();
	form->setStyleClass("members-form create-user-form");

	const auto username =
	  add_form_field(form, "new-user-username", "Username", std::make_unique<Wt::WLineEdit>(), true);
	const auto display_name =
	  add_form_field(form, "new-user-display-name", "Display name", std::make_unique<Wt::WLineEdit>(), false);

	auto picker = std::make_unique<Wt::WComboBox>();
	// Driven off all_roles, so a sixth role cannot become un-assignable
	// through the only UI that assigns roles.
	for(const auto r: auth::all_roles)
	{
		picker->addItem(std::string{auth::role_label(r)});
	}
	const auto role_field = add_form_field(form, "new-user-role", "Role", std::move(picker), true);

	auto* const submit = form->addNew<Wt::WPushButton>("Create account");
	submit->setStyleClass("button button-primary create-user-submit");

	submit->clicked().connect([this, username, display_name, role_field] {
		clear_field_error(username);

		const auto typed = username.control->valueText().toUTF8();
		const auto index = dynamic_cast<Wt::WComboBox*>(role_field.control)->currentIndex();
		const auto chosen =
		  auth::all_roles.at(static_cast<std::size_t>(index < 0 ? 0 : index));

		const auto created =
		  m_users.create_user(typed, display_name.control->valueText().toUTF8(), chosen, m_session.user_id);

		if(!created.has_value())
		{
			switch(created.error())
			{
			case auth::create_error::username_taken:
				set_field_error(username, "That username is already taken.");
				report("That username is already taken. Please choose another.");
				break;
			case auth::create_error::invalid_username:
				set_field_error(username, "Use lowercase letters, digits, and . - _ only.");
				report("A username may contain lowercase letters, digits, and the characters "
				       ". - _ only, and must be at most 64 characters.");
				break;
			case auth::create_error::none:
				break;
			}
			return;
		}

		// The raw token exists only in this response: the database holds its
		// hash. Showing it is not a convenience — it is the only chance
		// anyone has to read it.
		m_last_claim_path = std::string{paths::claim_prefix} + created->claim_token;
		build();
	});

	if(!m_last_claim_path.empty())
	{
		auto* const link = form->addNew<Wt::WText>();
		link->setInline(false);
		link->setStyleClass("claim-link");
		link->setTextFormat(Wt::TextFormat::Plain);
		link->setText(Wt::WString::fromUTF8(
		  "Account created. Give this link to the member — it works once and expires in 7 days: " +
		  m_last_claim_path));
		// Announced, because it appears without a page change and is the one
		// piece of text on this panel that cannot be recovered if missed.
		link->setAttributeValue("role", "status");
		link->setAttributeValue("aria-live", "polite");
	}
}

void user_admin_widget::build_user_list(Wt::WContainerWidget* parent)
{
	auto* const list = parent->addNew<Wt::WContainerWidget>();
	list->setStyleClass("user-list");
	list->setHtmlTagName("ul");

	for(const auto& user: m_users.list_users())
	{
		auto* const row = list->addNew<Wt::WContainerWidget>();
		row->setHtmlTagName("li");
		row->setStyleClass("user-row");

		auto* const name = row->addNew<Wt::WText>();
		name->setStyleClass("user-row-name");
		// Plain: a display name is text a person typed.
		name->setTextFormat(Wt::TextFormat::Plain);
		name->setText(Wt::WString::fromUTF8(user.username + " — " + user.display_name));

		auto* const role_text = row->addNew<Wt::WText>();
		role_text->setStyleClass("user-row-role");
		role_text->setText(Wt::WString::fromUTF8(std::string{auth::role_label(user.user_role)}));

		if(!user.has_password)
		{
			auto* const pending = row->addNew<Wt::WText>("claim link not yet used");
			pending->setStyleClass("user-row-pending");
		}

		// Self-removal is refused by user_db, so no button is offered for the
		// acting user's own row. Same for the last manage_users holder: a
		// control that can only fail is worse than no control.
		const bool is_self = user.id == m_session.user_id;
		const bool is_last_manager =
		  auth::can(auth::capabilities_for(user.user_role), auth::capability::manage_users) &&
		  m_users.manager_count() <= 1;

		if(!is_self && !is_last_manager)
		{
			auto* const remove = row->addNew<Wt::WPushButton>("Delete");
			remove->setId("delete-user-" + std::to_string(user.id));
			remove->setStyleClass("button button-danger");
			const auto target = user.id;
			const auto label  = user.username;
			remove->clicked().connect([this, target, label] {
				switch(m_users.remove_user(target, m_session.user_id))
				{
				case auth::admin_error::none:
					report("Deleted the account '" + label + "'.");
					break;
				case auth::admin_error::self_removal:
					report("You cannot delete your own account. Ask another coach or admin.");
					break;
				case auth::admin_error::last_manager:
					report("That is the last account that can manage users. Give someone else "
					       "the coach or admin role first.");
					break;
				case auth::admin_error::not_found:
					report("That account no longer exists.");
					break;
				}
				build();
			});
		}
	}
}

std::unique_ptr<Wt::WWidget> make_user_admin_widget(auth::user_db& users, auth::session_data& session)
{
	return std::make_unique<user_admin_widget>(users, session);
}
```

`paths::claim_prefix` arrives in Task 13. Add it there first if this task is executed in isolation, or accept a one-line forward addition to `src/paths.hpp` here:

```cpp
	inline constexpr std::string_view claim_prefix = "/claim/";
```

- [ ] **Step 5: Run to verify it passes**

```bash
cmake --build build -j && ctest --test-dir build -R test_members_section --output-on-failure
```

Expected: PASS, 18 test cases.

- [ ] **Step 6: Verify the tests can actually fail**

1. In `build_user_list`, change `if(!is_self && !is_last_manager)` to `if(true)`. Expected: "the panel offers no delete control for the acting user's own row" and "a refused deletion reports why and changes nothing" both FAIL.
2. In `build_create_form`, replace the `all_roles` loop with three hard-coded `addItem` calls. Expected: "the create-account form offers every role" FAILS.

Revert both.

- [ ] **Step 7: Commit**

```bash
git add src/widgets/user_admin_widget.hpp src/widgets/user_admin_widget.cpp src/paths.hpp tests/test_members_section.cpp
git commit -m "feat(auth): add the admin user list

Create an account, change nothing else, delete one. The role picker is
driven off all_roles so a sixth role cannot become un-assignable through
the only UI that assigns roles.

Controls that could only ever fail are not rendered: no delete button on
your own row, none on the last account holding manage_users. user_db
enforces both regardless — hiding a control is a courtesy, not a boundary.

The claim link is shown rather than merely confirmed, because the raw
token exists only in that one response; the database holds its hash."
```

---

## Task 13: `/claim/<token>`

**Files:**
- Create: `src/pages/claim_page.hpp`, `src/pages/claim_page.cpp`
- Modify: `src/paths.hpp`, `src/northtown_app.hpp`, `src/northtown_app.cpp`
- Modify: `src/content/seed_loader.cpp`
- Test: `tests/test_seed_loader.cpp` (append), `tests/test_paths.cpp` (append)
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 4's `claim_token_user` / `redeem_claim`, Task 10's form helpers.
- Produces: `paths::claim_prefix`; `class claim_page : public Wt::WContainerWidget`; `northtown_app::try_claim_path(const std::string&) -> bool`.

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_paths.cpp`:

```cpp
TEST_CASE("the claim prefix is a distinct path segment")
{
	// It must not collide with a page slug, and it must have a trailing slash
	// so take_segment splits it the same way the robot prefix does.
	CHECK(paths::claim_prefix == "/claim/");
	CHECK(paths::claim_prefix.front() == '/');
	CHECK(paths::claim_prefix.back() == '/');
	CHECK(paths::claim_prefix != paths::media_prefix);
	CHECK(paths::claim_prefix != paths::robot_prefix);
}
```

Append to `tests/test_seed_loader.cpp` — matching the file's existing fixture style for a page with a given slug:

```cpp
TEST_CASE("a page slugged 'claim' is refused")
{
	// /claim/<token> is dispatched in northtown_app before page lookup, so a
	// page with this slug would be permanently unreachable. The reserved list
	// is hand-maintained and has drifted once already; this is what keeps it
	// honest.
	const auto dir = write_fixture_dir(R"({"pages":[{
	  "slug": "claim",
	  "title": "Claim",
	  "nav_label": "Claim",
	  "nav_order": 1,
	  "published": true,
	  "meta_description": "",
	  "sections": []
	}]})");

	content_db db{":memory:"};
	const auto result = content::seed_from_directory(db, dir);

	CHECK(result.pages == 0);
	REQUIRE_FALSE(result.errors.empty());
	CHECK(result.errors.front().find("claim") != std::string::npos);
}
```

Adapt `write_fixture_dir` to whatever helper `test_seed_loader.cpp` already uses for writing a temporary `pages.json`; read the file first and follow its existing pattern rather than introducing a second one.

- [ ] **Step 2: Run to verify it fails**

```bash
cmake --build build -j && ctest --test-dir build -R "test_paths|test_seed_loader" --output-on-failure
```

Expected: `test_paths` FAILS to compile (`claim_prefix` undeclared) — or, once Task 12 added the constant, `test_seed_loader`'s new case FAILS because the slug is accepted.

- [ ] **Step 3: Add the prefix and reserve the slug**

In `src/paths.hpp`, beside `robot_prefix`:

```cpp
	// Claim links. Dispatched in northtown_app before page lookup, exactly as
	// robot_prefix is, so "claim" must also be a reserved slug — see
	// seed_loader.cpp.
	inline constexpr std::string_view claim_prefix = "/claim/";
```

In `src/content/seed_loader.cpp`, derive the entry from the constant rather than writing the literal a second time — that literal-vs-constant split is exactly how the list drifted before:

```cpp
		static const std::string claim_slug = [] {
			std::string_view sv{paths::claim_prefix};
			return std::string{paths::take_segment(sv)};
		}();
		static const std::set<std::string> reserved{
		  media_slug, claim_slug, "robots", "css", "js", "fonts", "wt-resources"};
```

And extend the comment above `is_reserved_slug` to name `/claim/` alongside `/robots/`.

- [ ] **Step 4: Write `src/pages/claim_page.hpp`**

```cpp
#pragma once

#include <Wt/WContainerWidget.h>

#include <string>

#include "auth/user_db.hpp"

// Redeem a claim link and establish a credential.
//
// The page's job is "finish setting up this account", and it is done when
// user_db::has_usable_credential() becomes true — not when a password is set.
// That framing is what makes adding "Sign in with Google instead" later a
// second button rather than a restructuring of this flow.
class claim_page: public Wt::WContainerWidget
{
public:
	claim_page(const std::string& raw_token, auth::user_db& users);

private:
	void build_invalid();
	void build_form(long long user_id);
	void build_done();

	std::string    m_raw_token;
	auth::user_db& m_users;
};
```

- [ ] **Step 5: Write `src/pages/claim_page.cpp`**

```cpp
#include "claim_page.hpp"

#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <memory>

#include "auth/password_rules.hpp"
#include "paths.hpp"
#include "widgets/form_field.hpp"

namespace
{
	// One message for unknown, expired and already-redeemed alike. Telling the
	// three apart would let the URL be used to probe which tokens ever existed.
	constexpr auto invalid_message =
	  "This link is no longer valid. It may have already been used, or it may have expired. "
	  "Ask a coach or mentor for a new one.";
} // namespace

claim_page::claim_page(const std::string& raw_token, auth::user_db& users):
  m_raw_token{raw_token}, m_users{users}
{
	setStyleClass("claim-page");

	auto* const heading = addNew<Wt::WText>("Set up your account");
	heading->setInline(false);
	heading->setHtmlTagName("h1");
	heading->setStyleClass("page-title");

	const auto user_id = m_users.claim_token_user(m_raw_token);
	if(!user_id.has_value())
	{
		build_invalid();
		return;
	}

	build_form(*user_id);
}

void claim_page::build_invalid()
{
	auto* const text = addNew<Wt::WText>(invalid_message);
	text->setInline(false);
	text->setStyleClass("prose");
}

void claim_page::build_form(long long user_id)
{
	const auto user = m_users.find_user_by_id(user_id);
	if(!user.has_value())
	{
		build_invalid();
		return;
	}

	auto* const intro = addNew<Wt::WText>();
	intro->setInline(false);
	intro->setStyleClass("prose");
	intro->setTextFormat(Wt::TextFormat::Plain);
	intro->setText(Wt::WString::fromUTF8("Choose a password for the account '" + user->username + "'."));

	// Not a <form> element — see contact_form_section.cpp.
	auto* const form = addNew<Wt::WContainerWidget>();
	form->setStyleClass("members-form claim-form");

	auto* const summary = add_error_summary(form, "claim-summary");

	auto* const guidance = form->addNew<Wt::WText>(
	  "At least 8 characters. A short phrase you can remember works well — there are no "
	  "requirements about capitals, digits or symbols, and it will never expire.");
	guidance->setInline(false);
	guidance->setStyleClass("field-help");

	const auto password =
	  add_form_field(form, "claim-password", "New password", std::make_unique<Wt::WLineEdit>(), true);
	dynamic_cast<Wt::WLineEdit*>(password.control)->setEchoMode(Wt::EchoMode::Password);
	password.control->setAttributeValue("autocomplete", "new-password");

	auto* const submit = form->addNew<Wt::WPushButton>("Set password");
	submit->setStyleClass("button button-primary claim-submit");

	submit->clicked().connect([this, summary, password] {
		clear_field_error(password);
		summary->hide();

		const auto result = m_users.redeem_claim(m_raw_token, password.control->valueText().toUTF8());

		switch(result.error)
		{
		case auth::claim_error::none:
			clear();
			build_done();
			return;
		case auth::claim_error::invalid_token:
			// The link expired while the form sat open, or the account was
			// removed. Nothing was consumed.
			clear();
			build_invalid();
			return;
		case auth::claim_error::weak_password:
			set_field_error(password, std::string{auth::password_message(result.problem)});
			summary->setText(Wt::WString::fromUTF8(std::string{auth::password_message(result.problem)}));
			summary->setTextFormat(Wt::TextFormat::Plain);
			summary->show();
			summary->setFocus();
			// The token is NOT consumed here: the same link still works, so
			// the member can simply try a different password.
			return;
		}
	});
}

void claim_page::build_done()
{
	auto* const heading = addNew<Wt::WText>("Set up your account");
	heading->setInline(false);
	heading->setHtmlTagName("h1");
	heading->setStyleClass("page-title");

	auto* const done = addNew<Wt::WText>();
	done->setInline(false);
	done->setStyleClass("prose form-success");
	done->setAttributeValue("role", "status");
	done->setAttributeValue("aria-live", "polite");
	done->setText(Wt::WString::fromUTF8("Your password is set. You can now sign in from the Members page."));

	auto* const link = addNew<Wt::WText>(
	  "<a href=\"" + std::string{paths::members_path} + "\">Go to the Members page</a>");
	link->setInline(false);
}

```

- [ ] **Step 6: Route it in `northtown_app`**

In `northtown_app.hpp`, declare `bool try_claim_path(const std::string& path);`.

In `northtown_app.cpp`, add the dispatch at the top of `handle_path`, before `try_robot_path`:

```cpp
	if(try_claim_path(path))
	{
		return;
	}
```

and:

```cpp
bool northtown_app::try_claim_path(const std::string& path)
{
	if(!path.starts_with(paths::claim_prefix))
	{
		return false;
	}

	setTitle("Set up your account | Northtown Robotics");
	// A claim page is a real page, valid or not: an invalid token renders an
	// explanation, not a 404, because the person following the link did
	// nothing wrong and a 404 would read as "this site is broken".
	setInternalPathValid(true);
	m_shell->set_active("");
	m_shell->content()->addNew<claim_page>(path.substr(paths::claim_prefix.size()), *m_users);
	return true;
}
```

Add `#include "pages/claim_page.hpp"`.

- [ ] **Step 7: Run the suite**

```bash
cmake -S . -B build && cmake --build build -j && ctest --test-dir build --output-on-failure
```

Expected: PASS.

- [ ] **Step 8: Verify the tests can actually fail**

Remove `claim_slug` from the `reserved` set. Expected: "a page slugged 'claim' is refused" FAILS. Revert.

- [ ] **Step 9: Commit**

```bash
git add src/pages/claim_page.hpp src/pages/claim_page.cpp src/paths.hpp \
        src/northtown_app.hpp src/northtown_app.cpp src/content/seed_loader.cpp \
        tests/test_paths.cpp tests/test_seed_loader.cpp
git commit -m "feat(auth): add the claim page and reserve its slug

Unknown, expired and already-redeemed tokens all render one identical
page, so the URL cannot be used to probe which tokens ever existed. A
rejected password does not consume the link, so a member who picks
something too short can simply try again.

'claim' joins the reserved slug list, derived from paths::claim_prefix
rather than written out a second time — a duplicated literal is exactly
how that list drifted before."
```

---

## Task 14: The session cookie

**Files:**
- Create: `src/auth/session_cookie.hpp`, `src/auth/session_cookie.cpp`
- Create: `tests/test_session_cookie.cpp`
- Modify: `src/northtown_app.hpp`, `src/northtown_app.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 6's session tokens.
- Produces: `auth::session_cookie_name` (`std::string_view`, `"northtown_session"`); `auth::make_session_cookie(const std::string& raw_token, bool secure) -> Wt::Http::Cookie`; `auth::make_removal_cookie() -> Wt::Http::Cookie`.

The cookie attributes are extracted into a pure function precisely because they are the part most likely to be wrong and the part hardest to see from the outside. Whether the cookie is actually *set* is proved by the e2e suite in Task 17, not here — that needs a live server and a real browser.

- [ ] **Step 1: Write the failing test**

Create `tests/test_session_cookie.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <chrono>

#include "auth/session_cookie.hpp"

TEST_CASE("the session cookie is HttpOnly, SameSite=Strict, and rooted at /")
{
	const auto cookie = auth::make_session_cookie("abc123", false);

	CHECK(cookie.name() == auth::session_cookie_name);
	CHECK(cookie.value() == "abc123");
	CHECK(cookie.httpOnly());
	CHECK(cookie.sameSite() == Wt::Http::Cookie::SameSite::Strict);
	// Wt defaults a cookie's path to the deployment path. The gate lives at
	// /members and claim links at /claim/<token>, so anything narrower than
	// "/" would mean signing in on one and being signed out on the other.
	CHECK(cookie.path() == "/");
}

TEST_CASE("the Secure flag follows the connection, it is not hardcoded")
{
	// altinf hardcodes Secure, which silently drops the cookie over plain
	// HTTP — and this project's documented dev loop is http://0.0.0.0:9110
	// with no TLS, so sign-in would simply never work locally.
	CHECK_FALSE(auth::make_session_cookie("abc123", false).secure());
	CHECK(auth::make_session_cookie("abc123", true).secure());
}

TEST_CASE("the session cookie carries the 14-day lifetime")
{
	const auto cookie = auth::make_session_cookie("abc123", true);
	CHECK(cookie.maxAge() == std::chrono::seconds{14 * 24 * 60 * 60});
}

TEST_CASE("the removal cookie matches on name and path")
{
	// A browser only drops a cookie when the removal matches its path. Getting
	// this wrong leaves a signed-out user still carrying a (now dead) token.
	const auto removal = auth::make_removal_cookie();
	CHECK(removal.name() == auth::session_cookie_name);
	CHECK(removal.path() == "/");
}
```

- [ ] **Step 2: Register the test executable**

```cmake
# test_session_cookie — the cookie attributes, which are easy to get wrong and
# invisible from outside. Whether it is actually set is an e2e question.
add_executable(test_session_cookie test_session_cookie.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/session_cookie.cpp)
target_include_directories(test_session_cookie PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_session_cookie PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_session_cookie)
```

- [ ] **Step 3: Run to verify it fails**

```bash
cmake -S . -B build && cmake --build build -j 2>&1 | tail -20
```

Expected: compile FAILS with `auth/session_cookie.hpp: No such file or directory`.

- [ ] **Step 4: Write `src/auth/session_cookie.hpp`**

```cpp
#pragma once

#include <Wt/Http/Cookie.h>

#include <string>
#include <string_view>

namespace auth
{
	inline constexpr std::string_view session_cookie_name = "northtown_session";

	// The cookie carrying a raw session token.
	//
	// `secure` is a parameter rather than a constant on purpose: it comes from
	// WEnvironment::urlScheme(). altinf hardcodes Secure, which means the
	// browser silently drops the cookie over plain HTTP — and this project's
	// documented dev loop has no TLS, so sign-in would never work locally.
	Wt::Http::Cookie make_session_cookie(const std::string& raw_token, bool secure);

	// The matching removal. A browser only drops a cookie when the name AND
	// path match, so this must stay in step with the setter above.
	Wt::Http::Cookie make_removal_cookie();
} // namespace auth
```

- [ ] **Step 5: Write `src/auth/session_cookie.cpp`**

```cpp
#include "session_cookie.hpp"

#include <chrono>

#include "user_db.hpp"

namespace auth
{
	namespace
	{
		// Rooted at "/" rather than Wt's default of the deployment path: the
		// gate is at /members and claim links at /claim/<token>, so anything
		// narrower would sign someone in on one and out on the other.
		constexpr auto cookie_path = "/";
	} // namespace

	Wt::Http::Cookie make_session_cookie(const std::string& raw_token, bool secure)
	{
		Wt::Http::Cookie cookie{std::string{session_cookie_name},
		                        raw_token,
		                        std::chrono::seconds{session_lifetime_days * 24 * 60 * 60}};
		cookie.setPath(cookie_path);
		cookie.setHttpOnly(true);
		// Strict is also what makes CSRF a non-issue for the form posts behind
		// the gate: a cross-site request simply arrives without the cookie.
		cookie.setSameSite(Wt::Http::Cookie::SameSite::Strict);
		cookie.setSecure(secure);
		return cookie;
	}

	Wt::Http::Cookie make_removal_cookie()
	{
		Wt::Http::Cookie cookie{std::string{session_cookie_name}};
		cookie.setPath(cookie_path);
		return cookie;
	}
} // namespace auth
```

- [ ] **Step 6: Wire it into `northtown_app`**

In `northtown_app.hpp`, add a member:

```cpp
	// The raw token from this browser's cookie, kept so sign-out can delete
	// the matching row rather than only clearing the browser's copy.
	std::string m_session_token;
	bool        m_secure_connection{false};
```

In `northtown_app.cpp`, add `#include "auth/session_cookie.hpp"`, set `m_secure_connection{env.urlScheme() == "https"}` in the initialiser list, and restore the session **before** the shell is built (the nav and the gate both need to know who is viewing on the very first render):

```cpp
	// Restore before anything renders. Progressive bootstrap means the first
	// response is plain server-side HTML, so a session restored after the shell
	// was built would show a signed-out page to a signed-in visitor until they
	// clicked something.
	if(const auto* const raw = env.getCookie(std::string{auth::session_cookie_name}))
	{
		if(m_users->verify_session_token(*raw, m_session))
		{
			m_session_token = *raw;
		}
		else
		{
			// Expired or revoked. Clearing it stops the browser re-sending a
			// dead token on every request for the next fortnight.
			removeCookie(auth::make_removal_cookie());
		}
	}
```

Then replace the two no-op callbacks in `make_render_context()`:

```cpp
	                      [this](const std::string& raw_session_token) {
		                      m_session_token = raw_session_token;
		                      setCookie(auth::make_session_cookie(raw_session_token, m_secure_connection));
	                      },
	                      [this] {
		                      // Delete the row, not just the browser's copy: a
		                      // cookie that has been copied must stop working
		                      // at sign-out rather than at expiry.
		                      m_users->delete_session_token(m_session_token);
		                      m_session_token.clear();
		                      removeCookie(auth::make_removal_cookie());
	                      }};
```

- [ ] **Step 7: Run the suite**

```bash
cmake -S . -B build && cmake --build build -j && ctest --test-dir build --output-on-failure
```

Expected: PASS, 4 new test cases.

- [ ] **Step 8: Verify the tests can actually fail**

Change `cookie.setSecure(secure)` to `cookie.setSecure(true)`. Expected: "the Secure flag follows the connection, it is not hardcoded" FAILS. Revert.

- [ ] **Step 9: Commit**

```bash
git add src/auth/session_cookie.hpp src/auth/session_cookie.cpp src/northtown_app.hpp src/northtown_app.cpp \
        tests/test_session_cookie.cpp tests/CMakeLists.txt
git commit -m "feat(auth): carry the session in an application-owned cookie

Secure is derived from the request scheme rather than hardcoded. altinf
hardcodes it, which silently drops the cookie over plain HTTP — and this
project's documented dev loop has no TLS, so sign-in would never work
locally.

The session is restored before the shell is built. Progressive bootstrap
means the first response is plain server-side HTML, so restoring later
would render a signed-out page to a signed-in visitor until they clicked
something.

Sign-out deletes the stored row as well as the cookie. A rejected cookie
is cleared on the spot rather than re-sent for the next fortnight."
```

---

## Task 15: `--create-admin`

**Files:**
- Modify: `src/main.cpp`
- Test: manual, plus the e2e suite in Task 17 (which uses this to provision its test admin)

**Interfaces:**
- Consumes: Task 3's `create_user`, Task 13's `paths::claim_prefix`.
- Produces: the `--create-admin <username>` command-line mode.

This runs in `main()` and exits, so it has no unit test of its own — its behaviour is proved by the e2e suite, which depends on it to create the account every members spec signs in with. That is a real gate, not a gap: if `--create-admin` prints the wrong thing or creates nothing, every members spec fails.

- [ ] **Step 1: Add the argument helper**

In `src/main.cpp`'s anonymous namespace, beside `media_dir_from_args`:

```cpp
	// One-shot provisioning mode. Returns the requested username, or empty if
	// the flag is absent.
	std::string create_admin_from_args(int argc, char** argv)
	{
		for(int i = 1; i + 1 < argc; ++i)
		{
			if(std::string{argv[i]} == "--create-admin")
			{
				return std::string{argv[i + 1]};
			}
		}
		return {};
	}
```

- [ ] **Step 2: Handle it before the server starts**

In `main()`, immediately after `const auto media_dir = …` and **before** the seeding block:

```cpp
		// One-shot: create the first administrator and exit. Deliberately in
		// main() rather than in the application constructor, which is where
		// altinf does the equivalent — there it fires on a user's first HTTP
		// request, so a misconfiguration surfaces as a broken page rather than
		// a failed start. Everything else this project does at boot fails at
		// boot, and this matches.
		if(const auto admin_username = create_admin_from_args(argc, argv); !admin_username.empty())
		{
			auth::user_db users{db_path};

			const auto created =
			  users.create_user(admin_username, admin_username, auth::role::admin, 0);
			if(!created.has_value())
			{
				switch(created.error())
				{
				case auth::create_error::username_taken:
					std::cerr << "--create-admin: an account named '" << admin_username
					          << "' already exists. No claim link was created.\n";
					break;
				case auth::create_error::invalid_username:
					std::cerr << "--create-admin: '" << admin_username
					          << "' is not a usable username. Use lowercase letters, digits, and "
					             ". - _ only, at most 64 characters.\n";
					break;
				case auth::create_error::none:
					break;
				}
				return 1;
			}

			// No password is set here and none is read from the environment.
			// The account is finished through the same claim link every other
			// member uses, so there is one provisioning mechanism rather than
			// two — and no password ever passes through a shell history.
			std::cout << "created admin account '" << admin_username << "'\n";
			std::cout << "claim link: " << paths::claim_prefix << created->claim_token << "\n";
			std::cout << "This link works once and expires in " << auth::claim_lifetime_days
			          << " days. Open it on the running site to choose a password.\n";
			return 0;
		}
```

Add `#include "auth/user_db.hpp"` to the includes.

- [ ] **Step 3: Verify by hand**

```bash
cmake --build build -j
rm -rf /tmp/ntr-admin-check && mkdir -p /tmp/ntr-admin-check
cp -r content /tmp/ntr-admin-check/content
./build/northtown --approot /tmp/ntr-admin-check --create-admin coach1
```

Expected: exit status 0, three lines, the second matching `claim link: /claim/<64 hex characters>`.

```bash
./build/northtown --approot /tmp/ntr-admin-check --create-admin coach1; echo "exit=$?"
```

Expected: exit status 1 and the "already exists" message, with no second link minted.

```bash
./build/northtown --approot /tmp/ntr-admin-check --create-admin "Coach One"; echo "exit=$?"
```

Expected: exit status 1 and the invalid-username message.

- [ ] **Step 4: Verify the whole loop end to end**

Start the server against that same approot and follow the link from the first run:

```bash
./build/northtown --approot /tmp/ntr-admin-check \
  --docroot "build/resources;/css,/js,/fonts,/wt-resources" \
  --http-address 0.0.0.0 --http-port 9110 \
  --config wt_config.template.xml
```

Open the printed `/claim/<token>` path, set a password, then sign in at `/members`. Confirm the account panel appears and shows the Accounts list (the account is an admin, so it holds `manage_users`). Then confirm the same claim URL now renders "This link is no longer valid".

- [ ] **Step 5: Commit**

```bash
git add src/main.cpp
git commit -m "feat(auth): add --create-admin

Creates the first administrator and prints a claim link, then exits. No
password is set here and none is read from the environment: the account is
finished through the same claim link every other member uses, so there is
one provisioning mechanism rather than two and no password passes through
a shell history.

It runs in main() rather than in the application constructor. altinf does
the equivalent in its constructor, where a misconfiguration surfaces on a
user's first HTTP request; everything else this project does at boot fails
at boot."
```

---

## Task 16: Styles

**Files:**
- Create: `resources/scss/_members.scss`
- Modify: `resources/scss/northtown.scss`, `resources/scss/_forms.scss`

**Interfaces:**
- Consumes: `_variables.scss`.
- Produces: no C++ interface. Style classes: `.section-members`, `.members-form`, `.account-panel`, `.account-identity`, `.account-role`, `.signin-methods`, `.user-admin`, `.user-list`, `.user-row`, `.user-row-pending`, `.claim-link`, `.claim-page`, `.button-secondary`, `.button-danger`, `.field-help`.

**The one rule that matters here:** no raw hex anywhere outside `_variables.scss`. `docs/known-issues.md` records that gates 1 and 2 are only as strong as that discipline, and that nothing enforces it. Everything below uses existing variables, and **no new contrast pair is introduced** — a `.button-danger` styled red would need one, and red-as-the-only-signal is what WCAG 1.4.1 forbids anyway, so it is styled by weight and border like the existing error states.

- [ ] **Step 1: Generalise the form width rule**

In `_forms.scss`, change `.contact-form { max-width: 36rem; }` to:

```scss
.contact-form,
.members-form {
  max-width: 36rem;
}
```

- [ ] **Step 2: Add the field-help style to `_forms.scss`**

```scss
// Guidance shown before a control, not an error. Distinct from .field-error so
// a screen reader announcing the described-by target does not confuse the two.
.field-help {
  margin-bottom: v.$space-sm;
  color: v.$text-muted;
}
```

- [ ] **Step 3: Create `resources/scss/_members.scss`**

```scss
@use 'variables' as v;

// The /members gate and the claim page.
//
// Every colour here comes from _variables.scss. Nothing declares a raw hex:
// gates 1 and 2 cannot see a value written directly into a component rule,
// and this file is exactly the kind of place that discipline slips.

.section-members {
  margin-bottom: v.$space-lg;
}

.account-panel {
  max-width: 36rem;
}

.account-identity {
  font-weight: 600;
  font-size: v.$size-large;
}

.account-role {
  color: v.$text-muted;
  margin-bottom: v.$space-md;
}

.signin-methods {
  list-style: none;
  padding: 0;
  margin: 0 0 v.$space-md;
}

.signin-methods li {
  padding: v.$space-sm 0;
  border-bottom: 1px solid v.$purple-pale;
}

// A secondary action: same hit area and focus treatment as the primary
// button, distinguished by fill rather than by colour alone.
.button-secondary {
  background: v.$white;
  color: v.$text-link;
  border: 2px solid v.$brand-purple;
}

// Deliberately not red. Red as the only signal fails WCAG 1.4.1, and a new
// hue would need its own contrast pair; the weight and border carry it, and
// the button's text says "Delete".
.button-danger {
  background: v.$white;
  color: v.$text-body;
  border: 3px solid v.$ink;
  font-weight: 700;
}

.user-admin {
  margin-top: v.$space-lg;
  padding-top: v.$space-md;
  border-top: 2px solid v.$purple-pale;
}

.user-list {
  list-style: none;
  padding: 0;
  margin: 0;
}

.user-row {
  display: flex;
  flex-wrap: wrap;
  gap: v.$space-sm;
  align-items: baseline;
  padding: v.$space-sm 0;
  border-bottom: 1px solid v.$purple-pale;
}

.user-row-name {
  font-weight: 600;
}

.user-row-role,
.user-row-pending {
  color: v.$text-muted;
}

// The one string on the page that cannot be recovered if it is missed, so it
// is given weight and allowed to wrap rather than being truncated.
.claim-link {
  margin-top: v.$space-md;
  padding: v.$space-sm;
  background: v.$surface;
  color: v.$text-body-surface;
  border: 2px solid v.$brand-purple;
  font-weight: 600;
  overflow-wrap: anywhere;
}

.claim-page .members-form {
  margin-top: v.$space-md;
}
```

If `$size-large`, `$purple-pale` or `$surface` are named differently in `_variables.scss`, use the actual names — read that file first rather than assuming these.

- [ ] **Step 4: Register the partial**

In `northtown.scss`, add `@use 'members';` after `@use 'forms';`.

- [ ] **Step 5: Rebuild and run the contrast gates**

```bash
cmake -S . -B build && cmake --build build -j && ctest --test-dir build -R contrast_css --output-on-failure
```

Expected: PASS. The SCSS compile itself is gate 1; a pair that cannot meet its ratio breaks the build before this runs.

- [ ] **Step 6: Confirm no raw hex was introduced**

```bash
grep -nE '#[0-9a-fA-F]{3,8}\b' resources/scss/*.scss | grep -v '_variables.scss'
```

Expected: no output. Any hit is a value invisible to both compile-time gates and must be moved into `_variables.scss`.

- [ ] **Step 7: Commit**

```bash
git add resources/scss/_members.scss resources/scss/northtown.scss resources/scss/_forms.scss
git commit -m "style: add the members gate and claim page styles

Every colour comes from _variables.scss and no new contrast pair is
introduced. The delete control is deliberately not red: red as the only
signal fails WCAG 1.4.1, and a new hue would need its own pair — weight
and border carry it instead, and the button's text says Delete."
```

---

## Task 17: End-to-end coverage

**Files:**
- Create: `e2e/specs/members.spec.ts`
- Modify: `e2e/playwright.config.ts`

**Interfaces:**
- Consumes: Task 15's `--create-admin`, everything before it.
- Produces: no code interface.

Unlike the tier-2 renderers, **this suite gets real accessibility coverage.** `docs/known-issues.md` records that alumni, staff and event renderers are only ever scanned in their empty state because real people cannot exist in CI. Test accounts are not real people, so every auth state is scanned for real.

- [ ] **Step 1: Provision a test admin in the web server command**

In `e2e/playwright.config.ts`, insert a `--create-admin` invocation between the content copy and the server launch:

```ts
  webServer: {
    command: [
      `rm -rf ${TEST_DIR} &&`,
      `mkdir -p ${TEST_DIR} &&`,
      `cp -r ${CONTENT_DIR} ${TEST_DIR}/content &&`,
      // One-shot: create the admin the members specs sign in as, and keep its
      // claim link where the spec can read it. The raw token exists only in
      // this output — the database holds its hash — so capturing it here is
      // the only way a test can ever follow the link.
      `${BINARY} --approot ${TEST_DIR} --create-admin ${ADMIN_USERNAME} > ${TEST_DIR}/admin-claim.txt &&`,
      BINARY,
      `--approot ${TEST_DIR}`,
      // ... unchanged flags
    ].join(' '),
```

and above the config, beside the other constants:

```ts
// The account members.spec.ts signs in as. Created by --create-admin in the
// webServer command below, before the server starts.
const ADMIN_USERNAME = 'e2e-admin';
const ADMIN_PASSWORD = 'e2e-test-passphrase';
export const adminCredentials = { username: ADMIN_USERNAME, password: ADMIN_PASSWORD };
export const claimLinkFile = path.join(TEST_DIR, 'admin-claim.txt');
```

- [ ] **Step 2: Write `e2e/specs/members.spec.ts`**

```ts
import { test, expect } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';
import { readFileSync } from 'node:fs';

import { adminCredentials, claimLinkFile } from '../playwright.config';

// The claim link is printed once, by --create-admin, before the server starts.
// The database holds only its hash, so this file is the only place the raw
// token exists — exactly the property the design is aiming for.
function readClaimPath(): string {
  const output = readFileSync(claimLinkFile, 'utf8');
  const match = output.match(/\/claim\/[0-9a-f]{64}/);
  if (!match) {
    throw new Error(`e2e: no claim link in --create-admin output:\n${output}`);
  }
  return match[0];
}

// Claiming is single-use, so it must happen exactly once for the whole run and
// every later test reuses the resulting password. serial mode is what
// guarantees that ordering rather than hoping for it.
test.describe.configure({ mode: 'serial' });

test.describe('member accounts', () => {
  test('an invalid claim token renders an explanation, not a 404', async ({ page }) => {
    const response = await page.goto(`/claim/${'0'.repeat(64)}`);

    // Deliberately not a 404: the person following the link did nothing wrong.
    expect(response?.status()).toBeLessThan(400);
    await expect(page.locator('main')).toContainText('no longer valid');
  });

  test('the signed-out gate shows a sign-in form and no account panel', async ({ page }) => {
    await page.goto('/members');
    await expect(page.locator('#signin-username')).toBeVisible();
    await expect(page.locator('#signin-password')).toHaveAttribute('type', 'password');
    await expect(page.locator('.account-panel')).toHaveCount(0);
    await expect(page.locator('.user-admin')).toHaveCount(0);
  });

  test('every sign-in control has a real label', async ({ page }) => {
    await page.goto('/members');
    for (const id of ['signin-username', 'signin-password']) {
      const label = page.locator(`label[for="${id}"]`);
      await expect(label).toHaveCount(1);
      await expect(label).not.toBeEmpty();
    }
  });

  test('a wrong password fails without saying which part was wrong', async ({ page }) => {
    await page.goto('/members');
    await page.locator('#signin-username').fill('no-such-person');
    await page.locator('#signin-password').fill('not-the-password');
    await page.locator('.button-primary').click();

    const summary = page.locator('#signin-summary');
    await expect(summary).toBeVisible();
    // Focus moves to the summary so a screen-reader user learns it failed.
    await expect(page.locator(':focus')).toHaveAttribute('id', 'signin-summary');

    // The message must not distinguish "no such user" from "wrong password".
    const text = (await summary.textContent()) ?? '';
    expect(text).not.toMatch(/username.*(not found|does not exist|unknown)/i);
    await expect(page.locator('.account-panel')).toHaveCount(0);
  });

  test('claiming the account sets a password, and the link then stops working', async ({ page }) => {
    const claimPath = readClaimPath();

    await page.goto(claimPath);
    await expect(page.locator('#claim-password')).toBeVisible();

    // A rejected password must not consume the link.
    await page.locator('#claim-password').fill('short');
    await page.locator('.claim-submit').click();
    await expect(page.locator('#claim-summary')).toBeVisible();
    await expect(page.locator('#claim-password')).toHaveAttribute('aria-invalid', 'true');

    await page.locator('#claim-password').fill(adminCredentials.password);
    await page.locator('.claim-submit').click();
    await expect(page.locator('main')).toContainText('password is set');

    // Single use: the same link is now spent.
    await page.goto(claimPath);
    await expect(page.locator('main')).toContainText('no longer valid');
  });

  test('signing in shows the account panel, and the admin list for an admin', async ({ page }) => {
    await page.goto('/members');
    await page.locator('#signin-username').fill(adminCredentials.username);
    await page.locator('#signin-password').fill(adminCredentials.password);
    await page.locator('.button-primary').click();

    await expect(page.locator('.account-panel')).toBeVisible();
    await expect(page.locator('.signin-methods')).toBeVisible();
    // The admin holds manage_users, so the accounts panel is present.
    await expect(page.locator('.user-admin')).toBeVisible();
    await expect(page.locator('#signin-username')).toHaveCount(0);
  });

  test('the signed-in states pass axe with no exclusions', async ({ page }) => {
    await page.goto('/members');
    await page.locator('#signin-username').fill(adminCredentials.username);
    await page.locator('#signin-password').fill(adminCredentials.password);
    await page.locator('.button-primary').click();
    await expect(page.locator('.account-panel')).toBeVisible();

    // Unlike the tier-2 renderers in known-issues.md, this state can exist in
    // CI: test accounts are not real people. So it gets scanned for real.
    const results = await new AxeBuilder({ page }).analyze();
    expect(results.violations).toEqual([]);
  });

  test('the session survives a reload and ends at sign-out', async ({ page }) => {
    await page.goto('/members');
    await page.locator('#signin-username').fill(adminCredentials.username);
    await page.locator('#signin-password').fill(adminCredentials.password);
    await page.locator('.button-primary').click();
    await expect(page.locator('.account-panel')).toBeVisible();

    // The cookie, not Wt's session, is what carries this across a reload.
    await page.reload();
    await expect(page.locator('.account-panel')).toBeVisible();

    await page.locator('.button-secondary').click();
    await expect(page.locator('#signin-username')).toBeVisible();

    await page.reload();
    await expect(page.locator('#signin-username')).toBeVisible();
    await expect(page.locator('.account-panel')).toHaveCount(0);
  });

  test('sign-in works with JavaScript disabled', async ({ browser }) => {
    // Progressive bootstrap means the first response is plain server-side
    // HTML. A gate that only works after the JS upgrade would lock out anyone
    // on a school-managed browser with scripting restricted.
    const context = await browser.newContext({ javaScriptEnabled: false });
    const page = await context.newPage();

    await page.goto('/members');
    await page.locator('#signin-username').fill(adminCredentials.username);
    await page.locator('#signin-password').fill(adminCredentials.password);
    await page.locator('.button-primary').click();

    await expect(page.locator('.account-panel')).toBeVisible();
    await context.close();
  });
});
```

- [ ] **Step 3: Confirm the route sweep still covers `/members`**

`e2e/routes.ts` already lists `/members` as published with heading `Members`. The page title is unchanged, so no edit is needed — but verify, because the `members_gate` section replaced the page's only section:

```bash
cd e2e && npx playwright test specs/routes.spec.ts
```

Expected: PASS. If the `<h1>` assertion fails, the page title in `content/pages.json` was changed by accident in Task 11 — restore it rather than editing `routes.ts`.

- [ ] **Step 4: Run the whole e2e suite**

```bash
cd e2e && npm test
```

Expected: PASS, including `a11y.spec.ts`, which now scans the signed-out gate as part of its published-route sweep.

- [ ] **Step 5: Verify the tests can actually fail**

Temporarily change `members_section::build_account_panel` to render the admin panel unconditionally, rebuild, and re-run.

Expected: no members spec catches it — the admin *is* an admin. This is the honest limit of the e2e layer here, and it is why "the admin user list appears only for a session holding manage_users" is pinned as a widget test in Task 11 against a student and a mentor session. Note it and revert.

Then temporarily make sign-out clear only the cookie (skip `delete_session_token`). Expected: "the session survives a reload and ends at sign-out" still passes — the browser has no cookie either way. This is the limit that makes the `user_db` test in Task 6 load-bearing. Revert.

- [ ] **Step 6: Commit**

```bash
git add e2e/specs/members.spec.ts e2e/playwright.config.ts
git commit -m "test(e2e): cover the full account lifecycle

Claim, sign in, reload, sign out, and sign-in with JavaScript disabled,
plus an axe scan of the signed-in states.

The axe coverage is worth calling out: known-issues records that the
tier-2 renderers are only ever scanned empty, because real people cannot
exist in CI. Test accounts are not real people, so these states are
scanned for real.

The claim link is read from --create-admin's captured output, because the
raw token exists nowhere else once the server has stored its hash."
```

---

## Task 18: Documentation and final verification

**Files:**
- Modify: `README.md`, `docs/known-issues.md`, `CLAUDE.md`

- [ ] **Step 1: Update `README.md`**

Add a section after "Run", documenting provisioning:

```markdown
## Accounts

There is no public registration. The first administrator is created from the
command line, and everyone else is created by a coach or admin from the
Members page. Nobody's password ever passes through someone else's hands:
account creation mints a single-use claim link, and the member chooses their
own password when they open it.

```bash
./build/northtown --approot /tmp/ntr-dev --create-admin coach1
```

This prints a `/claim/<token>` path and exits. Open it on the running site to
choose a password, then sign in at `/members`. The link works **once** and
expires after 7 days; if it lapses, create a new one — an existing username is
refused, so re-run with a different name or mint a fresh link from the Members
page.

Roles are `student`, `parent`, `mentor`, `coach`, `admin`. Only `coach` and
`admin` can administer accounts. Mentors deliberately hold nothing: being a
mentor is not by itself grounds for creating accounts or changing someone's
role.

**Password rules follow NIST SP 800-63B**: at least 8 characters, no
composition requirements, and no expiry. That is deliberate — required symbols
and forced rotation are known to produce weaker passwords, not stronger ones.

**Removing an account removes it.** The user row and every token belonging to
it are deleted; the audit trail survives but references people by id only, so
nothing of the person's name remains. This is the account-side equivalent of
removing someone from `media/manifest.json`, and a takedown request will
usually mean doing both.
```

Also update the "Test" section to mention the new suites, and the reserved-slug list to include `claim`.

- [ ] **Step 2: Update `docs/known-issues.md`**

Retire two entries and add what this sub-project defers:

- Delete the "`/members` is a published placeholder" paragraph — it is no longer true. Keep the GoDaddy migration note that follows it, which still is.
- Delete the "`rate_limiter` never evicts empty deques" bullet.
- Update "Contact submissions have no admin view" to name sub-project 3 rather than 2, since that moved.

Add, under "Deferred technical debt":

```markdown
- **`user_db::can_remove_credential()` always returns false.** With a password
  as the only credential type, removing it would always leave the account
  unreachable, so the account panel never renders a "Remove password" control.
  It is a real, tested function rather than a disabled branch in the widget
  precisely so the second sign-in method is additive: change that one body to
  "more than one credential is present", implement `unset_password` behind it,
  and the button appears without `members_section` changing.
- **Sign-in rate limiting is per-process and in-memory**, like the contact
  form's. Sufficient for this single-process deployment; a shared store becomes
  necessary only if the site is ever run multi-process.
- **There is no password reset without a coach.** A locked-out member needs
  someone with `manage_users` to mint a fresh claim link from the Members page.
  Workable at fifty people, and the clearest argument for prioritising outbound
  email as the next piece of work.
- **`--create-admin` has to run on the host**, so rolling accounts out depends
  on a deployment that does not exist yet. The Dockerfile is still unverified.
```

- [ ] **Step 3: Update `CLAUDE.md`**

Change the reserved-slug hazard to name the new entry:

```markdown
**Page slugs collide with paths Wt's httpd claims.** `seed_loader.cpp` reserves
them and fails loudly at seed time. That list is hand-maintained and has drifted
once — check it when adding a static prefix. `claim` is reserved for the same
reason `robots` is: `/claim/<token>` is dispatched before page lookup.
```

Add to "Read before changing anything":

```markdown
- `docs/superpowers/specs/2026-08-01-accounts-and-roles-design.md` — sub-project 2,
  and why this does not use the Wt::Auth widget stack
```

And update the closing line, which currently says sub-projects 2–4 each get their own spec, to record that 2 is done.

- [ ] **Step 4: Full verification**

```bash
rm -rf build && cmake -S . -B build && cmake --build build -j
ctest --test-dir build --output-on-failure
cd e2e && npm ci && npm test
```

Expected: everything PASSES from a clean build. Record the actual counts; do not claim a number that was not observed.

- [ ] **Step 5: Confirm the clean-checkout property still holds**

`README.md` promises that a checkout with no `media/` directory builds and passes its tests. Auth adds no media dependency, but verify rather than assume:

```bash
mv media media.bak 2>/dev/null || true
ctest --test-dir build --output-on-failure
mv media.bak media 2>/dev/null || true
```

Expected: PASS.

- [ ] **Step 6: Commit**

```bash
git add README.md docs/known-issues.md CLAUDE.md
git commit -m "docs: record how accounts are provisioned and what is deferred

Retires the /members placeholder entry and the rate-limiter eviction entry
from known-issues, both now untrue, and records what this sub-project
leaves behind — chiefly that there is no password reset without a coach,
and that rollout still depends on a deployment that does not exist."
```

- [ ] **Step 7: Request review**

Use `superpowers:requesting-code-review`. Auth is the one part of this site where a rendering bug is an authorization bug, and the review should specifically check: that no capability check was written as a role comparison; that no raw hex entered the SCSS; that every `user_db` guard is enforced server-side rather than only by a hidden control; and that no widget captured the `render_context` by reference.

---

## Self-Review

**Spec coverage.** Every section of `2026-08-01-accounts-and-roles-design.md` maps to a task:

| Spec section | Task |
|---|---|
| Module layout | 1–7, 11–14 |
| Authority model (five roles, one capability, mentors hold nothing) | 1, 11, 12 |
| Routing (`members_gate`, `/claim/`, reserved slug) | 11, 13 |
| Session state and `render_context` | 9, 14 |
| Schema (`"auth"` domain, text `role`, event vocabulary) | 3 |
| Sign-in (dummy hash, cookie flags, 14 days, rate limiting) | 5, 6, 8, 11, 14 |
| Provisioning (claim links, `--create-admin`) | 3, 4, 12, 15 |
| Claim redemption (single use, identical failures, NIST) | 2, 4, 13 |
| Designing for multiple sign-in methods | 4, 11, 18 |
| Account removal (hard delete, audit by id, two refusals) | 7, 12 |
| Accessibility | 10, 11, 13, 16, 17 |
| Error handling table | 5, 7, 11, 12, 13, 15 |
| Testing (unit, widget, delete-the-code, e2e, axe) | every task |
| Documentation deliverables | 18 |

**Deviations from the spec's file table, both deliberate:** `password_rules.{hpp,cpp}` is split out so policy is testable without a database, and the admin panel is `user_admin_widget.{hpp,cpp}` rather than living inside `members_section.cpp` — one file, one responsibility, and `members_section.cpp` was already the longest new file without it. `form_field.{hpp,cpp}` and `session_cookie.{hpp,cpp}` are likewise splits rather than new responsibilities.

**Ordering constraint:** Task 12 uses `paths::claim_prefix`, which Task 13 introduces. Task 12 Step 4 notes this and adds the one-line constant if reached first. Nothing else runs ahead of its dependencies.

**Known limits, recorded rather than hidden:** Task 17 Step 5 demonstrates two things the e2e layer cannot catch, and names the unit tests that carry them instead. `--create-admin` has no unit test; the e2e suite depends on it working, which is a real gate rather than an absent one.

