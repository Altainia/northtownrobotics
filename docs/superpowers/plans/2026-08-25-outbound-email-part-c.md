# Outbound Email — Part C Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Let a member who has confirmed an email address reset their own password, without a coach.

**Architecture:** One new `user_db` function does the whole dangerous half atomically — look up by username, refuse unless a VERIFIED address is on file, mint a claim token, and hand back the token and the address. The unauthenticated caller never chooses a user id and never chooses an actor. `/members` grows a "Forgot your password?" form that says the same sentence whatever happened, and the existing `/claim/<token>` page does the actual password setting, unchanged.

**Tech Stack:** C++23, Wt 4.13.1, Wt::Dbo over SQLite, Catch2 3.

**Spec:** `docs/superpowers/specs/2026-08-24-outbound-email-design.md` (Part C)

## Global Constraints

- **A verified address, or nothing.** Unverified and absent are the same case: no mail, use a coach. `docs/known-issues.md` calls a fresh claim link "a complete takeover of the account it names", so mailing one to an address nobody proved they hold hands the account over. This is the security boundary of the whole feature.
- **The screen says the same sentence whatever happened** — unknown username, no address, unverified address, mail unconfigured, success. Anything else turns the form into an oracle for which usernames exist and which members have an address on file.
- **The unauthenticated caller never picks a user id or an actor.** `actor_id == 0` bypasses `user_db`'s permission checks by design (it is `--create-admin`'s convention), so exposing `mint_claim_token` to a web form with a caller-supplied id would be a privilege escalation waiting for one careless refactor. Part C adds ONE function that takes a username and does everything internally.
- **Rate-limited per IP and per username**, on the same limiter the email panel already uses — this button sends mail to an address a visitor named.
- **Reuse the existing claim machinery.** `redeem_claim` already sets the password hash on an already-claimed account, `mint_claim_token` already handles expiry and single use, and `/claim/<token>` already renders the form. Part C adds no new token type, no new expiry, and no new page.
- **Mail unconfigured is still a supported state.** The form must not appear at all when the site cannot send — the same rule Part B applied to the email panel, and for the same reason: a control that cannot work is worse than no control.
- **New `src/*.cpp` files need no CMake edit** (the root globs `src/*.cpp` with `CONFIGURE_DEPENDS`); new **test** targets go in `tests/CMakeLists.txt`.
- **House test discipline (`CLAUDE.md`):** break the code a test covers and confirm it fails before trusting it; `touch` a restored file before rebuilding.

---

### Task 1: `begin_password_reset` — the whole dangerous half, atomically

**Files:**
- Modify: `src/auth/user_db.hpp`
- Modify: `src/auth/user_db.cpp`
- Test: `tests/test_password_reset.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `mint_claim_token(long long user_id, long long actor_id, int lifetime_days = claim_lifetime_days)`, `verified_email(long long user_id) -> std::optional<std::string>`, `record_event_locked(actor_id, user_id, event_type)`, and the private helpers already in `user_db.cpp`.
- Produces:
  ```cpp
  struct reset_request
  {
      std::string address;   // the verified address the link must go to
      std::string raw_token; // the claim token, shown once and never stored
  };
  std::optional<reset_request> begin_password_reset(const std::string& username);
  ```

**Why this shape:** the caller is an unauthenticated web form. If it passed a user id and an actor, a careless later edit could let a visitor name any account and any actor — and `actor_id == 0` is exempt from every permission check in this class. Taking a username and returning only the address to mail means the caller cannot choose a victim and cannot choose an authority. `std::nullopt` covers every refusal, because the caller must not be able to tell them apart.

- [ ] **Step 1: Write the failing test**

Create `tests/test_password_reset.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

#include "auth/role.hpp"
#include "auth/user_db.hpp"

namespace
{
	long long make_member(auth::user_db& db, const std::string& username)
	{
		const auto created = db.create_user(username, username, auth::role::student, 0);
		REQUIRE(created.has_value());
		return created->user_id;
	}

	// An account with a CONFIRMED address — the only kind a reset may reach.
	long long make_confirmed_member(auth::user_db& db, const std::string& username,
	                                const std::string& address)
	{
		const auto id = make_member(db, username);
		REQUIRE(db.set_email(id, address, id) == auth::email_error::none);
		const auto token = db.mint_verification_token(id, id, address);
		REQUIRE(token.has_value());
		REQUIRE(db.redeem_verification(*token));
		return id;
	}
} // namespace

