#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

#include "auth/role.hpp"
#include "auth/user_db.hpp"

namespace
{
	// A CLAIMED account (has a password) with no address on file yet. The
	// baseline every claim_token_count() assertion below builds on:
	// create_user() itself mints a provisioning claim token, so an account
	// nobody ever claimed leaves that token lingering and makes "no NEW
	// token was minted" indistinguishable from "one was already there" —
	// and a real member requesting a password reset has already claimed
	// their account and has a password to reset in the first place.
	long long make_claimed_member(auth::user_db& db, const std::string& username)
	{
		const auto created = db.create_user(username, username, auth::role::student, auth::actor::system());
		REQUIRE(created.has_value());
		const auto claimed = db.redeem_claim(created->claim_token, "an-initial-passphrase");
		REQUIRE(claimed.error == auth::claim_error::none);
		return created->user_id;
	}

	// An account with a CONFIRMED address — the only kind a reset may reach.
	long long make_confirmed_member(auth::user_db& db, const std::string& username,
	                                const std::string& address)
	{
		const auto id = make_claimed_member(db, username);
		REQUIRE(db.set_email(id, address, auth::actor::user(id)) == auth::email_error::none);
		const auto token = db.mint_verification_token(id, auth::actor::user(id), address);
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
	const auto    id = make_claimed_member(db, "ada");
	REQUIRE(db.set_email(id, "ada@example.org", auth::actor::user(id)) == auth::email_error::none);

	// Not just "refuses" — refusing must not be a side door. A version that
	// minted the token BEFORE checking verified_email() would also return
	// nullopt here (mint_claim_token() itself never surfaces its result to
	// the caller), while quietly leaving a live takeover token behind and
	// destroying whatever token the account had before. The caller
	// receiving nullopt is not enough on its own; nothing may change either.
	const auto before = db.claim_token_count();
	CHECK_FALSE(db.begin_password_reset("ada").has_value());
	CHECK(db.claim_token_count() == before);
}

TEST_CASE("an account with no address gets nothing")
{
	auth::user_db db{":memory:"};
	make_claimed_member(db, "ada");

	const auto before = db.claim_token_count();
	CHECK_FALSE(db.begin_password_reset("ada").has_value());
	CHECK(db.claim_token_count() == before);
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

TEST_CASE("a reset is recorded in the audit trail, attributed to the system")
{
	// Somebody asking for a reset on an account is worth seeing in the
	// history, exactly as a coach-minted claim link is (claim_reissued).
	// actor_id 0, not the account's own id: an unauthenticated stranger who
	// typed a username into a form is not the account holder acting, and 0
	// is this class's convention for "the system" — the same actor
	// mint_claim_token() itself already used for the claim_reissued row.
	auth::user_db db{":memory:"};
	const auto    id = make_confirmed_member(db, "ada", "ada@example.org");

	REQUIRE(db.begin_password_reset("ada").has_value());

	const auto events = db.events_for(id);
	CHECK(std::any_of(events.begin(), events.end(), [](const auto& e) {
		return e.event_type == "reset_requested" && e.actor_id == 0;
	}));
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
