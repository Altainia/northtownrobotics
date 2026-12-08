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
#include "temp_path.hpp"

// Signing in with Google, the data layer: each account's Google link and the
// rules for adding and removing a way in (spec 2026-12-08-google-sign-in).

namespace
{
	using namespace std::chrono_literals;

	constexpr auto password = "a-fine-passphrase";

	// A fixed "now" for the freshness rule.
	const std::chrono::sys_seconds fixed_now{std::chrono::sys_days{std::chrono::year{2026} / 12 / 8} + 15h};

	struct fixture
	{
		auth::user_db                  db{":memory:"};
		std::vector<auth::sign_in_notice> notices;

		fixture()
		{
			db.set_clock([] { return fixed_now; });
			db.set_sign_in_notice_writer(
			  [this](Wt::Dbo::Session&, const auth::sign_in_notice& n) { notices.push_back(n); });
		}

		long long password_user(const std::string& username, const std::string& name)
		{
			const auto created = db.create_user(username, name, auth::role::student, auth::actor::system());
			REQUIRE(created.has_value());
			REQUIRE(db.redeem_claim(created->claim_token, password).error == auth::claim_error::none);
			return created->user_id;
		}

		long long google_user(const std::string& username, const std::string& name, const std::string& sub)
		{
			const auto created = db.create_user(username, name, auth::role::student, auth::actor::system());
			REQUIRE(created.has_value());
			REQUIRE(db.redeem_claim_with_google(created->claim_token, {sub, username + "@school.example"},
			                                    std::nullopt)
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
			s.user_id    = id;
			s.browser_id = browser;
			const auto raw = db.create_session_token(s);
			auth::session_data out;
			REQUIRE(db.verify_session_token(raw, out));
			out.browser_id = browser;
			return out;
		}
	};