TEST_CASE("a member with a confirmed address gets a reset link for THAT address")
{
	auth::user_db db{":memory:"};
	const auto    id = make_confirmed_member(db, "ada", "ada@example.org");

	const auto request = db.begin_password_reset("ada");

	REQUIRE(request.has_value());
	CHECK(request->address == "ada@example.org");
	CHECK_FALSE(request->raw_token.empty());

	// The token really is a claim token: it names this account and can set a
	// password on it, which is the whole mechanism Part C reuses.
	CHECK(db.claim_token_user(request->raw_token) == id);
}

TEST_CASE("an account with an UNVERIFIED address gets nothing")
{
	// The security boundary. A claim link is a complete account takeover, so
	// it may only ever go to an address whose owner proved they hold it.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");
	REQUIRE(db.set_email(id, "ada@example.org", id) == auth::email_error::none);

	CHECK_FALSE(db.begin_password_reset("ada").has_value());
}

TEST_CASE("an account with no address gets nothing")
{
	auth::user_db db{":memory:"};
	make_member(db, "ada");

	CHECK_FALSE(db.begin_password_reset("ada").has_value());
}

TEST_CASE("an unknown username gets nothing, and mints no token")
{
	auth::user_db db{":memory:"};
	make_confirmed_member(db, "ada", "ada@example.org");

	CHECK_FALSE(db.begin_password_reset("nobody-by-that-name").has_value());
	// Nothing was minted for anyone: a request for a username that does not
	// exist must not produce a live link for an account that does.
	CHECK(db.claim_token_count() == 0);
}

TEST_CASE("the username lookup is exact, not fuzzy")
{
	// "ADA" and "ada " are different strings. A lookup that normalised them
	// would let somebody request a reset for an account by approximating its
	// name, which is the opposite of what a username is for.
	auth::user_db db{":memory:"};
	make_confirmed_member(db, "ada", "ada@example.org");

	CHECK_FALSE(db.begin_password_reset("ADA").has_value());
	CHECK_FALSE(db.begin_password_reset("ada ").has_value());
	CHECK_FALSE(db.begin_password_reset("").has_value());
}

TEST_CASE("a reset is recorded in the audit trail")
{
	// Somebody asking for a reset on an account is worth seeing in the
	// history, exactly as a coach-minted claim link is (claim_reissued).
	auth::user_db db{":memory:"};
	const auto    id = make_confirmed_member(db, "ada", "ada@example.org");

	REQUIRE(db.begin_password_reset("ada").has_value());

	const auto events = db.events_for(id);
	CHECK(std::any_of(events.begin(), events.end(),
	                  [](const auto& e) { return e.event_type == "reset_requested"; }));
}

TEST_CASE("a second request supersedes the first, leaving one live link")
{
	// Somebody who asks twice because the first mail was slow must not end up
	// with two live takeover links for their account.
	auth::user_db db{":memory:"};
	make_confirmed_member(db, "ada", "ada@example.org");

	const auto first = db.begin_password_reset("ada");
	REQUIRE(first.has_value());
	const auto second = db.begin_password_reset("ada");
	REQUIRE(second.has_value());

	CHECK(db.claim_token_count() == 1);
	CHECK_FALSE(db.claim_token_user(first->raw_token).has_value());
	CHECK(db.claim_token_user(second->raw_token).has_value());
}

TEST_CASE("the reset link actually sets a password when redeemed")
{
	// End to end through the machinery Part C reuses rather than replaces.
	auth::user_db db{":memory:"};
	const auto    id = make_confirmed_member(db, "ada", "ada@example.org");

	const auto request = db.begin_password_reset("ada");
	REQUIRE(request.has_value());

	const auto result = db.redeem_claim(request->raw_token, "a-perfectly-fine-passphrase");
	CHECK(result.error == auth::claim_error::none);
	CHECK(result.user_id == id);

	auth::session_data session;
	CHECK(db.authenticate("ada", "a-perfectly-fine-passphrase", session));
}
```

**Note for the implementer:** `claim_token_count()` may not exist. `user_db` already has `session_token_count()` and `verification_token_count()` under a comment saying they are present for tests and operational inspection — check whether a claim equivalent exists and add one in exactly that style if not. `claim_token_user` and `redeem_claim` DO exist; read their declarations before using them.

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL to compile — no `begin_password_reset`.

- [ ] **Step 3: Declare it in `src/auth/user_db.hpp`**

```cpp
		// What a reset needs in order to be sent: where it goes, and the link.
		struct reset_request
		{
			std::string address;
			std::string raw_token;
		};

		// Start a self-service password reset for `username`.
		//
		// Takes a USERNAME and no actor, deliberately. The caller is an
		// unauthenticated web form, and `actor_id == 0` is exempt from every
		// permission check in this class — so a function taking an id and an
		// actor would be one careless refactor away from letting a visitor
		// mint a takeover link for any account they can name. Here the caller
		// cannot choose a victim and cannot choose an authority.
		//
		// nullopt for EVERY refusal — unknown username, no address on file,
		// address present but unverified — because the caller must not be
		// able to tell them apart, and neither must the person using it.
		//
		// Mints an ordinary claim token: `redeem_claim` already sets a
		// password on an already-claimed account, so Part C reuses the whole
		// mechanism rather than inventing a second one. Any previous claim
		// token for the account is replaced, so asking twice leaves ONE live
		// link rather than two.
		std::optional<reset_request> begin_password_reset(const std::string& username);
