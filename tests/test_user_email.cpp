#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "mail/mail_queue.hpp"
#include "temp_path.hpp"

namespace
{
	long long make_member(auth::user_db& db, const std::string& username)
	{
		const auto created = db.create_user(username, username, auth::role::mentor, auth::actor::system());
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
	const auto has    = [&events](const std::string& type) {
    return std::any_of(events.begin(), events.end(), [&type](const auto& e) { return e.event_type == type; });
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

namespace
{
	long long make_student(auth::user_db& db, const std::string& username)
	{
		const auto created = db.create_user(username, username, auth::role::student, auth::actor::system());
		REQUIRE(created.has_value());
		return created->user_id;
	}

	long long make_coach(auth::user_db& db, const std::string& username)
	{
		const auto created = db.create_user(username, username, auth::role::coach, auth::actor::system());
		REQUIRE(created.has_value());
		return created->user_id;
	}

	bool outbox_has(mail::queue& outbox, const std::string& to)
	{
		const auto pending = outbox.pending(100);
		return std::ranges::any_of(pending, [&](const auto& q) { return q.msg.to == to; });
	}
} // namespace

TEST_CASE("a Student cannot have an address set, by themselves or by a coach", "[email][student]")
{
	auth::user_db db{":memory:"};
	const auto    coach   = make_coach(db, "rivera");
	const auto    student = make_student(db, "sam");

	CHECK(db.set_email(student, "sam@example.org", auth::actor::user(student)) ==
	      auth::email_error::student_account);
	CHECK(db.set_email(student, "sam@example.org", auth::actor::user(coach)) == auth::email_error::student_account);
	CHECK(db.email_for(student).address.empty());

	// Another account's actor learns nothing about the role.
	const auto other = make_member(db, "pat");
	CHECK(db.set_email(student, "sam@example.org", auth::actor::user(other)) == auth::email_error::not_permitted);
}

TEST_CASE("a verification link is not minted for a Student", "[email][student]")
{
	auth::user_db db{":memory:"};
	const auto    student = make_student(db, "sam");
	const auto    minted  = db.mint_verification_token(student, auth::actor::user(student), "sam@example.org");
	REQUIRE_FALSE(minted.has_value());
	CHECK(minted.error() == auth::email_error::student_account);
}

TEST_CASE("changing a member to Student clears the address, its links and its unsent mail", "[email][student]")
{
	const auto    path = test_support::unique_temp_path("student-email").string() + ".sqlite3";
	mail::queue   outbox{path};
	auth::user_db db{path};
	const auto    coach  = make_coach(db, "rivera");
	const auto    sam    = make_member(db, "sam");
	const auto    parent = db.create_user("pat", "Pat", auth::role::parent, auth::actor::system());
	REQUIRE(parent.has_value());
	const std::string shared = "family@example.org";

	REQUIRE(db.set_email(sam, shared, auth::actor::user(sam)) == auth::email_error::none);
	const auto token = db.mint_verification_token(sam, auth::actor::user(sam), shared);
	REQUIRE(token.has_value());

	SECTION("nobody else holds the address: unsent rows go, failed rows stay")
	{
		const auto unsent = outbox.enqueue({shared, "s", "b"});
		const auto failed = outbox.enqueue({shared, "f", "b"});
		outbox.mark_permanently_failed(failed, "bad");
		(void)unsent;
		REQUIRE(db.change_role(sam, auth::role::student, auth::actor::user(coach)) == auth::admin_error::none);

		CHECK(db.email_for(sam).address.empty());
		CHECK_FALSE(db.email_for(sam).verified);
		CHECK_FALSE(db.redeem_verification(*token));
		CHECK_FALSE(outbox_has(outbox, shared));
		CHECK(outbox.failures().size() == 1);
	}

	SECTION("a parent holding the same address keeps their mail")
	{
		REQUIRE(db.set_email(parent->user_id, shared, auth::actor::user(parent->user_id)) == auth::email_error::none);
		outbox.enqueue({shared, "s", "b"});
		REQUIRE(db.change_role(sam, auth::role::student, auth::actor::user(coach)) == auth::admin_error::none);

		CHECK(db.email_for(sam).address.empty());
		CHECK(outbox_has(outbox, shared));
		CHECK(db.email_for(parent->user_id).address == shared);
	}
}

TEST_CASE("changing a member to Student works with no outbox table", "[email][student]")
{
	auth::user_db db{":memory:"};
	const auto    coach = make_coach(db, "rivera");
	const auto    sam   = make_member(db, "sam");
	REQUIRE(db.set_email(sam, "sam@example.org", auth::actor::user(sam)) == auth::email_error::none);
	CHECK(db.change_role(sam, auth::role::student, auth::actor::user(coach)) == auth::admin_error::none);
	CHECK(db.email_for(sam).address.empty());
}

TEST_CASE("a Student made a mentor starts with no address and may then add one", "[email][student]")
{
	auth::user_db db{":memory:"};
	const auto    coach = make_coach(db, "rivera");
	const auto    sam   = make_student(db, "sam");
	REQUIRE(db.change_role(sam, auth::role::mentor, auth::actor::user(coach)) == auth::admin_error::none);

	CHECK(db.email_for(sam).address.empty());
	CHECK(db.set_email(sam, "sam@example.org", auth::actor::user(sam)) == auth::email_error::none);
}

TEST_CASE("a Student row hand-set to a verified address is never mailed", "[email][student]")
{
	const auto                        path = test_support::unique_temp_path("student-handset").string() + ".sqlite3";
	auth::user_db                     db{path};
	std::vector<auth::sign_in_notice> notices;
	db.set_sign_in_notice_writer([&](Wt::Dbo::Session&, const auth::sign_in_notice& n) { notices.push_back(n); });
	const auto created = db.create_user("sam", "Sam", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	const auto sam = created->user_id;
	REQUIRE(db.redeem_claim(created->claim_token, "a-fine-passphrase").error == auth::claim_error::none);
	REQUIRE(db.link_google(sam, "a-fine-passphrase", {"sub-sam", "s@school.example"}).error ==
	        auth::credential_error::none);

	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{session};
		session
		  .execute("update \"auth_user\" set \"email\" = 'sam@example.org', \"email_verified_at\" = "
		           "'2026-01-01 00:00:00' where \"id\" = ?")
		  .bind(sam);
		t.commit();
	}
	REQUIRE(db.email_for(sam).verified);

	CHECK_FALSE(db.verified_email(sam).has_value());
	REQUIRE(db.unlink_google(sam, "", "", "a-fine-passphrase").error == auth::credential_error::none);
	CHECK(notices.empty());
}
