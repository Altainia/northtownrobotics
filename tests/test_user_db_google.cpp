#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>

#include <chrono>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <optional>
#include <string>
#include <vector>

#include "auth/user_db.hpp"
#include "mail/mail_queue.hpp"
#include "mail/sign_in_changed_mail.hpp"
#include "sign_in_fixture.hpp"
#include "tasks/board_revision.hpp"
#include "temp_path.hpp"

// Signing in with Google, the data layer: each account's Google link and the
// rules for adding and removing a way in (spec 2026-12-08-google-sign-in).

namespace
{
	using namespace std::chrono_literals;

	constexpr auto password = "a-fine-passphrase";

	// A fixed "now", for a notice's time.
	const std::chrono::sys_seconds fixed_now{std::chrono::sys_days{std::chrono::year{2026} / 12 / 8} + 15h};

	struct fixture
	{
		auth::user_db                     db{":memory:"};
		std::vector<auth::sign_in_notice> notices;

		fixture()
		{
			db.set_clock([] { return fixed_now; });
			db.set_sign_in_notice_writer(
			  [this](Wt::Dbo::Session&, const auth::sign_in_notice& n) { notices.push_back(n); });
		}

		long long password_user(const std::string& username, const std::string& name)
		{
			const auto created = db.create_user(username, name, auth::role::mentor, auth::actor::system());
			REQUIRE(created.has_value());
			REQUIRE(db.redeem_claim(created->claim_token, password).error == auth::claim_error::none);
			return created->user_id;
		}

		long long google_user(const std::string& username, const std::string& name, const std::string& sub)
		{
			const auto created = db.create_user(username, name, auth::role::mentor, auth::actor::system());
			REQUIRE(created.has_value());
			REQUIRE(db.redeem_claim_with_google(created->claim_token, {sub, username + "@school.example"}, std::nullopt)
			          .error == auth::claim_error::none);
			return created->user_id;
		}

		// A password and a Google link.
		long long both_user(const std::string& username, const std::string& name, const std::string& sub)
		{
			const auto id = password_user(username, name);
			REQUIRE(db.link_google(id, password, {sub, username + "@school.example"}).error ==
			        auth::credential_error::none);
			return id;
		}

		void verify_email(long long id, const std::string& address)
		{
			REQUIRE(db.set_email(id, address, auth::actor::user(id)) == auth::email_error::none);
			const auto token = db.mint_verification_token(id, auth::actor::user(id), address);
			REQUIRE(token.has_value());
			REQUIRE(db.redeem_verification(*token));
		}

		std::size_t events(long long id, const std::string& type)
		{
			std::size_t n = 0;
			for(const auto& e: db.events_for(id))
			{
				n += e.event_type == type ? 1 : 0;
			}
			return n;
		}

		// A sign-in in a named browser.
		auth::session_data signed_in(long long id, const std::string& browser)
		{
			auth::session_data s;
			s.user_id              = id;
			s.browser_id           = browser;
			const auto         raw = db.create_session_token(s);
			auth::session_data out;
			REQUIRE(db.verify_session_token(raw, out));
			out.browser_id = browser;
			return out;
		}
	};
} // namespace

// ── Signing in ─────────────────────────────────────────────────────────────

TEST_CASE("a linked Google account signs in, refreshing its email, and an unlinked one does not")
{
	fixture    f;
	const auto id = f.google_user("alice", "Alice", "sub-alice");

	auth::session_data out;
	REQUIRE(f.db.sign_in_google({"sub-alice", "alice.new@school.example"}, out));
	CHECK(out.logged_in);
	CHECK(out.user_id == id);
	CHECK(out.username == "alice");
	// Recorded like a password sign-in: not at all.
	CHECK(f.events(id, "signed_in_google") == 0);

	const auto found = f.db.find_by_google("sub-alice");
	REQUIRE(found.has_value());
	CHECK(found->id == id);
	CHECK(found->google_linked);
	CHECK(found->google_email == "alice.new@school.example");
	CHECK_FALSE(found->password_set);

	auth::session_data untouched;
	CHECK_FALSE(f.db.sign_in_google({"sub-nobody", "x@example.org"}, untouched));
	CHECK_FALSE(untouched.logged_in);
	CHECK_FALSE(f.db.find_by_google("sub-nobody").has_value());
	CHECK_FALSE(f.db.find_by_google("").has_value());
	CHECK_FALSE(f.db.sign_in_google({"", "x@example.org"}, untouched));
}

TEST_CASE("a Google-only account cannot sign in with any password, and change_password says it has none")
{
	fixture    f;
	const auto id = f.google_user("alice", "Alice", "sub-alice");

	auth::session_data out;
	CHECK_FALSE(f.db.authenticate("alice", "", out));
	CHECK_FALSE(f.db.authenticate("alice", password, out));
	CHECK(f.db.has_usable_credential(id));
	CHECK(f.db.find_user("alice")->has_password);
	CHECK(f.db.change_password(id, "", "", password, "another-fine-passphrase").error ==
	      auth::change_password_error::no_password);
}

// ── Linking ────────────────────────────────────────────────────────────────

TEST_CASE("link_google refuses a wrong password and links nothing")
{
	fixture    f;
	const auto id = f.password_user("alice", "Alice");

	const auto r = f.db.link_google(id, "not-the-password", {"sub-alice", "alice@school.example"});
	CHECK(r.error == auth::credential_error::wrong_password);
	CHECK(r.sentence == "That isn't your current password.");
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
	CHECK(f.events(id, "google_linked") == 0);
	CHECK_FALSE(f.db.can_remove_credential(id));
}