```

- [ ] **Step 4: Implement in `src/auth/user_db.cpp`**

```cpp
	std::optional<user_db::reset_request> user_db::begin_password_reset(const std::string& username)
	{
		if(username.empty())
		{
			return std::nullopt;
		}

		// The lookup is exact, matching authenticate()'s own `where("username = ?")`.
		// Normalising here would let somebody request a reset for an account by
		// approximating its name.
		long long user_id = 0;
		{
			Wt::Dbo::Transaction t{m_dbo};
			const auto           user =
			  m_dbo.find<user_record>().where("username = ?").bind(username).resultValue();
			if(!user)
			{
				return std::nullopt;
			}
			user_id = user.id();
			t.commit();
		}

		// A VERIFIED address or nothing. verified_email() already collapses
		// "absent" and "present but unverified" into the same answer, which is
		// exactly the distinction this function must not make either.
		const auto address = verified_email(user_id);
		if(!address.has_value())
		{
			return std::nullopt;
		}

		// actor_id 0 — the system — because there is no actor: nobody is
		// signed in. That is safe HERE and only here, because this function
		// chose user_id itself from a username and refuses unless that account
		// has already proved the address the link will go to. It would not be
		// safe in a function whose caller supplied the id.
		const auto token = mint_claim_token(user_id, 0);
		if(!token.has_value())
		{
			return std::nullopt;
		}

		{
			Wt::Dbo::Transaction t{m_dbo};
			record_event_locked(user_id, user_id, "reset_requested");
			t.commit();
		}

		return reset_request{*address, *token};
	}
```

**Notes for the implementer:**
- Check whether `mint_claim_token` already deletes previous tokens for the account. If it does, the "one live link" test passes as written; if it does not, delete them inside `begin_password_reset` before minting, and say which you found in your report.
- `record_event_locked` requires a transaction to already be open; the block above opens one. Confirm against how other callers use it.
- Read `mint_claim_token`'s return type before unwrapping it — it is `std::expected<std::string, admin_error>`, not an optional.

- [ ] **Step 5: Register the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_password_reset — the self-service reset's dangerous half. The
# assertions that matter: an unverified address gets NOTHING (a claim link
# is a complete account takeover), an unknown username mints nothing at all,
# and asking twice leaves ONE live link rather than two.
add_executable(test_password_reset test_password_reset.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/user_db.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/auth_migrations.cpp
  ${CMAKE_SOURCE_DIR}/src/auth/password_rules.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_password_reset PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_password_reset PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 OpenSSL::Crypto)
catch_discover_tests(test_password_reset)
```

- [ ] **Step 6: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "confirmed address gets a reset|UNVERIFIED address gets nothing|no address gets nothing|unknown username gets nothing|lookup is exact|recorded in the audit|supersedes the first|actually sets a password"
```

Expected: 8 tests, all PASS.

- [ ] **Step 7: Break the code and confirm the tests catch it**

Change the verified-address guard to accept any address: replace `verified_email(user_id)` with a lookup of the raw `email` column. Rebuild, re-run.

Expected: "an account with an UNVERIFIED address gets nothing" FAILS. This is the single most important assertion in Part C — a claim link reaching an unproved address hands the account to whoever typed it. Restore, `touch src/auth/user_db.cpp`, rebuild.

- [ ] **Step 8: Run the whole suite**

```bash
ctest --test-dir build
```

- [ ] **Step 9: Commit**

```bash
git add src/auth/user_db.hpp src/auth/user_db.cpp tests/test_password_reset.cpp tests/CMakeLists.txt
git commit -m "feat(auth): begin_password_reset, for a confirmed address only

