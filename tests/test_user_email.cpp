#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

#include "auth/role.hpp"
#include "auth/user_db.hpp"

namespace
{
	long long make_member(auth::user_db& db, const std::string& username)
	{
		const auto created = db.create_user(username, username, auth::role::student, auth::actor::system());
		REQUIRE(created.has_value());
		return created->user_id;
	}
} // namespace

TEST_CASE("an account starts with no email and is not verified")
{
	// The default, and the state most accounts will stay in forever. Nothing
	// prompts for an address.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");

	const auto state = db.email_for(id);
	CHECK(state.address.empty());
	CHECK_FALSE(state.verified);
	CHECK_FALSE(db.verified_email(id).has_value());
}

TEST_CASE("setting an address stores it UNVERIFIED")
{
	// The security boundary. An address nobody has proved they hold must be
	// invisible to every sender — a claim link is a complete account takeover.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");

	CHECK(db.set_email(id, "ada@example.org", auth::actor::user(id)) == auth::email_error::none);

	const auto state = db.email_for(id);
	CHECK(state.address == "ada@example.org");
	CHECK_FALSE(state.verified);
	// The whole point: present but unverified reads as absent to a sender.
	CHECK_FALSE(db.verified_email(id).has_value());
}

TEST_CASE("redeeming a verification token verifies the address, once")
{
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");
	REQUIRE(db.set_email(id, "ada@example.org", auth::actor::user(id)) == auth::email_error::none);

	const auto token = db.mint_verification_token(id, auth::actor::user(id), "ada@example.org");
	REQUIRE(token.has_value());

	CHECK(db.redeem_verification(*token));

	CHECK(db.email_for(id).verified);
	REQUIRE(db.verified_email(id).has_value());
	CHECK(*db.verified_email(id) == "ada@example.org");

	// Single use, exactly as a claim token is: a link that keeps working is a
	// link that keeps being a way in.
	CHECK_FALSE(db.redeem_verification(*token));
}

TEST_CASE("an unknown or malformed verification token is refused")
{
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");
	REQUIRE(db.set_email(id, "ada@example.org", auth::actor::user(id)) == auth::email_error::none);

	CHECK_FALSE(db.redeem_verification("not-a-real-token"));
	CHECK_FALSE(db.redeem_verification(""));
	CHECK_FALSE(db.email_for(id).verified);
}

TEST_CASE("changing the address un-verifies it and kills outstanding tokens")
{
	// Otherwise someone could verify an address they control, change it to
	// somebody else's, and keep the verified flag — which is a way to have the
	// site mail a takeover link to an address its owner never proved.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");
	REQUIRE(db.set_email(id, "ada@example.org", auth::actor::user(id)) == auth::email_error::none);

	const auto token = db.mint_verification_token(id, auth::actor::user(id), "ada@example.org");
	REQUIRE(token.has_value());
	REQUIRE(db.redeem_verification(*token));
	REQUIRE(db.email_for(id).verified);

	CHECK(db.set_email(id, "someone-else@example.org", auth::actor::user(id)) == auth::email_error::none);

	CHECK(db.email_for(id).address == "someone-else@example.org");
	CHECK_FALSE(db.email_for(id).verified);
	CHECK_FALSE(db.verified_email(id).has_value());
}

TEST_CASE("an outstanding token does not survive an address change")
{
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");
	REQUIRE(db.set_email(id, "ada@example.org", auth::actor::user(id)) == auth::email_error::none);

	const auto token = db.mint_verification_token(id, auth::actor::user(id), "ada@example.org");
	REQUIRE(token.has_value());

	// The address moves before the first link is followed.
	REQUIRE(db.set_email(id, "moved@example.org", auth::actor::user(id)) == auth::email_error::none);

	// The old link must not verify the NEW address.
	CHECK_FALSE(db.redeem_verification(*token));
	CHECK_FALSE(db.email_for(id).verified);
}

TEST_CASE("removing the address clears it and its verification")
{
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");
	REQUIRE(db.set_email(id, "ada@example.org", auth::actor::user(id)) == auth::email_error::none);
	const auto token = db.mint_verification_token(id, auth::actor::user(id), "ada@example.org");
	REQUIRE(token.has_value());
	REQUIRE(db.redeem_verification(*token));

	CHECK(db.remove_email(id, auth::actor::user(id)) == auth::email_error::none);

	CHECK(db.email_for(id).address.empty());
	CHECK_FALSE(db.email_for(id).verified);
	CHECK_FALSE(db.verified_email(id).has_value());
}

TEST_CASE("an address with no @ is refused, and nothing is stored")
{
	// Deliberately the shallowest possible check. A regex that tries to decide
	// what a valid address looks like refuses real ones; the actual proof that
	// an address works is that its owner followed the link sent to it.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");

	CHECK(db.set_email(id, "not-an-address", auth::actor::user(id)) == auth::email_error::invalid_address);
	CHECK(db.set_email(id, "", auth::actor::user(id)) == auth::email_error::invalid_address);
	CHECK(db.email_for(id).address.empty());
}