TEST_CASE("link_google refuses a Google account linked elsewhere, naming no account")
{
	fixture    f;
	const auto alice = f.both_user("alice", "Alice Example", "sub-shared");
	const auto bob   = f.password_user("bob", "Bob");

	const auto r = f.db.link_google(bob, password, {"sub-shared", "shared@school.example"});
	CHECK(r.error == auth::credential_error::google_taken);
	CHECK_FALSE(r.sentence.empty());
	CHECK(r.sentence.find("alice") == std::string::npos);
	CHECK(r.sentence.find("Alice") == std::string::npos);
	CHECK(f.db.find_by_google("sub-shared")->id == alice);
	CHECK_FALSE(f.db.find_user("bob")->google_linked);
	CHECK(f.events(bob, "google_linked") == 0);
}

TEST_CASE("link_google links, records it and ends no sign-in")
{
	fixture    f;
	const auto id    = f.password_user("alice", "Alice");
	const auto other = f.signed_in(id, "browser-2");
	(void)f.signed_in(id, "browser-1");
	const auto tokens = f.db.session_token_count();

	const auto r = f.db.link_google(id, password, {"sub-alice", "alice@school.example"});
	REQUIRE(r.error == auth::credential_error::none);
	CHECK(r.sentence.empty());
	CHECK(f.db.find_by_google("sub-alice")->id == id);
	CHECK(f.db.find_user("alice")->google_email == "alice@school.example");
	CHECK(f.db.session_token_count() == tokens);
	auto copy = other;
	CHECK(f.db.refresh_session(copy) == auth::refresh_result::refreshed);
	CHECK(f.events(id, "google_linked") == 1);
	CHECK(f.db.can_remove_credential(id));
}

// ── Unlinking ──────────────────────────────────────────────────────────────

TEST_CASE("unlink_google refuses the last credential")
{
	fixture    f;
	const auto id = f.password_user("alice", "Alice");

	const auto r = f.db.unlink_google(id, "", "", password);
	CHECK(r.error == auth::credential_error::last_credential);
	CHECK_FALSE(r.sentence.empty());
	CHECK(f.events(id, "google_unlinked") == 0);
}

TEST_CASE("unlink_google refuses a wrong password")
{
	fixture    f;
	const auto id = f.both_user("alice", "Alice", "sub-alice");

	const auto r = f.db.unlink_google(id, "", "", "not-the-password");
	CHECK(r.error == auth::credential_error::wrong_password);
	CHECK(r.sentence == "That isn't your current password.");
	CHECK(f.db.find_by_google("sub-alice").has_value());
}

TEST_CASE("unlink_google unlinks and ends every other sign-in but this browser's")
{
	fixture    f;
	const auto id      = f.both_user("alice", "Alice", "sub-alice");
	const auto bob     = f.password_user("bob", "Bob");
	auto       keep    = f.signed_in(id, "browser-1");
	auto       sibling = f.signed_in(id, "browser-1");
	auto       away    = f.signed_in(id, "browser-2");
	auto       bobs    = f.signed_in(bob, "browser-2");

	const auto r = f.db.unlink_google(id, keep.token_hash, keep.browser_id, password);
	REQUIRE(r.error == auth::credential_error::none);
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
	CHECK_FALSE(f.db.find_user("alice")->google_linked);
	CHECK(f.db.find_user("alice")->google_email.empty());
	CHECK(f.db.refresh_session(keep) == auth::refresh_result::refreshed);
	CHECK(f.db.refresh_session(sibling) == auth::refresh_result::refreshed);
	CHECK(f.db.refresh_session(away) == auth::refresh_result::sign_in_ended);
	CHECK(f.db.refresh_session(bobs) == auth::refresh_result::refreshed);
	CHECK(f.events(id, "google_unlinked") == 1);
	CHECK_FALSE(f.db.can_remove_credential(id));
}

// ── Removing the password ──────────────────────────────────────────────────
// Proved by the current password; Google is never a proof (spec revised
// 2026-12-08: Google does not support re-authentication).

TEST_CASE("remove_password refuses a wrong password, and nothing changes")
{
	fixture    f;
	const auto id = f.both_user("alice", "Alice", "sub-alice");
	f.notices.clear();

	const auto r = f.db.remove_password(id, "", "", "not-the-passphrase");
	CHECK(r.error == auth::credential_error::wrong_password);
	CHECK(r.sentence == "That isn't your current password.");
	auth::session_data out;
	CHECK(f.db.authenticate("alice", password, out));
	CHECK(f.events(id, "password_removed") == 0);
	CHECK(f.notices.empty());
}

TEST_CASE("remove_password on a Google-only account is a wrong password: there is none to match")
{
	fixture    f;
	const auto id = f.google_user("alice", "Alice", "sub-alice");

	const auto r = f.db.remove_password(id, "", "", "");
	CHECK(r.error == auth::credential_error::wrong_password);
	CHECK(f.db.has_usable_credential(id));
	CHECK(f.events(id, "password_removed") == 0);
}

TEST_CASE("remove_password refuses the last credential, even with the right password")
{
	fixture    f;
	const auto id = f.password_user("alice", "Alice");

	const auto r = f.db.remove_password(id, "", "", password);
	CHECK(r.error == auth::credential_error::last_credential);
	CHECK_FALSE(r.sentence.empty());
	auth::session_data out;
	CHECK(f.db.authenticate("alice", password, out));
	CHECK(f.events(id, "password_removed") == 0);
}