Takes a USERNAME and no actor, deliberately. The caller is an
unauthenticated web form, and actor_id == 0 is exempt from every permission
check in this class — so a function taking an id and an actor would be one
careless refactor away from letting a visitor mint a takeover link for any
account they can name. Here the caller chooses neither the victim nor the
authority.

nullopt for every refusal: unknown username, no address, unverified
address. The caller must not be able to tell them apart, because the form
that calls it must not become an oracle for which usernames exist.

Reuses the claim machinery whole — redeem_claim already sets a password on
an already-claimed account — so there is no second token type, no second
expiry, and no second page to keep in step."
```

---

### Task 2: compose the reset mail

**Files:**
- Create: `src/mail/reset_mail.hpp`
- Create: `src/mail/reset_mail.cpp`
- Test: `tests/test_reset_mail.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `mail::message`, `mail::message_kind::immediate` (`src/mail/message.hpp`); `paths::claim_prefix` (`"/claim/"`).
- Produces: `mail::message mail::compose_password_reset(const std::string& to, const std::string& raw_token, const std::string& site_url);`

**Why a separate pure function:** the same reason `compose_contact_digest` is one — what a message SAYS is the part most worth testing and the part a live SMTP server cannot help you check. Keeping it free of Wt types and of `user_db` means every assertion about the wording is a plain unit test.

- [ ] **Step 1: Write the failing test**

Create `tests/test_reset_mail.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "mail/reset_mail.hpp"

TEST_CASE("a reset mail carries a working link and nothing else identifying")
{
	const auto m = mail::compose_password_reset("ada@example.org", "deadbeef",
	                                            "https://northtownrobotics.com");

	CHECK(m.to == "ada@example.org");
	CHECK(m.kind == mail::message_kind::immediate);
	CHECK(m.body.find("https://northtownrobotics.com/claim/deadbeef") != std::string::npos);
}

TEST_CASE("a reset mail never names the account it is for")
{
	// The recipient knows which account is theirs. Naming the username in the
	// mail hands it to anyone who reads over their shoulder, or to whoever
	// receives a forwarded copy — and a username is half of a credential.
	const auto m = mail::compose_password_reset("ada@example.org", "deadbeef",
	                                            "https://northtownrobotics.com");

	CHECK(m.subject.find("ada") == std::string::npos);
	// The address IS the To: header, unavoidably — but it must not be
	// repeated into the body, where a forwarded copy would carry it further.
	CHECK(m.body.find("ada@example.org") == std::string::npos);
}

TEST_CASE("a reset mail says what to do if you did not ask for it")
{
	// Somebody who receives one they did not request needs to know that
	// ignoring it is safe and sufficient — otherwise the honest response to
	// an unexpected reset mail is alarm.
	const auto m = mail::compose_password_reset("ada@example.org", "deadbeef",
	                                            "https://northtownrobotics.com");

	CHECK(m.body.find("did not") != std::string::npos);
	CHECK(m.body.find("ignore") != std::string::npos);
}

TEST_CASE("a reset mail says how long the link lasts")
{
	// A link that silently stops working is a support request. auth's
	// claim_lifetime_days is 7.
	const auto m = mail::compose_password_reset("ada@example.org", "deadbeef",
	                                            "https://northtownrobotics.com");

	CHECK(m.body.find("7 days") != std::string::npos);
}

TEST_CASE("the link is built from the site url it was given, not a hardcoded host")
{
	// A hardcoded host is a link that works in production and silently points
	// at the wrong place everywhere else.
	const auto m = mail::compose_password_reset("ada@example.org", "tok",
	                                            "https://staging.example.org");

	CHECK(m.body.find("https://staging.example.org/claim/tok") != std::string::npos);
	CHECK(m.body.find("northtownrobotics.com") == std::string::npos);
}
```

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL to compile — `mail/reset_mail.hpp` does not exist.

- [ ] **Step 3: Write `src/mail/reset_mail.hpp`**

```cpp
#pragma once

#include <string>

#include "mail/message.hpp"

namespace mail
{
	// The message behind a self-service password reset.
	//
	// A pure function for the reason compose_contact_digest is one: what a
	// message SAYS is the part most worth testing and the part a live SMTP
	// server cannot help you check.
	//
	// It never names the account. The recipient knows which account is theirs,
	// and a username is half of a credential — putting it in mail hands it to
	// whoever reads over their shoulder or receives a forwarded copy.
	message compose_password_reset(const std::string& to, const std::string& raw_token,
	                               const std::string& site_url);
} // namespace mail
```

- [ ] **Step 4: Write `src/mail/reset_mail.cpp`**