	auth::google_proof fresh(const std::string& sub) { return {sub, fixed_now - 10s}; }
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

TEST_CASE("remove_password refuses a proof from another Google account")
{
	fixture    f;
	const auto id = f.both_user("alice", "Alice", "sub-alice");

	const auto r = f.db.remove_password(id, "", "", fresh("sub-someone-else"));
	CHECK(r.error == auth::credential_error::google_mismatch);
	CHECK_FALSE(r.sentence.empty());
	auth::session_data out;
	CHECK(f.db.authenticate("alice", password, out));
}

TEST_CASE("remove_password refuses a Google sign-in older than five minutes")
{
	fixture    f;
	const auto id = f.both_user("alice", "Alice", "sub-alice");

	const auto r = f.db.remove_password(id, "", "", {"sub-alice", fixed_now - 301s});
	CHECK(r.error == auth::credential_error::stale_google);
	CHECK_FALSE(r.sentence.empty());
	auth::session_data out;
	CHECK(f.db.authenticate("alice", password, out));

	// Exactly five minutes is still fresh.
	CHECK(f.db.remove_password(id, "", "", {"sub-alice", fixed_now - 300s}).error == auth::credential_error::none);
}

TEST_CASE("remove_password refuses the last credential")
{
	fixture    f;
	const auto id = f.google_user("alice", "Alice", "sub-alice");

	const auto r = f.db.remove_password(id, "", "", fresh("sub-alice"));
	CHECK(r.error == auth::credential_error::last_credential);
	CHECK(f.events(id, "password_removed") == 0);
}

TEST_CASE("remove_password removes it and ends every other sign-in but this browser's")
{
	fixture    f;
	const auto id   = f.both_user("alice", "Alice", "sub-alice");
	auto       keep = f.signed_in(id, "browser-1");
	auto       away = f.signed_in(id, "browser-2");

	const auto r = f.db.remove_password(id, keep.token_hash, keep.browser_id, fresh("sub-alice"));
	REQUIRE(r.error == auth::credential_error::none);
	auth::session_data out;
	CHECK_FALSE(f.db.authenticate("alice", password, out));
	CHECK(f.db.has_usable_credential(id));
	CHECK_FALSE(f.db.find_user("alice")->password_set);
	CHECK(f.db.refresh_session(keep) == auth::refresh_result::refreshed);
	CHECK(f.db.refresh_session(away) == auth::refresh_result::sign_in_ended);
	CHECK(f.events(id, "password_removed") == 1);
}

// ── Setting a password ─────────────────────────────────────────────────────

TEST_CASE("set_password_with_google refuses another Google account, a stale sign-in and a weak password")
{
	fixture    f;
	const auto id = f.google_user("alice", "Alice", "sub-alice");

	CHECK(f.db.set_password_with_google(id, fresh("sub-other"), "another-fine-passphrase").error ==
	      auth::credential_error::google_mismatch);
	CHECK(f.db.set_password_with_google(id, {"sub-alice", fixed_now - 301s}, "another-fine-passphrase").error ==
	      auth::credential_error::stale_google);
	const auto weak = f.db.set_password_with_google(id, fresh("sub-alice"), "short");
	CHECK(weak.error == auth::credential_error::weak_password);
	CHECK(weak.sentence == auth::password_message(auth::password_problem::too_short));
	CHECK_FALSE(f.db.find_user("alice")->password_set);
	CHECK(f.events(id, "password_set") == 0);
}

TEST_CASE("set_password_with_google sets one and ends no sign-in")
{
	fixture    f;
	const auto id     = f.google_user("alice", "Alice", "sub-alice");
	auto       other  = f.signed_in(id, "browser-2");
	const auto tokens = f.db.session_token_count();

	REQUIRE(f.db.set_password_with_google(id, fresh("sub-alice"), "another-fine-passphrase").error ==
	        auth::credential_error::none);
	auth::session_data out;
	CHECK(f.db.authenticate("alice", "another-fine-passphrase", out));
	CHECK(f.db.session_token_count() == tokens + 0);
	CHECK(f.db.refresh_session(other) == auth::refresh_result::refreshed);
	CHECK(f.events(id, "password_set") == 1);
	CHECK(f.db.can_remove_credential(id));
}

TEST_CASE("set_password_with_google refuses an account that already has a password")
{
	fixture    f;
	const auto id = f.both_user("alice", "Alice", "sub-alice");

	const auto r = f.db.set_password_with_google(id, fresh("sub-alice"), "another-fine-passphrase");
	CHECK(r.error == auth::credential_error::password_exists);
	CHECK(r.sentence == "This account already has a password. Use Change password instead.");
	auth::session_data out;
	CHECK(f.db.authenticate("alice", password, out));
	CHECK_FALSE(f.db.authenticate("alice", "another-fine-passphrase", out));
	CHECK(f.events(id, "password_set") == 0);
}

TEST_CASE("set_password_with_google ends a pending claim or reset link, as change_password does")
{
	fixture    f;
	const auto id  = f.google_user("alice", "Alice", "sub-alice");
	const auto raw = f.db.mint_claim_token(id, auth::actor::system());
	REQUIRE(raw.has_value());

	REQUIRE(f.db.set_password_with_google(id, fresh("sub-alice"), "another-fine-passphrase").error ==
	        auth::credential_error::none);
	CHECK_FALSE(f.db.claim_token_user(*raw).has_value());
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
	fixture         f;
	const auto      both    = f.both_user("alice", "Alice", "sub-alice");
	const auto      pw      = f.password_user("bob", "Bob");
	constexpr auto  missing = "Google didn't say which account signed in. Nothing was changed.";

	const auto linked = f.db.link_google(pw, password, {"", "x@school.example"});
	CHECK(linked.error == auth::credential_error::google_missing);
	CHECK(linked.sentence == missing);
	const auto removed = f.db.remove_password(both, "", "", fresh(""));
	CHECK(removed.error == auth::credential_error::google_missing);
	CHECK(removed.sentence == missing);
	CHECK(f.db.set_password_with_google(both, fresh(""), "another-fine-passphrase").error ==
	      auth::credential_error::google_missing);

	const auto created = f.db.create_user("carol", "Carol", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	const auto claimed = f.db.redeem_claim_with_google(created->claim_token, {"", "x@school.example"}, std::nullopt);
	CHECK(claimed.error == auth::claim_error::google_missing);
	CHECK(claimed.sentence == "Google didn't say which account signed in. Nothing was changed.");
	CHECK(f.db.claim_token_user(created->claim_token) == created->user_id);
}

TEST_CASE("a Google sign-in from the future is stale too")
{
	fixture    f;
	const auto id = f.both_user("alice", "Alice", "sub-alice");

	CHECK(f.db.remove_password(id, "", "", {"sub-alice", fixed_now + 301s}).error ==
	      auth::credential_error::stale_google);
	CHECK(f.db.find_user("alice")->password_set);
}

TEST_CASE("each change to an account that is gone is not_found")
{
	fixture        f;
	constexpr long long gone = 999;

	const auto linked = f.db.link_google(gone, password, {"sub-x", "x@school.example"});
	CHECK(linked.error == auth::credential_error::not_found);
	CHECK_FALSE(linked.sentence.empty());
	CHECK(f.db.unlink_google(gone, "", "", password).error == auth::credential_error::not_found);
	CHECK(f.db.set_password_with_google(gone, fresh("sub-x"), "another-fine-passphrase").error ==
	      auth::credential_error::not_found);
	CHECK(f.db.remove_password(gone, "", "", fresh("sub-x")).error == auth::credential_error::not_found);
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
	REQUIRE(f.db.remove_password(id, "", "", fresh("sub-alice")).error == auth::credential_error::none);
	REQUIRE(f.db.set_password_with_google(id, fresh("sub-alice"), "another-fine-passphrase").error ==
	        auth::credential_error::none);
	REQUIRE(f.db.unlink_google(id, "", "", "another-fine-passphrase").error == auth::credential_error::none);

	REQUIRE(f.notices.size() == 4);
	const std::vector<auth::sign_in_change> expected{auth::sign_in_change::google_linked,
	                                                 auth::sign_in_change::password_removed,
	                                                 auth::sign_in_change::password_set,
	                                                 auth::sign_in_change::google_unlinked};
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
	CHECK(auth::sign_in_change_words(auth::sign_in_change::password_set) == "set a password");
	CHECK(auth::sign_in_change_words(auth::sign_in_change::password_removed) == "removed your password");
}

TEST_CASE("a notice written by the writer reaches the outbox in the change's transaction")
{
	const auto path = test_support::unique_temp_path("google-notice").string() + ".sqlite3";
	mail::queue outbox{path};
	{
		auth::user_db db{path};
		db.set_sign_in_notice_writer([](Wt::Dbo::Session& session, const auth::sign_in_notice& n) {
			mail::enqueue_on(session,
			                 mail::compose_sign_in_changed(n.address, auth::sign_in_change_words(n.change), "Dec 8"));
		});
		const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
		REQUIRE(created.has_value());
		REQUIRE(db.redeem_claim(created->claim_token, password).error == auth::claim_error::none);
		const auto id = created->user_id;
		REQUIRE(db.set_email(id, "alice@example.org", auth::actor::user(id)) == auth::email_error::none);
		const auto token = db.mint_verification_token(id, auth::actor::user(id), "alice@example.org");
		REQUIRE(token.has_value());
		REQUIRE(db.redeem_verification(*token));

		REQUIRE(db.link_google(id, password, {"sub-alice", "a@school.example"}).error ==
		        auth::credential_error::none);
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
	const auto m = mail::compose_sign_in_changed("ada@example.org", "removed your password", "Dec 8, 3:00 pm");
	CHECK(m.to == "ada@example.org");
	CHECK(m.kind == mail::message_kind::immediate);
	CHECK(m.subject == "How you sign in to Northtown Robotics changed");
	CHECK(m.body.find("removed your password") != std::string::npos);
	CHECK(m.body.find("Dec 8, 3:00 pm") != std::string::npos);
	CHECK(m.body.find("http") == std::string::npos);
	CHECK(m.body.find("/members") == std::string::npos);
	CHECK(m.body.find("claim/") == std::string::npos);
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
	fixture    f;
	(void)f.google_user("alice", "Alice", "sub-shared");
	const auto created = f.db.create_user("bob", "Bob", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	const auto r = f.db.redeem_claim_with_google(created->claim_token, {"sub-shared", "x@school.example"},
	                                             std::string{"Bobby"});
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

TEST_CASE("a password reset on a Google-linked account sets the password and keeps the link")
{
	fixture    f;
	const auto id = f.google_user("alice", "Alice", "sub-alice");
	f.verify_email(id, "alice@example.org");

	const auto reset = f.db.begin_password_reset("alice");
	REQUIRE(reset.has_value());
	CHECK(f.db.claim_token_purpose(reset->raw_token) == auth::claim_purpose::reset);
	REQUIRE(f.db.redeem_claim(reset->raw_token, password).error == auth::claim_error::none);

	auth::session_data out;
	CHECK(f.db.authenticate("alice", password, out));
	CHECK(f.db.find_by_google("sub-alice")->id == id);
	CHECK(f.events(id, "google_unlinked") == 0);
	CHECK(f.db.can_remove_credential(id));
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