TEST_CASE("remove_password with the right password removes it when Google is linked, ending every other sign-in")
{
	fixture    f;
	const auto id   = f.both_user("alice", "Alice", "sub-alice");
	auto       keep = f.signed_in(id, "browser-1");
	auto       away = f.signed_in(id, "browser-2");

	const auto r = f.db.remove_password(id, keep.token_hash, keep.browser_id, password);
	REQUIRE(r.error == auth::credential_error::none);
	CHECK(r.sentence.empty());
	auth::session_data out;
	CHECK_FALSE(f.db.authenticate("alice", password, out));
	CHECK(f.db.has_usable_credential(id));
	CHECK(f.db.find_by_google("sub-alice")->id == id);
	CHECK_FALSE(f.db.find_user("alice")->password_set);
	CHECK(f.db.refresh_session(keep) == auth::refresh_result::refreshed);
	CHECK(f.db.refresh_session(away) == auth::refresh_result::sign_in_ended);
	CHECK(f.events(id, "password_removed") == 1);
	CHECK_FALSE(f.db.can_remove_credential(id));
}

TEST_CASE("remove_password refuses a password that has since been changed")
{
	// The old password proves nothing once another tab has changed it.
	fixture    f;
	const auto id = f.both_user("alice", "Alice", "sub-alice");
	REQUIRE(f.db.change_password(id, "", "", password, "another-fine-passphrase").error ==
	        auth::change_password_error::none);

	CHECK(f.db.remove_password(id, "", "", password).error == auth::credential_error::wrong_password);
	auth::session_data out;
	CHECK(f.db.authenticate("alice", "another-fine-passphrase", out));
}

TEST_CASE("link_google refuses an account already linked, and nothing changes")
{
	fixture    f;
	const auto id = f.both_user("alice", "Alice", "sub-first");

	const auto r = f.db.link_google(id, password, {"sub-second", "second@school.example"});
	CHECK(r.error == auth::credential_error::already_linked);
	CHECK(r.sentence == "Unlink the Google account first.");
	CHECK(f.db.find_by_google("sub-first")->id == id);
	CHECK_FALSE(f.db.find_by_google("sub-second").has_value());
	CHECK(f.db.find_user("alice")->google_email == "alice@school.example");
	CHECK(f.events(id, "google_linked") == 1);
}