```cpp
#include "mail/reset_mail.hpp"

#include "paths.hpp"

namespace mail
{
	message compose_password_reset(const std::string& to, const std::string& raw_token,
	                               const std::string& site_url)
	{
		message m;
		m.to      = to;
		m.kind    = message_kind::immediate;
		m.subject = "Set a new password for Northtown Robotics";

		// No username, and the address is not repeated into the body — see the
		// header comment. The link, what it does, how long it lasts, and what
		// to do if you did not ask for it.
		m.body = "Somebody asked to set a new password for a Northtown Robotics account "
		         "using this address.\n\n"
		         "Open this link to choose a new password:\n\n  " +
		         site_url + std::string{paths::claim_prefix} + raw_token +
		         "\n\nThe link works once and expires in 7 days.\n\n"
		         "If you did not ask for this, ignore this message. Nothing changes unless "
		         "the link is opened, and your current password still works.\n";

		return m;
	}
} // namespace mail
```

- [ ] **Step 5: Register the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_reset_mail — what the reset message says, and what it does not: no
# username (half a credential), no repeated address, a link built from the
# site URL it was handed rather than a hardcoded host, and an explicit "if
# you did not ask for this, ignore it".
add_executable(test_reset_mail test_reset_mail.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/reset_mail.cpp)
target_include_directories(test_reset_mail PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_reset_mail PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_reset_mail)
```

- [ ] **Step 6: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "reset mail"
```

Expected: 5 tests, all PASS.

- [ ] **Step 7: Break the code and confirm the tests catch it**

Add the recipient's address into the body — change the opening line to `"Somebody asked to set a new password for " + to + ".\n\n"`. Rebuild, re-run.

Expected: "a reset mail never names the account it is for" FAILS. Restore, `touch src/mail/reset_mail.cpp`, rebuild.

- [ ] **Step 8: Run the whole suite and commit**

```bash
ctest --test-dir build
git add src/mail/reset_mail.hpp src/mail/reset_mail.cpp tests/test_reset_mail.cpp tests/CMakeLists.txt
git commit -m "feat(mail): compose the password reset message

A pure function for the reason compose_contact_digest is one: what a
message says is the part most worth testing and the part a live SMTP
server cannot help you check.

It never names the account. The recipient knows which account is theirs,
and a username is half of a credential — putting one in mail hands it to
whoever reads over their shoulder or receives a forwarded copy. The
address is not repeated into the body either, only the To: header where it
is unavoidable.

It says the link works once, that it lasts 7 days, and that ignoring an
unexpected one is safe — because the honest reaction to an unexplained
reset mail is alarm, and the message should answer that."
```

---

### Task 3: the "Forgot your password?" form

**Files:**
- Modify: `src/widgets/members_section.hpp`
- Modify: `src/widgets/members_section.cpp`
- Test: `tests/test_members_section.cpp`

**Interfaces:**
- Consumes: `auth::user_db::begin_password_reset(const std::string& username) -> std::optional<auth::user_db::reset_request>` with fields `address` and `raw_token` (Task 1); `mail::compose_password_reset(to, raw_token, site_url) -> mail::message` (Task 2); `mail::service::send_now`, `mail::service::configured()`; `m_email_limiter`, `m_login_ip_limiter`, `m_site_url`, `m_mail` (existing members).
- Produces: `void members_section::build_reset_form();` and the widget ids `reset-username`, `reset-request`, `reset-summary`.

**Read first:** `members_section::build_signin_form` in the same file — this form sits beside it, uses the same helpers (`add_form_field`, `add_error_summary`, `set_field_error`, `now_ms`), and follows its conventions.

- [ ] **Step 1: Write the failing test**

Append to `tests/test_members_section.cpp`. Follow the file's existing fixture style — a configured-but-unreachable `mail::config` (host `127.0.0.1`, port 1) is what the other mail-dependent tests use:

```cpp
TEST_CASE("a signed-out visitor is offered a way to reset a forgotten password")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	// Build the signed-out members section with a CONFIGURED mail::config,
	// exactly as the email-panel tests above do.
	// Assert: find_by_id(widget, "reset-username") != nullptr
	//         find_by_id(widget, "reset-request")  != nullptr
}

TEST_CASE("with mail unconfigured, no reset form is offered at all")
{
	// The same rule the email panel follows: a control that cannot work is
	// worse than no control. Today's production is in this state.
	// Assert both ids are absent, and that the sign-in form is still present.
}

TEST_CASE("an unknown username gets the SAME sentence as a real one")
{
	// The whole point. Any difference here turns the form into an oracle for
	// which usernames exist and which members have a confirmed address.
	// Request a reset for a real confirmed account, capture the summary;
	// request one for "nobody-by-that-name" on a fresh widget, capture that
	// summary; assert the two strings are equal AND non-empty.
}

TEST_CASE("an account with an unverified address gets that same sentence too")
{
	// Set an address WITHOUT verifying it, request a reset, and assert the
	// summary matches the success wording. Nothing about the response may
	// reveal that the address is unconfirmed.
}

TEST_CASE("a reset for a confirmed account enqueues a message to the confirmed address")
{
	// Read the enqueued message back out of a file-backed mail::queue, the way
	// the email-panel's body test does. Assert:
	//   - exactly one message was enqueued
	//   - its `to` is the confirmed address
	//   - its body contains "<site_url>/claim/"
}

TEST_CASE("a reset for an unknown username enqueues nothing")
{
	// The response is identical, but the mail is not: nothing may be sent for
	// an account that does not exist.
}

TEST_CASE("requesting a reset spends the email budget, not the sign-in budget")
{
	// Cap the EMAIL limiter at 1, request twice, and assert the second request
	// enqueues nothing. Then, separately, cap the sign-in username limiter at
	// 1, request a reset, and assert a subsequent correct sign-in still
	// succeeds — a member locked out by asking for a reset is the failure this
	// separation exists to prevent.
}
```

**Note for the implementer:** these test bodies are described rather than written out, because they must match this file's existing fixture conventions exactly — how `make_members_section` is called, which helper reads a summary by id, and how a file-backed queue is opened for reading. Read the email-panel tests added in Part B (search for `email-save` and for the test that reads the enqueued message back) and mirror them. Write real assertions, not comments.

- [ ] **Step 2: Run them and watch them fail**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "forgotten password|no reset form|SAME sentence|unverified address gets that same|enqueues a message to the confirmed|unknown username enqueues nothing|spends the email budget"
```

Expected: FAIL — the ids do not exist.

- [ ] **Step 3: Declare `build_reset_form` in `src/widgets/members_section.hpp`**

Beside `build_signin_form`:

```cpp
	// The "Forgot your password?" form, shown to a signed-out visitor beneath
	// the sign-in form — and only when mail is configured, because a control
	// that cannot work is worse than no control.
	void build_reset_form();
```

- [ ] **Step 4: Implement it in `src/widgets/members_section.cpp`**

Call it from `rebuild()` immediately after `build_signin_form()`, then:

```cpp
void members_section::build_reset_form()
{
	// The same rule the email panel follows: with no mail server there is no
	// way to deliver a link, and offering the control anyway teaches people
	// that this site's buttons do not work.
	if(!m_mail.configured())
	{
		return;
	}

	auto* const form = m_body->addNew<Wt::WContainerWidget>();
	form->setStyleClass("members-form reset-form");

	auto* const heading = form->addNew<Wt::WText>();
	heading->setInline(false);
	heading->setHtmlTagName("h2");
	heading->setTextFormat(Wt::TextFormat::Plain);
	heading->setText("Forgot your password?");

	auto* const explain = form->addNew<Wt::WText>();
	explain->setInline(false);
	explain->setStyleClass("field-help");
	explain->setTextFormat(Wt::TextFormat::Plain);
	// Says plainly that this only works with a confirmed address, so somebody
	// without one is not left waiting for mail that will never come.
	explain->setText("If you have confirmed an email address on your account, we can send you a "
	                 "link to set a new password. If you have not, ask a coach for a new link "
	                 "instead.");

	auto* const summary = add_error_summary(form, "reset-summary");

	const auto username =
	  add_form_field(form, "reset-username", "Username", std::make_unique<Wt::WLineEdit>(), true);
	username.control->setAttributeValue("autocomplete", "username");

	auto* const submit = form->addNew<Wt::WPushButton>("Email me a link");
	submit->setId("reset-request");
	submit->setStyleClass("button");

	// One sentence, every outcome. Declared here so the success and refusal
	// paths cannot drift apart: the moment they differ, this form tells a
	// visitor which usernames exist and which members have a confirmed
	// address on file.
	static constexpr auto reset_response =
	  "If that account has a confirmed email address, a link is on its way. "
	  "It works once and expires in 7 days.";

	const auto request_reset = [this, summary, username] {
		const auto typed = username.control->valueText().toUTF8();

		// Blank costs nothing: validate before spending, the convention
		// build_signin_form already follows.
		if(typed.empty())
		{
			summary->setText(reset_response);
			summary->show();
			summary->setFocus();
			return;
		}

		// Both budgets: per address and per source. This button sends mail to
		// an address the visitor does not control and cannot see, so without a
		// limit it is a way to have the site repeatedly mail somebody else.
		const auto now = now_ms();
		if(!m_email_limiter.allow(typed, now) || !m_login_ip_limiter.allow(m_source_ip, now))
		{
			// The SAME sentence. A distinct "too many attempts" here would
			// tell a visitor they had found a real account.
			summary->setText(reset_response);
			summary->show();
			summary->setFocus();
			return;
		}

		if(const auto request = m_users.begin_password_reset(typed); request.has_value())
		{
			m_mail.send_now(mail::compose_password_reset(request->address, request->raw_token, m_site_url));
		}

		// Outside the if, always. The response does not depend on what
		// happened, which is the entire security property of this form.
		summary->setText(reset_response);
		summary->show();
		summary->setFocus();
	};

	submit->clicked().connect(request_reset);
	// Enter submits, as the sign-in form does — this is the same kind of form
	// and the same habit applies.
	username.control->enterPressed().connect(request_reset);
}
```

Add `#include "mail/reset_mail.hpp"` to the file's includes.