TEST_CASE("an address carrying a line break, a space or an angle bracket is refused, and nothing is stored")
{
	// Still shallow about what an address is, but not about what it can do.
	// The address is written into the SMTP RCPT command and the To header
	// unescaped (Wt::Mail escapes neither), so a CR or LF in it smuggles
	// commands — whole messages — through the team's mail account. A browser
	// strips line breaks from an <input>; a hand-made post does not.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");

	const auto refused = [&](const std::string& address) {
		return db.set_email(id, address, auth::actor::user(id)) == auth::email_error::invalid_address;
	};
	CHECK(refused("x@y>\r\nRCPT TO:<victim@example.org"));
	CHECK(refused("x@y\nBcc: victim@example.org"));
	CHECK(refused("x@y\r"));
	CHECK(refused("ada@exam\tple.org"));
	CHECK(refused("ada @example.org"));
	CHECK(refused("ada@example.org>"));
	CHECK(refused("<ada@example.org"));
	CHECK(refused(std::string{"ada@exa\0mple.org", 16}));
	CHECK(refused("ada@exa\x7fmple.org"));
	CHECK(db.email_for(id).address.empty());

	// A real address with the characters people do use still works.
	CHECK(db.set_email(id, "ada.o'brien+robots@example.org", auth::actor::user(id)) == auth::email_error::none);
}

TEST_CASE("only the account holder or a manager may change an address")
{
	auth::user_db db{":memory:"};
	const auto    ada   = make_member(db, "ada");
	const auto    grace = make_member(db, "grace");

	// A member editing somebody else's account.
	CHECK(db.set_email(ada, "hijack@example.org", auth::actor::user(grace)) == auth::email_error::not_permitted);
	CHECK(db.email_for(ada).address.empty());
}

TEST_CASE("two accounts may hold the same address")
{
	// No uniqueness constraint, deliberately. Reset looks up by USERNAME, so
	// uniqueness buys nothing — and enforcing it would disclose that some
	// other account already uses that address.
	auth::user_db db{":memory:"};
	const auto    ada   = make_member(db, "ada");
	const auto    grace = make_member(db, "grace");

	CHECK(db.set_email(ada, "shared@example.org", auth::actor::user(ada)) == auth::email_error::none);
	CHECK(db.set_email(grace, "shared@example.org", auth::actor::user(grace)) == auth::email_error::none);

	CHECK(db.email_for(ada).address == "shared@example.org");
	CHECK(db.email_for(grace).address == "shared@example.org");
}

TEST_CASE("setting, verifying and removing an address are all recorded in the audit")
{
	// Same rule every other account change follows: an admin reading the
	// history must be able to see that an address was attached, proved, or
	// taken off.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");

	REQUIRE(db.set_email(id, "ada@example.org", auth::actor::user(id)) == auth::email_error::none);
	const auto token = db.mint_verification_token(id, auth::actor::user(id), "ada@example.org");
	REQUIRE(token.has_value());
	REQUIRE(db.redeem_verification(*token));
	REQUIRE(db.remove_email(id, auth::actor::user(id)) == auth::email_error::none);

	const auto events = db.events_for(id);
	const auto has = [&events](const std::string& type) {
		return std::any_of(events.begin(), events.end(),
		                   [&type](const auto& e) { return e.event_type == type; });
	};
	CHECK(has("email_set"));
	CHECK(has("email_verified"));
	CHECK(has("email_removed"));
}

TEST_CASE("another member cannot mint a verification token for an account they do not hold")
{
	// Otherwise A mints for B, redeems it, and B's address is marked proved
	// without B ever reading mail — and a proved address is what password
	// reset trusts.
	auth::user_db db{":memory:"};
	const auto    ada   = make_member(db, "ada");
	const auto    grace = make_member(db, "grace");
	REQUIRE(db.set_email(ada, "ada@example.org", auth::actor::user(ada)) == auth::email_error::none);

	const auto minted = db.mint_verification_token(ada, auth::actor::user(grace), "ada@example.org");
	REQUIRE_FALSE(minted.has_value());
	CHECK(minted.error() == auth::email_error::not_permitted);
	CHECK_FALSE(db.email_for(ada).verified);
}

TEST_CASE("minting is refused when the account has moved on from the address the caller expected")
{
	// The two-tab race: A:set(X), B:set(Y), A:mint. Without expected_address,
	// A's mint would capture whatever the account currently holds (Y) while
	// A believes it just minted a link for X and hands that link to X's
	// mailbox -- the reader at X follows it and verifies Y, an address X's
	// owner never read mail at. Passing the address the caller itself just
	// set is what closes it.
	auth::user_db db{":memory:"};
	const auto    id = make_member(db, "ada");

	REQUIRE(db.set_email(id, "x@example.org", auth::actor::user(id)) == auth::email_error::none);
	REQUIRE(db.set_email(id, "y@example.org", auth::actor::user(id)) == auth::email_error::none);

	const auto minted = db.mint_verification_token(id, auth::actor::user(id), "x@example.org");
	REQUIRE_FALSE(minted.has_value());
	CHECK(minted.error() == auth::email_error::invalid_address);

	// Nothing was verified, and nothing minted for the stale expectation --
	// email_for still shows the CURRENT address, unverified, exactly as it
	// was before the refused mint.
	CHECK(db.email_for(id).address == "y@example.org");
	CHECK_FALSE(db.email_for(id).verified);
}

TEST_CASE("an unprivileged actor cannot tell a real account from one that does not exist")
{
	// Authority first, exactly as create_user and mint_claim_token do it:
	// otherwise the response is an id oracle.
	auth::user_db db{":memory:"};
	const auto    ada   = make_member(db, "ada");
	const auto    grace = make_member(db, "grace");

	const auto real_target   = db.set_email(ada, "x@example.org", auth::actor::user(grace));
	const auto absent_target = db.set_email(4242, "x@example.org", auth::actor::user(grace));

	CHECK(real_target == auth::email_error::not_permitted);
	CHECK(absent_target == auth::email_error::not_permitted);
	CHECK(real_target == absent_target);
}