TEST_CASE("an answer naming no Google account says so, everywhere")
{
	fixture        f;
	const auto     pw      = f.password_user("bob", "Bob");
	constexpr auto missing = "Google didn't say which account signed in. Nothing was changed.";

	const auto linked = f.db.link_google(pw, password, {"", "x@school.example"});
	CHECK(linked.error == auth::credential_error::google_missing);
	CHECK(linked.sentence == missing);

	const auto created = f.db.create_user("carol", "Carol", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	const auto claimed = f.db.redeem_claim_with_google(created->claim_token, {"", "x@school.example"}, std::nullopt);
	CHECK(claimed.error == auth::claim_error::google_missing);
	CHECK(claimed.sentence == "Google didn't say which account signed in. Nothing was changed.");
	CHECK(f.db.claim_token_user(created->claim_token) == created->user_id);
}

TEST_CASE("each change to an account that is gone is not_found")
{
	fixture             f;
	constexpr long long gone = 999;

	const auto linked = f.db.link_google(gone, password, {"sub-x", "x@school.example"});
	CHECK(linked.error == auth::credential_error::not_found);
	CHECK_FALSE(linked.sentence.empty());
	CHECK(f.db.unlink_google(gone, "", "", password).error == auth::credential_error::not_found);
	CHECK(f.db.remove_password(gone, "", "", password).error == auth::credential_error::not_found);
}

TEST_CASE("a notice writer that throws is logged, and the change still commits")
{
	fixture    f;
	const auto id = f.password_user("alice", "Alice");
	f.verify_email(id, "alice@example.org");
	f.db.set_sign_in_notice_writer(
	  [](Wt::Dbo::Session&, const auth::sign_in_notice&) { throw std::runtime_error{"no outbox here"}; });

	std::ostringstream captured;
	auto* const        previous = std::cerr.rdbuf(captured.rdbuf());
	const auto         r        = f.db.link_google(id, password, {"sub-alice", "a@school.example"});
	std::cerr.rdbuf(previous);

	CHECK(r.error == auth::credential_error::none);
	CHECK(f.db.find_by_google("sub-alice")->id == id);
	CHECK(f.events(id, "google_linked") == 1);
	CHECK(captured.str().find("could not queue the sign-in notice") != std::string::npos);
	CHECK(captured.str().find("no outbox here") != std::string::npos);
	// Neither the Google id nor an address reaches the log.
	CHECK(captured.str().find("sub-alice") == std::string::npos);
	CHECK(captured.str().find("@") == std::string::npos);
}

// ── The rule ───────────────────────────────────────────────────────────────

TEST_CASE("can_remove_credential is true only with a password and Google both")
{
	fixture    f;
	const auto pw     = f.password_user("alice", "Alice");
	const auto google = f.google_user("bob", "Bob", "sub-bob");
	const auto both   = f.both_user("carol", "Carol", "sub-carol");
	const auto none   = f.db.create_user("dave", "Dave", auth::role::student, auth::actor::system());
	REQUIRE(none.has_value());

	CHECK_FALSE(f.db.can_remove_credential(pw));
	CHECK_FALSE(f.db.can_remove_credential(google));
	CHECK(f.db.can_remove_credential(both));
	CHECK_FALSE(f.db.can_remove_credential(none->user_id));
	CHECK_FALSE(f.db.can_remove_credential(999));
}

// ── Notices ────────────────────────────────────────────────────────────────

TEST_CASE("each change queues one notice to a verified address, and none without one")
{
	fixture    f;
	const auto id = f.password_user("alice", "Alice");
	f.verify_email(id, "alice@example.org");
	f.notices.clear();

	REQUIRE(f.db.link_google(id, password, {"sub-alice", "a@school.example"}).error == auth::credential_error::none);
	REQUIRE(f.db.unlink_google(id, "", "", password).error == auth::credential_error::none);
	REQUIRE(f.db.link_google(id, password, {"sub-alice", "a@school.example"}).error == auth::credential_error::none);
	REQUIRE(f.db.remove_password(id, "", "", password).error == auth::credential_error::none);

	REQUIRE(f.notices.size() == 4);
	const std::vector<auth::sign_in_change> expected{
	  auth::sign_in_change::google_linked, auth::sign_in_change::google_unlinked,
	  auth::sign_in_change::google_linked, auth::sign_in_change::password_removed};
	for(std::size_t i = 0; i < 4; ++i)
	{
		CHECK(f.notices[i].user_id == id);
		CHECK(f.notices[i].address == "alice@example.org");
		CHECK(f.notices[i].change == expected[i]);
		CHECK(f.notices[i].at == fixed_now);
	}

	// A refusal queues nothing.
	(void)f.db.link_google(id, "wrong-password-here", {"sub-x", "x@school.example"});
	CHECK(f.notices.size() == 4);

	// An unverified address, and none at all, get nothing.
	const auto bob = f.password_user("bob", "Bob");
	REQUIRE(f.db.set_email(bob, "bob@example.org", auth::actor::user(bob)) == auth::email_error::none);
	REQUIRE(f.db.link_google(bob, password, {"sub-bob", "b@school.example"}).error == auth::credential_error::none);
	const auto carol = f.password_user("carol", "Carol");
	REQUIRE(f.db.link_google(carol, password, {"sub-carol", "c@school.example"}).error ==
	        auth::credential_error::none);
	CHECK(f.notices.size() == 4);
}

TEST_CASE("the words for each change")
{
	CHECK(auth::sign_in_change_words(auth::sign_in_change::google_linked) == "linked a Google account");
	CHECK(auth::sign_in_change_words(auth::sign_in_change::google_unlinked) == "unlinked Google");
	CHECK(auth::sign_in_change_words(auth::sign_in_change::password_removed) == "removed your password");
}

TEST_CASE("a notice written by the writer reaches the outbox in the change's transaction")
{
	const auto  path = test_support::unique_temp_path("google-notice").string() + ".sqlite3";
	mail::queue outbox{path};
	{
		auth::user_db db{path};
		db.set_sign_in_notice_writer([](Wt::Dbo::Session& session, const auth::sign_in_notice& n) {
			mail::enqueue_on(session, mail::compose_sign_in_changed(n.address, n.change, "Dec 8"));
		});
		const auto created = db.create_user("alice", "Alice", auth::role::mentor, auth::actor::system());
		REQUIRE(created.has_value());
		REQUIRE(db.redeem_claim(created->claim_token, password).error == auth::claim_error::none);
		const auto id = created->user_id;
		REQUIRE(db.set_email(id, "alice@example.org", auth::actor::user(id)) == auth::email_error::none);
		const auto token = db.mint_verification_token(id, auth::actor::user(id), "alice@example.org");
		REQUIRE(token.has_value());
		REQUIRE(db.redeem_verification(*token));

		REQUIRE(db.link_google(id, password, {"sub-alice", "a@school.example"}).error == auth::credential_error::none);
	}
	const auto pending = outbox.pending(10);
	REQUIRE(pending.size() == 1);
	CHECK(pending[0].msg.to == "alice@example.org");
	CHECK(pending[0].msg.kind == mail::message_kind::immediate);
	CHECK(pending[0].msg.body.find("linked a Google account") != std::string::npos);
	CHECK(pending[0].queued_at.isValid());
}

TEST_CASE("compose_sign_in_changed says what changed and when, and carries no link")
{
	const auto m =
	  mail::compose_sign_in_changed("ada@example.org", auth::sign_in_change::password_removed, "Dec 8, 3:00 pm");
	CHECK(m.to == "ada@example.org");
	CHECK(m.kind == mail::message_kind::immediate);
	CHECK(m.subject == "How you sign in to Northtown Robotics changed");
	CHECK(m.body.find("removed your password") != std::string::npos);
	CHECK(m.body.find("Dec 8, 3:00 pm") != std::string::npos);
	CHECK(m.body.find("http") == std::string::npos);
	CHECK(m.body.find("/members") == std::string::npos);
	CHECK(m.body.find("claim/") == std::string::npos);
}

TEST_CASE("after Remove password the notice says the account now signs in only with Google")
{
	const auto m =
	  mail::compose_sign_in_changed("ada@example.org", auth::sign_in_change::password_removed, "Dec 8, 3:00 pm");
	CHECK(m.body == "On Dec 8, 3:00 pm, you removed your password on your Northtown Robotics account.\n\n"
	                "If this was you, there is nothing to do. If it was not, contact a coach: your account now "
	                "signs in only with Google, and a coach can send you a new link to set up a password.\n");
	CHECK(m.body.find("Forgot your password") == std::string::npos);
}

TEST_CASE("after a Google link or unlink the notice keeps its wording")
{
	for(const auto change: {auth::sign_in_change::google_linked, auth::sign_in_change::google_unlinked})
	{
		const auto m = mail::compose_sign_in_changed("ada@example.org", change, "Dec 8");
		CHECK(m.body == "On Dec 8, you " + std::string{auth::sign_in_change_words(change)} +
		                  " on your Northtown Robotics account.\n\n"
		                  "If this was you, there is nothing to do. If it was not, sign in on the team "
		                  "website and check My account, choose \"Forgot your password?\" on its sign-in "
		                  "page, or contact a coach.\n");
	}
}

// ── Claims ─────────────────────────────────────────────────────────────────

TEST_CASE("redeem_claim_with_google links, sets no password and signs every session out")
{
	fixture    f;
	const auto created = f.db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	const auto r = f.db.redeem_claim_with_google(created->claim_token, {"sub-alice", "alice@school.example"},
	                                             std::string{"Alice Smith"});
	REQUIRE(r.error == auth::claim_error::none);
	CHECK(r.user_id == created->user_id);
	CHECK(f.db.find_by_google("sub-alice")->id == created->user_id);
	CHECK(f.db.find_user("alice")->display_name == "Alice Smith");
	CHECK_FALSE(f.db.find_user("alice")->password_set);
	CHECK(f.db.has_usable_credential(created->user_id));
	CHECK_FALSE(f.db.claim_token_user(created->claim_token).has_value());
	CHECK(f.events(created->user_id, "claimed") == 1);
	CHECK(f.events(created->user_id, "google_linked") == 1);
}

TEST_CASE("redeem_claim_with_google clears an old password and the account's sign-ins")
{
	fixture    f;
	const auto id    = f.password_user("alice", "Alice");
	auto       stale = f.signed_in(id, "browser-1");
	const auto raw   = f.db.mint_claim_token(id, auth::actor::system());
	REQUIRE(raw.has_value());

	REQUIRE(f.db.redeem_claim_with_google(*raw, {"sub-alice", "alice@school.example"}, std::nullopt).error ==
	        auth::claim_error::none);
	auth::session_data out;
	CHECK_FALSE(f.db.authenticate("alice", password, out));
	CHECK(f.db.refresh_session(stale) == auth::refresh_result::sign_in_ended);
	CHECK(f.events(id, "password_removed") == 1);
}

TEST_CASE("redeem_claim_with_google refuses a Google account linked elsewhere and leaves the token unspent")
{
	fixture f;
	(void)f.google_user("alice", "Alice", "sub-shared");
	const auto created = f.db.create_user("bob", "Bob", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	const auto r =
	  f.db.redeem_claim_with_google(created->claim_token, {"sub-shared", "x@school.example"}, std::string{"Bobby"});
	CHECK(r.error == auth::claim_error::google_taken);
	CHECK_FALSE(r.sentence.empty());
	CHECK(r.sentence.find("alice") == std::string::npos);
	CHECK(r.sentence.find("Alice") == std::string::npos);
	CHECK(f.db.claim_token_user(created->claim_token) == created->user_id);
	CHECK(f.db.find_user("bob")->display_name == "Bob");
	CHECK_FALSE(f.db.has_usable_credential(created->user_id));
}

TEST_CASE("a coach's claim link clears a Google link")
{
	fixture    f;
	const auto id  = f.google_user("alice", "Alice", "sub-alice");
	const auto raw = f.db.mint_claim_token(id, auth::actor::system());
	REQUIRE(raw.has_value());

	REQUIRE(f.db.redeem_claim(*raw, password).error == auth::claim_error::none);
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
	CHECK_FALSE(f.db.find_user("alice")->google_linked);
	CHECK(f.events(id, "google_unlinked") == 1);
	auth::session_data out;
	CHECK(f.db.authenticate("alice", password, out));
}

TEST_CASE("a password reset on an account with a password and Google replaces the password and keeps the link")
{
	fixture    f;
	const auto id = f.both_user("alice", "Alice", "sub-alice");
	f.verify_email(id, "alice@example.org");

	const auto reset = f.db.begin_password_reset("alice");
	REQUIRE(reset.has_value());
	CHECK(f.db.claim_token_purpose(reset->raw_token) == auth::claim_purpose::reset);
	const std::string replaced = "another-fine-passphrase";
	REQUIRE(f.db.redeem_claim(reset->raw_token, replaced).error == auth::claim_error::none);

	auth::session_data out;
	CHECK(f.db.authenticate("alice", replaced, out));
	CHECK(f.db.find_by_google("sub-alice")->id == id);
	CHECK(f.events(id, "google_unlinked") == 0);
	CHECK(f.db.can_remove_credential(id));
}

TEST_CASE("a password reset on a password-only account still works")
{
	fixture    f;
	const auto id = f.password_user("alice", "Alice");
	f.verify_email(id, "alice@example.org");
	const auto reset = f.db.begin_password_reset("alice");
	REQUIRE(reset.has_value());
	CHECK(reset->address == "alice@example.org");
	const std::string replaced = "another-fine-passphrase";
	REQUIRE(f.db.redeem_claim(reset->raw_token, replaced).error == auth::claim_error::none);
	auth::session_data out;
	CHECK(f.db.authenticate("alice", replaced, out));
}

TEST_CASE("a Google-only account with a verified address gets no reset: nothing minted, nothing to mail")
{
	// The partner's ruling on the final review's I1: a reset only replaces a
	// password that exists, so a passer-by who changed the address on a
	// signed-in lab computer cannot use it to add a lasting password.
	fixture    f;
	const auto id = f.google_user("alice", "Alice", "sub-alice");
	f.verify_email(id, "alice@example.org");
	const auto before = f.db.events_for(id).size();

	CHECK_FALSE(f.db.begin_password_reset("alice").has_value());
	// As any other refusal: no token, no event, no trail.
	CHECK(f.db.events_for(id).size() == before);
	CHECK(f.events(id, "reset_requested") == 0);
}

TEST_CASE("a reset link for an account whose password was removed since is refused, and left unspent")
{
	fixture    f;
	const auto id = f.both_user("alice", "Alice", "sub-alice");
	f.verify_email(id, "alice@example.org");
	const auto reset = f.db.begin_password_reset("alice");
	REQUIRE(reset.has_value());
	REQUIRE(f.db.remove_password(id, "", "", password).error == auth::credential_error::none);

	// Invalid up front: the claim page asks this first, and says the link is
	// no longer valid without showing "Choose a password".
	CHECK_FALSE(f.db.claim_token_user(reset->raw_token).has_value());
	const auto r = f.db.redeem_claim(reset->raw_token, "another-fine-passphrase");
	CHECK(r.error == auth::claim_error::invalid_token);
	// Unspent: the row is still there, as minted.
	CHECK(f.db.claim_token_purpose(reset->raw_token) == auth::claim_purpose::reset);
	CHECK_FALSE(f.db.find_user("alice")->password_set);
	CHECK(f.db.find_by_google("sub-alice")->id == id);
}

TEST_CASE("a claim that removes a way in sends the notice")
{
	fixture f;
	SECTION("a password claim on a Google-linked account: Google unlinked")
	{
		const auto id = f.google_user("alice", "Alice", "sub-alice");
		f.verify_email(id, "alice@example.org");
		const auto raw = f.db.mint_claim_token(id, auth::actor::system());
		REQUIRE(raw.has_value());
		f.notices.clear();
		REQUIRE(f.db.redeem_claim(*raw, password).error == auth::claim_error::none);
		REQUIRE(f.notices.size() == 1);
		CHECK(f.notices[0].change == auth::sign_in_change::google_unlinked);
		CHECK(f.notices[0].address == "alice@example.org");
	}
	SECTION("a Google claim on a password account: password removed")
	{
		const auto id = f.password_user("alice", "Alice");
		f.verify_email(id, "alice@example.org");
		const auto raw = f.db.mint_claim_token(id, auth::actor::system());
		REQUIRE(raw.has_value());
		f.notices.clear();
		REQUIRE(f.db.redeem_claim_with_google(*raw, {"sub-alice", "a@school.example"}, std::nullopt).error ==
		        auth::claim_error::none);
		REQUIRE(f.notices.size() == 1);
		CHECK(f.notices[0].change == auth::sign_in_change::password_removed);
	}
	SECTION("a claim that removes nothing sends nothing")
	{
		const auto id = f.password_user("alice", "Alice");
		f.verify_email(id, "alice@example.org");
		const auto raw = f.db.mint_claim_token(id, auth::actor::system());
		REQUIRE(raw.has_value());
		f.notices.clear();
		REQUIRE(f.db.redeem_claim(*raw, "another-fine-passphrase").error == auth::claim_error::none);
		CHECK(f.notices.empty());
	}
}

TEST_CASE("a coach's claim link is a claim, and a new account's is too")
{
	fixture    f;
	const auto created = f.db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	CHECK(f.db.claim_token_purpose(created->claim_token) == auth::claim_purpose::claim);
	const auto raw = f.db.mint_claim_token(created->user_id, auth::actor::system());
	REQUIRE(raw.has_value());
	CHECK(f.db.claim_token_purpose(*raw) == auth::claim_purpose::claim);
	CHECK_FALSE(f.db.claim_token_purpose("not-a-token").has_value());
}

TEST_CASE("a Google claim with a reset link is refused, and the link stays unspent")
{
	fixture    f;
	const auto id = f.password_user("alice", "Alice");
	f.verify_email(id, "alice@example.org");
	const auto reset = f.db.begin_password_reset("alice");
	REQUIRE(reset.has_value());

	const auto r = f.db.redeem_claim_with_google(reset->raw_token, {"sub-alice", "a@school.example"}, std::nullopt);
	CHECK(r.error == auth::claim_error::invalid_token);
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
	CHECK(f.db.claim_token_user(reset->raw_token) == id);
	auth::session_data out;
	CHECK(f.db.authenticate("alice", password, out));
}

TEST_CASE("verify_password answers only the account's current password, and never for a Google-only account")
{
	fixture    f;
	const auto id = f.password_user("alice", "Alice");
	CHECK(f.db.verify_password(id, password));
	CHECK_FALSE(f.db.verify_password(id, "not-the-passphrase"));
	CHECK_FALSE(f.db.verify_password(id, ""));
	CHECK_FALSE(f.db.verify_password(id + 1000, password));

	const auto google = f.google_user("bob", "Bob", "sub-bob");
	CHECK_FALSE(f.db.verify_password(google, ""));
	CHECK_FALSE(f.db.verify_password(google, password));
	// Changes nothing: no event, no notice.
	CHECK(f.notices.empty());
}

// ── Proved once, changed later (Task 4 fix round 1): a check of the password
// yields the stored hash it matched; each change takes that hash in place of
// the password, and compares it inside its own write. ──

TEST_CASE("prove_password answers the stored hash it matched, and nothing for a wrong password")
{
	fixture    f;
	const auto id    = f.password_user("alice", "Alice");
	const auto proof = f.db.prove_password(id, password);
	REQUIRE(proof.has_value());
	CHECK_FALSE(proof->empty());
	CHECK(proof->find(password) == std::string::npos);
	CHECK_FALSE(f.db.prove_password(id, "not-the-passphrase").has_value());
	CHECK_FALSE(f.db.prove_password(id + 1000, password).has_value());
	const auto google = f.google_user("bob", "Bob", "sub-bob");
	CHECK_FALSE(f.db.prove_password(google, "").has_value());
}

TEST_CASE("each proved change goes through with a fresh proof")
{
	fixture    f;
	const auto id   = f.password_user("alice", "Alice");
	const auto keep = f.signed_in(id, "browser-1");
	CHECK(f.db
	        .link_google_proved(id, keep.token_hash, *f.db.prove_password(id, password),
	                            {"sub-alice", "a@school.example"})
	        .error == auth::credential_error::none);
	CHECK(
	  f.db.unlink_google_proved(id, keep.token_hash, keep.browser_id, *f.db.prove_password(id, password)).error ==
	  auth::credential_error::none);
	REQUIRE(f.db.link_google(id, password, {"sub-alice", "a@school.example"}).error == auth::credential_error::none);
	CHECK(
	  f.db.remove_password_proved(id, keep.token_hash, keep.browser_id, *f.db.prove_password(id, password)).error ==
	  auth::credential_error::none);
	CHECK_FALSE(f.db.find_user_by_id(id)->password_set);
}

TEST_CASE("a proof made before the password changed is refused by every proved change, and changes nothing")
{
	fixture    f;
	const auto id    = f.password_user("alice", "Alice");
	const auto proof = f.db.prove_password(id, password);
	REQUIRE(proof.has_value());
	REQUIRE(f.db.change_password(id, "", "", password, "another-fine-passphrase").error ==
	        auth::change_password_error::none);

	const auto keep   = f.signed_in(id, "browser-1");
	const auto linked = f.db.link_google_proved(id, keep.token_hash, *proof, {"sub-alice", "a@school.example"});
	CHECK(linked.error == auth::credential_error::stale_proof);
	CHECK_FALSE(linked.sentence.empty());
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());

	const auto fresh = f.db.prove_password(id, "another-fine-passphrase");
	REQUIRE(fresh.has_value());
	REQUIRE(f.db.link_google_proved(id, keep.token_hash, *fresh, {"sub-alice", "a@school.example"}).error ==
	        auth::credential_error::none);
	CHECK(f.db.unlink_google_proved(id, keep.token_hash, keep.browser_id, *proof).error ==
	      auth::credential_error::stale_proof);
	CHECK(f.db.remove_password_proved(id, keep.token_hash, keep.browser_id, *proof).error ==
	      auth::credential_error::stale_proof);
	CHECK(f.db.find_user_by_id(id)->password_set);
	CHECK(f.db.find_by_google("sub-alice").has_value());
}

TEST_CASE("an empty proof is refused, whatever the account holds")
{
	fixture    f;
	const auto id = f.google_user("gina", "Gina", "sub-gina");
	CHECK(f.db.remove_password_proved(id, "", "", "").error == auth::credential_error::stale_proof);
	CHECK(f.db.unlink_google_proved(id, "", "", "").error == auth::credential_error::stale_proof);
	CHECK(f.db.find_by_google("sub-gina").has_value());
}

TEST_CASE("a proved unlink or removal whose sign-in has ended since is refused, and changes nothing")
{
	// The proof was made in a sign-in; a sign-out, an expiry or another
	// browser's change ending it between the screen's check and the write
	// leaves nobody to make the change for (Task 4 re-review, minor 1).
	fixture    f;
	const auto id    = f.both_user("alice", "Alice", "sub-alice");
	const auto keep  = f.signed_in(id, "browser-1");
	const auto proof = f.db.prove_password(id, password);
	REQUIRE(proof.has_value());
	f.db.end_browser_sign_in(keep.token_hash, "");
	f.notices.clear();

	const auto unlinked = f.db.unlink_google_proved(id, keep.token_hash, keep.browser_id, *proof);
	CHECK(unlinked.error == auth::credential_error::signed_out);
	CHECK(unlinked.sentence == auth::sign_in_ended_sentence);
	const auto removed = f.db.remove_password_proved(id, keep.token_hash, keep.browser_id, *proof);
	CHECK(removed.error == auth::credential_error::signed_out);
	CHECK(f.db.find_by_google("sub-alice").has_value());
	CHECK(f.db.find_user_by_id(id)->password_set);
	CHECK(f.events(id, "google_unlinked") == 0);
	CHECK(f.events(id, "password_removed") == 0);
	CHECK(f.notices.empty());

	SECTION("an empty token is no sign-in either")
	{
		CHECK(f.db.unlink_google_proved(id, "", "", *proof).error == auth::credential_error::signed_out);
		CHECK(f.db.remove_password_proved(id, "", "", *proof).error == auth::credential_error::signed_out);
	}
	SECTION("another account's sign-in is not this one's")
	{
		const auto bob  = f.password_user("bob", "Bob");
		const auto bobs = f.signed_in(bob, "browser-1");
		CHECK(f.db.unlink_google_proved(id, bobs.token_hash, "", *proof).error == auth::credential_error::signed_out);
		CHECK(f.db.find_by_google("sub-alice").has_value());
	}
}

TEST_CASE("google_only_count counts accounts whose one way in is Google")
{
	fixture f;
	CHECK(f.db.google_only_count() == 0);
	f.password_user("pat", "Pat");
	f.both_user("bo", "Bo", "sub-bo");
	f.google_user("gina", "Gina", "sub-gina");
	f.google_user("gus", "Gus", "sub-gus");
	// Not set up: no way in at all, which is not Google's to restore.
	REQUIRE(f.db.create_user("una", "Una", auth::role::student, auth::actor::system()).has_value());
	CHECK(f.db.google_only_count() == 2);
}

TEST_CASE("a proved link whose sign-in has ended since is refused, and links nothing")
{
	// Google's answer comes after a round trip, the widest window of the
	// three: another browser's Unlink, a sign-out or an expiry ends the
	// sign-in without changing the password (Task 5 review, Important 1).
	fixture    f;
	const auto id    = f.password_user("alice", "Alice");
	const auto keep  = f.signed_in(id, "browser-1");
	const auto proof = f.db.prove_password(id, password);
	REQUIRE(proof.has_value());
	f.db.end_browser_sign_in(keep.token_hash, "");
	f.notices.clear();

	const auto linked = f.db.link_google_proved(id, keep.token_hash, *proof, {"sub-alice", "a@school.example"});
	CHECK(linked.error == auth::credential_error::signed_out);
	CHECK(linked.sentence == auth::sign_in_ended_sentence);
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
	CHECK(f.events(id, "google_linked") == 0);
	CHECK(f.notices.empty());

	SECTION("an empty token is no sign-in either")
	{
		CHECK(f.db.link_google_proved(id, "", *proof, {"sub-alice", "a@school.example"}).error ==
		      auth::credential_error::signed_out);
	}
	SECTION("another account's sign-in is not this one's")
	{
		const auto bob  = f.password_user("bob", "Bob");
		const auto bobs = f.signed_in(bob, "browser-1");
		CHECK(f.db.link_google_proved(id, bobs.token_hash, *proof, {"sub-alice", "a@school.example"}).error ==
		      auth::credential_error::signed_out);
		CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
	}
}

// ── The accounts revision ──────────────────────────────────────────────────
// (spec 2026-12-15-dynamic-updates-design.md, "Accounts, updating in place")
// /admin/accounts draws again only when it moved, so every write the list or
// an open Manage shows moves it, and a sign-in or a token refresh does not.

namespace
{
	// Whether `write` moved the revision.
	template<typename Write>
	bool moves(auth::user_db& db, Write write)
	{
		const auto before = db.accounts_revision();
		write();
		return db.accounts_revision() != before;
	}
} // namespace

TEST_CASE("the accounts revision moves for every write the list or Manage shows")
{
	fixture     f;
	const auto  boss = f.db.create_user("boss", "Boss", auth::role::admin, auth::actor::system())->user_id;
	const auto  by   = auth::actor::user(boss);
	long long   made = 0;
	std::string token;

	CHECK(moves(f.db, [&] {
		const auto created = f.db.create_user("ava", "Ava", auth::role::student, by);
		REQUIRE(created.has_value());
		made  = created->user_id;
		token = created->claim_token;
	}));
	// A new claim link changes Set up's "link created <date>".
	CHECK(moves(f.db, [&] { token = f.db.mint_claim_token(made, by).value(); }));
	CHECK(moves(f.db, [&] { REQUIRE(f.db.redeem_claim(token, password).error == auth::claim_error::none); }));
	CHECK(moves(f.db, [&] { REQUIRE(f.db.change_role(made, auth::role::mentor, by) == auth::admin_error::none); }));
	CHECK(moves(f.db, [&] { REQUIRE(f.db.set_display_name(by, made, "Ava Q").has_value()); }));
	CHECK(moves(f.db, [&] { REQUIRE(f.db.set_photo_uploader(by, made, true)); }));
	CHECK(moves(f.db, [&] { REQUIRE(f.db.set_content_drafter(by, made, true)); }));
	CHECK(moves(f.db, [&] { REQUIRE(f.db.set_name_self_service(by, made, false)); }));
	CHECK(moves(f.db, [&] { REQUIRE(f.db.set_task_creator(by, made, true)); }));
	CHECK(moves(f.db, [&] { REQUIRE(f.db.change_role(made, auth::role::coach, by) == auth::admin_error::none); }));
	CHECK(moves(f.db, [&] { REQUIRE(f.db.set_attendance_editor(by, made, true)); }));
	// Manage's line says whether an address is set and confirmed.
	CHECK(moves(f.db, [&] { REQUIRE(f.db.set_email(made, "ava@school.example", by) == auth::email_error::none); }));
	const auto verification = f.db.mint_verification_token(made, auth::actor::user(made), "ava@school.example");
	REQUIRE(verification.has_value());
	CHECK(moves(f.db, [&] { REQUIRE(f.db.redeem_verification(*verification)); }));
	CHECK(
	  moves(f.db, [&] { REQUIRE(f.db.remove_email(made, auth::actor::user(made)) == auth::email_error::none); }));
	CHECK(moves(f.db, [&] { REQUIRE(f.db.remove_user(made, by) == auth::admin_error::none); }));
}

TEST_CASE("the accounts revision moves for a claim with Google and each change to the ways in")
{
	fixture f;
	// Created, then claimed with Google: Not set up becomes Google.
	const auto created = f.db.create_user("alice", "Alice", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());
	CHECK(moves(f.db, [&] {
		REQUIRE(
		  f.db.redeem_claim_with_google(created->claim_token, {"sub-alice", "alice@school.example"}, std::nullopt)
		    .error == auth::claim_error::none);
	}));

	const auto id   = f.password_user("bob", "Bob");
	auto       keep = f.signed_in(id, "browser-1");
	CHECK(moves(f.db, [&] {
		REQUIRE(f.db.link_google(id, password, {"sub-bob", "bob@school.example"}).error ==
		        auth::credential_error::none);
	}));
	CHECK(moves(f.db, [&] {
		REQUIRE(f.db.remove_password(id, keep.token_hash, keep.browser_id, password).error ==
		        auth::credential_error::none);
	}));

	const auto carol      = f.both_user("carol", "Carol", "sub-carol");
	auto       carol_keep = f.signed_in(carol, "browser-1");
	CHECK(moves(f.db, [&] {
		REQUIRE(f.db.unlink_google(carol, carol_keep.token_hash, carol_keep.browser_id, password).error ==
		        auth::credential_error::none);
	}));
}

TEST_CASE("the accounts revision stays for a sign-in and a token refresh")
{
	fixture    f;
	const auto id = f.both_user("alice", "Alice", "sub-alice");

	auth::session_data out;
	CHECK_FALSE(moves(f.db, [&] { REQUIRE(f.db.authenticate("alice", password, out)); }));
	CHECK_FALSE(moves(f.db, [&] {
		auth::session_data google;
		REQUIRE(f.db.sign_in_google({"sub-alice", "alice@school.example"}, google));
	}));
	auto session = f.signed_in(id, "browser-1");
	CHECK_FALSE(moves(f.db, [&] { CHECK(f.db.refresh_session(session) == auth::refresh_result::refreshed); }));
	CHECK_FALSE(moves(f.db, [&] { f.db.find_user_by_id(id); }));
}

TEST_CASE("a display name changed moves the board's revision too: cards draw an assignee's initials")
{
	fixture    f;
	const auto id     = f.password_user("alice", "Alice");
	const auto before = tasks::board_revision_now();
	REQUIRE(f.db.set_display_name(auth::actor::system(), id, "Alice Smith").has_value());
	CHECK(tasks::board_revision_now() != before);
}