**Note for the implementer:** `static constexpr auto` inside a function body captured by a lambda is fine, but check it compiles as written under this project's flags; if not, make it a file-scope `constexpr auto` in the anonymous namespace beside `signin_failure_message`, which is the same shape.

- [ ] **Step 5: Run the tests and confirm they pass**

```bash
cmake --build build -j8 && ctest --test-dir build -R "forgotten password|no reset form|SAME sentence|unverified address gets that same|enqueues a message to the confirmed|unknown username enqueues nothing|spends the email budget"
```

Expected: 7 tests, all PASS.

- [ ] **Step 6: Break the code and confirm the tests catch it**

Make the refusal path say something different — change the rate-limited branch to `summary->setText("Too many attempts. Try again later.")`. Rebuild, re-run.

Expected: a test comparing the two responses FAILS. Restore, `touch src/widgets/members_section.cpp`, rebuild.

Then a second mutation, because it is the one that matters most: make the success path say `"A link is on its way."` and the not-found path say `"We do not know that username."`. Confirm "an unknown username gets the SAME sentence as a real one" FAILS. Restore and rebuild.

- [ ] **Step 7: Run the whole suite and the e2e suite**

```bash
ctest --test-dir build
cd e2e && npm test && cd ..
```

The e2e suite renders `/members` signed-out under axe with zero exclusions, and this adds a form to that page — a field without a real label or a heading out of order shows up there.

- [ ] **Step 8: Commit**

```bash
git add src/widgets/members_section.hpp src/widgets/members_section.cpp tests/test_members_section.cpp
git commit -m "feat(members): let a member with a confirmed address reset their own password

One sentence for every outcome — unknown username, no address, unverified
address, rate-limited, sent. The response is set outside the branch that
decides what happened, so success and refusal cannot drift apart: the
moment they differ, this form tells a visitor which usernames exist and
which members have a confirmed address on file.

Spends the email budget rather than the sign-in one. A member who asks for
a reset must not thereby be locked out of signing in, which is exactly what
sharing the budget would do.

Hidden entirely when mail is unconfigured — today's production — because a
control that cannot work is worse than no control."
```

---

### Task 4: close the debt item and document it

**Files:**
- Modify: `README.md`
- Modify: `docs/known-issues.md`

**Interfaces:**
- Consumes: everything above. Produces no code interfaces.

- [ ] **Step 1: Update `README.md`**

In the members/accounts section, after the paragraph about optional addresses:

```markdown
**A member with a confirmed address can reset their own password.** The
sign-in page offers "Forgot your password?"; the link that arrives sets a new
password through the same `/claim/<token>` page a coach-minted link uses, and
expires in 7 days. Without a confirmed address — or with mail unconfigured —
the form is not shown, and a locked-out member still asks a coach for a new
claim link.
```

- [ ] **Step 2: Close the debt item in `docs/known-issues.md`**

Find the entry beginning "**There is no password reset without a coach.**" and rewrite it in the established struck-through style:

```markdown
- ~~There is no password reset without a coach.~~ **CLOSED by sub-project 5 Part C**, for
  members who have confirmed an email address. `/members` offers "Forgot your password?", and
  `user_db::begin_password_reset` mints an ordinary claim token and mails the link — reusing
  the machinery whole rather than inventing a second token type.

  **Still true for everyone else**, and deliberately: a member with no address, or an
  unconfirmed one, still needs a coach to press **New claim link**. That is not a gap to close
  later — most members of this team are minors, an address is optional and never prompted for,
  and the coach path is the floor the whole design rests on.
```

- [ ] **Step 3: Record what Part C does not do, in the same file's outbound-email section**

```markdown
### Self-service password reset (Part C)

**The form answers with one sentence whatever happens** — unknown username, no address on
file, an unconfirmed address, a spent rate limit, or a link genuinely sent. Any difference
would make it an oracle for which usernames exist and which members can receive mail. That
means a member who mistypes their username sees the same reassuring sentence as one who did
not, and will wait for mail that never arrives; the explanatory text above the field says so
in advance, which is the only mitigation that does not reopen the oracle.

**`begin_password_reset` takes a username and no actor.** `actor_id == 0` is exempt from every
permission check in `user_db` — it is `--create-admin`'s convention — so a reset function that
accepted an id and an actor would be one careless refactor away from letting a visitor mint a
takeover link for any account they can name. The function chooses the account itself, from a
username, and refuses unless that account has already proved the address the link will go to.

**Asking twice replaces the first link rather than adding a second.** Somebody who asks again
because the first mail was slow must not end up with two live takeover links for their account.

**A reset is recorded as `reset_requested` in the account's history**, so an admin reading it
can see that somebody asked — including when it was not the account holder.
```

- [ ] **Step 4: Verify the debt list is accurate**

```bash
grep -n "password reset" docs/known-issues.md
```

Read each hit and confirm none still claims resets are impossible. There is at least one other mention — in the entry about `mint_claim_token` being "the single most dangerous call in this class" — and it should now note that `begin_password_reset` is a second caller of that path, gated differently.

- [ ] **Step 5: Run everything and commit**

```bash
ctest --test-dir build
cd e2e && npm test && cd ..
git add README.md docs/known-issues.md
git commit -m "docs: password reset without a coach, for confirmed addresses only

Closes the debt item for members who have confirmed an address, and says
plainly that it stays open for everyone else — deliberately. Most members
of this team are minors, an address is optional and never prompted for, and
the coach path is the floor the whole design rests on rather than a
fallback waiting to be removed.

Records the cost of the uniform response: a member who mistypes their
username gets the same reassuring sentence and waits for mail that never
comes. The text above the field warns about that in advance, which is the
only mitigation that does not reopen the oracle."
```

---

## Self-Review

Run against the spec after the plan was written; findings fixed inline.

**Spec coverage.** Part C's requirements map as: "`/members` gets Forgot your password?" → Task 3; "if that account has a verified address, mint a claim token and mail the link" → Tasks 1 and 2; "otherwise do nothing" → Task 1's nullopt, Task 3's uniform response; "the screen says the same thing either way" → Task 3, with two mutations proving it; "rate-limited through the existing `contact::rate_limiter`, per IP and per username" → Task 3; "verified addresses only" → Task 1's guard and its break-the-code step; the `actor_id == 0` note → Task 1's design and Task 4's documentation.

**Gap found and closed.** The spec says to reuse `mint_claim_token`, but that function takes a user id and an actor — and `actor_id == 0` bypasses every permission check in `user_db`. Handing that signature to an unauthenticated form would be a privilege-escalation shape waiting for one careless edit. Task 1 therefore adds `begin_password_reset(username)`, which chooses the account itself and never lets a caller name one. The spec did not ask for this; shipping what it literally described would have been worse.

**Second gap found and closed.** Nothing in the spec says what happens when someone asks twice. Two live takeover links for one account is strictly worse than one, so Task 1 requires the second request to supersede the first, with a test.

**Third gap found and closed.** The spec does not say whether the form appears when mail is unconfigured — today's production. Part B already established the rule for the email panel (a control that cannot work is worse than no control); Task 3 applies it here, with a test.

**Type consistency.** `reset_request{address, raw_token}` is used identically in Tasks 1 and 3. `compose_password_reset(to, raw_token, site_url)` matches between Task 2's definition and Task 3's call. `begin_password_reset` returns `std::optional<reset_request>` everywhere it appears.

**A note on Task 3's tests.** Their bodies are described rather than written verbatim, because they must match fixture conventions this file established in Part B — which the plan cannot reproduce accurately without copying several hundred lines. Every assertion is named explicitly; the implementer writes real assertions matching the neighbouring tests. This is the one place in the plan where that is the right trade.

**Not in this plan:** the task digest (Part D), any change to `task_user_prefs`, and any change to the coach-minted claim path, which stays exactly as it is.
