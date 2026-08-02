#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WDateTime.h>

#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

#include "auth/user.hpp"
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

TEST_CASE("username uniqueness is enforced at the database layer, not just by create_user's check")
{
	// A real file, not :memory: — a second, independent session needs to see
	// the same schema and data user_db created, which an in-memory database
	// (private to its own connection) cannot provide. This is the only way to
	// prove the unique index exists, rather than that create_user's
	// check-then-insert merely ran first: a test that only calls create_user
	// twice would pass whether or not the index is there.
	const auto db_path = std::filesystem::temp_directory_path() / "ntr-test-user-db-uniqueness.sqlite3";
	std::filesystem::remove(db_path);

	{
		auth::user_db db{db_path.string()};
		REQUIRE(db.create_user("alice", "Alice", auth::role::student, 0).has_value());
	}

	// A second session, independent of the one above, so create_user's
	// application-level "is this username taken" check is never consulted —
	// only the schema itself stands in the way.
	Wt::Dbo::Session session;
	session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
	session.mapClass<user_record>("auth_user");

	Wt::Dbo::Transaction t{session};
	auto dup           = std::make_unique<user_record>();
	dup->username      = "alice";
	dup->display_name  = "Alice Two";
	dup->password_hash = "";
	dup->role_name     = "admin";
	dup->created_at    = Wt::WDateTime::currentDateTime();
	session.add(std::move(dup));

	CHECK_THROWS_AS(session.flush(), Wt::Dbo::Exception);

	std::filesystem::remove(db_path);
}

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

	// A real, file-backed database path unique to this process. Two
	// concurrent runs of this binary on one host (or two developers running
	// the suite at once against a shared /tmp) would otherwise collide on a
	// fixed filename -- the two tests below spawn threads and hold real
	// SQLite locks, so they are the ones most likely to still be running
	// when something else on the host goes wrong.
	std::filesystem::path unique_temp_db_path(const std::string& stem)
	{
		return std::filesystem::temp_directory_path() / (stem + "-" + std::to_string(::getpid()) + ".sqlite3");
	}

	// Removes its path on construction (in case a previous run of this
	// process's own tests left one behind) and again on destruction --
	// including when a REQUIRE aborts the test case partway through, since
	// Catch2 unwinds that via a thrown exception and a plain function-level
	// "remove at the end" line would never run. A failing precondition
	// should not also leak a temp file for the next run to trip over.
	class temp_db_file
	{
	public:
		explicit temp_db_file(std::filesystem::path path): m_path{std::move(path)} { std::filesystem::remove(m_path); }
		~temp_db_file() { std::filesystem::remove(m_path); }

		temp_db_file(const temp_db_file&)            = delete;
		temp_db_file& operator=(const temp_db_file&) = delete;

		const std::filesystem::path& path() const { return m_path; }

	private:
		std::filesystem::path m_path;
	};

	// The outcome of one change_role() call, safe to hand back across a
	// thread boundary. A regular return value cannot represent "it threw",
	// and letting the exception itself cross the thread boundary uncaught
	// is exactly the std::terminate hazard try_change_role() exists to
	// avoid -- see its own comment.
	struct change_role_outcome
	{
		bool              threw{false};
		std::string       what;
		auth::admin_error result{auth::admin_error::not_found};
	};

	// Runs change_role() and reports what happened instead of letting an
	// exception propagate. This matters specifically because the caller
	// runs this inside a std::thread: an uncaught exception escaping a
	// thread's entry function calls std::terminate, not "this test case
	// fails" -- it takes down the whole test binary, including every
	// unrelated case in it. A real SQLITE_BUSY under contention (see
	// Sqlite3::init()'s 1-second busy timeout) is exactly the kind of thing
	// that must become a recorded, assertable outcome, not a crash.
	change_role_outcome try_change_role(auth::user_db&   db,
	                                    long long         user_id,
	                                    auth::role        new_role,
	                                    long long         actor_id)
	{
		change_role_outcome outcome;
		try
		{
			outcome.result = db.change_role(user_id, new_role, actor_id);
		}
		catch(const std::exception& e)
		{
			outcome.threw = true;
			outcome.what  = e.what();
		}
		catch(...)
		{
			outcome.threw = true;
			outcome.what  = "non-std::exception thrown";
		}
		return outcome;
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

TEST_CASE("a corrupted stored password hash fails closed instead of throwing")
{
	// This project's database is inspected and hand-edited directly in lieu
	// of an admin UI (docs/known-issues.md), so a truncated or otherwise
	// malformed password_hash is a real possibility on a real row, not a
	// hypothetical. authenticate() must keep its promise of a bool and an
	// untouched `out` even then, rather than letting bcrypt's internal
	// exception escape into a Wt widget click handler.
	//
	// A real file, not :memory: — a second, independent session needs to see
	// the same row user_db wrote, which an in-memory database (private to its
	// own connection) cannot provide. Same pattern as the uniqueness test
	// above.
	const auto db_path = std::filesystem::temp_directory_path() / "ntr-test-user-db-corrupt-hash.sqlite3";
	std::filesystem::remove(db_path);

	long long id = 0;
	{
		auth::user_db db{db_path.string()};
		id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");
	}

	// A second, independent session, so authenticate() below never goes
	// through user_db's own write paths — the corruption is written directly
	// against the table, the way a hand-edit would be.
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
		session.mapClass<user_record>("auth_user");

		Wt::Dbo::Transaction t{session};
		auto row = session.find<user_record>().where("id = ?").bind(id).resultValue();
		REQUIRE(row);
		row.modify()->password_hash = "not-a-real-bcrypt-hash";
		t.commit();
	}

	auth::user_db      db{db_path.string()};
	auth::session_data out_session;

	// Sentinel so a thrown exception could not be mistaken for a pass: if
	// authenticate() throws, CHECK_NOTHROW fails and `authenticated` is never
	// reassigned away from this sentinel value.
	bool authenticated = true;
	CHECK_NOTHROW(authenticated = db.authenticate("alice", "a-fine-passphrase", out_session));
	CHECK_FALSE(authenticated);
	CHECK_FALSE(out_session.logged_in);
	CHECK(out_session.user_id == 0);

	std::filesystem::remove(db_path);
}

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

	// Now `coach` is the only one left. Any real account permitted to act
	// here (see "only a manager may act", below) itself holds manage_users
	// and is not the target, so it would remain behind as a manager --
	// remove_user can never actually reach zero through a real actor once
	// actor_is_permitted_locked is in force. Only the system (actor_id == 0,
	// --create-admin's convention, uncounted because it is not a row) can
	// still reach this guard for removal.
	CHECK(db.remove_user(coach_id, 0) == auth::admin_error::last_manager);
	CHECK(db.find_user("coach").has_value());

	// A student trying the same removal is refused for a different reason
	// first: they are never a permitted actor at all, last manager or not.
	const auto other_id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "third-passphrase");
	CHECK(db.remove_user(coach_id, other_id) == auth::admin_error::not_permitted);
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

TEST_CASE("only a manager may change another account's role")
{
	auth::user_db db{":memory:"};
	const auto    admin_id   = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    student_id = make_signed_up_user(db, "student1", "Student", auth::role::student, "another-passphrase");
	const auto    mentor_id  = make_signed_up_user(db, "mentor1", "Mentor", auth::role::mentor, "third-passphrase");
	const auto    coach_id   = make_signed_up_user(db, "coach1", "Coach", auth::role::coach, "fourth-passphrase");
	const auto    target_id  = make_signed_up_user(db, "alice", "Alice", auth::role::student, "fifth-passphrase");

	// actor_id only fed the audit row before this fix -- neither a student
	// nor a mentor holds manage_users, so neither may act, no matter what
	// they are trying to do.
	CHECK(db.change_role(target_id, auth::role::coach, student_id) == auth::admin_error::not_permitted);
	CHECK(db.change_role(target_id, auth::role::coach, mentor_id) == auth::admin_error::not_permitted);
	CHECK(db.find_user("alice")->user_role == auth::role::student);

	// A coach and an admin both hold manage_users, so both may.
	CHECK(db.change_role(target_id, auth::role::coach, coach_id) == auth::admin_error::none);
	CHECK(db.find_user("alice")->user_role == auth::role::coach);
	CHECK(db.change_role(target_id, auth::role::student, admin_id) == auth::admin_error::none);
	CHECK(db.find_user("alice")->user_role == auth::role::student);

	// And the system -- actor_id 0, the convention create_user and
	// --create-admin already use -- always may, with no user row behind it.
	CHECK(db.change_role(target_id, auth::role::mentor, 0) == auth::admin_error::none);
	CHECK(db.find_user("alice")->user_role == auth::role::mentor);
}

TEST_CASE("only a manager may remove an account")
{
	auth::user_db db{":memory:"};
	const auto    admin_id   = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    student_id = make_signed_up_user(db, "student1", "Student", auth::role::student, "another-passphrase");
	const auto    mentor_id  = make_signed_up_user(db, "mentor1", "Mentor", auth::role::mentor, "third-passphrase");
	const auto    coach_id   = make_signed_up_user(db, "coach1", "Coach", auth::role::coach, "fourth-passphrase");
	const auto    victim1    = make_signed_up_user(db, "victim1", "Victim One", auth::role::student, "fifth-passphrase");
	const auto    victim2    = make_signed_up_user(db, "victim2", "Victim Two", auth::role::student, "sixth-passphrase");
	const auto    victim3    = make_signed_up_user(db, "victim3", "Victim Three", auth::role::student, "seventh-passphrase");

	CHECK(db.remove_user(victim1, student_id) == auth::admin_error::not_permitted);
	CHECK(db.remove_user(victim1, mentor_id) == auth::admin_error::not_permitted);
	CHECK(db.find_user("victim1").has_value());

	// A coach, an admin, and the system all may.
	CHECK(db.remove_user(victim1, coach_id) == auth::admin_error::none);
	CHECK(db.remove_user(victim2, admin_id) == auth::admin_error::none);
	CHECK(db.remove_user(victim3, 0) == auth::admin_error::none);
	CHECK_FALSE(db.find_user("victim1").has_value());
	CHECK_FALSE(db.find_user("victim2").has_value());
	CHECK_FALSE(db.find_user("victim3").has_value());
}

TEST_CASE("only change_role and remove_user contend for another connection's write lock")
{
	// A real file: an in-memory database is private to its own connection,
	// so a second, independent connection could not see -- or lock -- the
	// same data. Same pattern as the uniqueness test above. temp_db_file
	// gives this a path unique to this process and guarantees cleanup even
	// if a REQUIRE below aborts the test case early.
	const temp_db_file db_file{unique_temp_db_path("ntr-test-user-db-immediate-lock")};
	const auto&        db_path = db_file.path();

	long long admin_id = 0;
	long long coach_id = 0;
	{
		auth::user_db seed{db_path.string()};
		admin_id = make_signed_up_user(seed, "root", "Root", auth::role::admin, "a-fine-passphrase");
		coach_id = make_signed_up_user(seed, "coach", "Coach", auth::role::coach, "another-passphrase");
	}

	// A second, independent connection that takes and holds SQLite's write
	// (RESERVED) lock without committing, and never releases it for the
	// rest of this test -- standing in for one manager's session stuck
	// mid-transaction. flush() (not commit()) issues the UPDATE now and
	// leaves the transaction open, holding the lock.
	Wt::Dbo::Session holder;
	holder.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
	holder.mapClass<user_record>("auth_user");

	Wt::Dbo::Transaction t_holder{holder};
	auto                 row = holder.find<user_record>().where("id = ?").bind(coach_id).resultValue();
	REQUIRE(row);
	row.modify()->display_name = "Coach Holding The Lock";
	holder.flush();

	auth::user_db db{db_path.string()};

	// This is a scope check, not a proof of statement ordering: it shows a
	// plain read is unaffected by another connection's uncommitted write,
	// and that the two guarded write paths do contend for that same lock
	// rather than silently reading or writing past it. It does NOT, by
	// itself, distinguish "took the lock before the read" from "took it
	// only at the final write" -- both would eventually block against a
	// lock that is held for the whole test, so elapsed time cannot tell
	// them apart even in principle. ("concurrent demotions of the last two
	// managers cannot both succeed", below, is what actually establishes
	// ordering: it races two real transactions against each other instead
	// of holding one open forever, so which one reads what depends on which
	// one locked first.) Nothing here asserts a duration for exactly that
	// reason -- what's asserted is the outcome (a value or a thrown
	// exception), never how long it took to arrive, so this cannot flake
	// under ordinary machine load in either direction.

	// A plain read needs only a SHARED lock, which coexists with another
	// connection's RESERVED lock -- manager_count() is untouched by this
	// fix and must succeed even while the holder's write is pending.
	CHECK(db.manager_count() == 2);

	// change_role's transaction opens with BEGIN IMMEDIATE, which requests
	// the same RESERVED lock the holder above already has and never
	// releases. Only one connection may hold RESERVED at a time, so this
	// call blocks for the connection's busy timeout (a fixed 1 second, set
	// in Sqlite3::init(), not measured by this test) and then fails closed
	// with a thrown exception -- it does not silently read past the
	// holder's uncommitted write.
	CHECK_THROWS(db.change_role(admin_id, auth::role::mentor, admin_id));

	t_holder.rollback();
}

TEST_CASE("concurrent demotions of the last two managers cannot both succeed")
{
	// The race the fix closes: northtown_app holds one connection per
	// session, so two managers acting at the same instant are two separate
	// SQLite connections against the same file -- not reproducible with
	// :memory:, which is private to a single connection. temp_db_file
	// gives this a path unique to this process and guarantees cleanup even
	// if a REQUIRE below aborts the test case early.
	const temp_db_file db_file{unique_temp_db_path("ntr-test-user-db-concurrent-demote")};
	const auto&        db_path = db_file.path();

	long long admin_id = 0;
	long long coach_id = 0;
	{
		auth::user_db seed{db_path.string()};
		admin_id = make_signed_up_user(seed, "root", "Root", auth::role::admin, "a-fine-passphrase");
		coach_id = make_signed_up_user(seed, "coach", "Coach", auth::role::coach, "another-passphrase");
	}

	// Two independent user_db instances -- two independent connections --
	// exactly as two simultaneous admin sessions would be.
	auth::user_db db_a{db_path.string()};
	auth::user_db db_b{db_path.string()};

	change_role_outcome outcome_a;
	change_role_outcome outcome_b;

	// Both threads try, at the same moment, to demote the OTHER of the two
	// remaining managers to mentor. Without BEGIN IMMEDIATE, both could read
	// "one manager remains" before either committed and both could succeed,
	// leaving zero managers -- the exact lockout this guard exists to
	// prevent. With it, whichever transaction takes the write lock first
	// runs to completion before the other's read of manager_count_locked()
	// can even start.
	//
	// try_change_role() is what stands between a real SQLITE_BUSY under
	// load and taking this whole binary down: see its own comment. An
	// exception escaping a std::thread's entry function is std::terminate,
	// not a failed CHECK, and this test must never be the reason every
	// other case in this file gets reported as a catastrophic regression.
	std::thread ta{[&] { outcome_a = try_change_role(db_a, admin_id, auth::role::mentor, admin_id); }};
	std::thread tb{[&] { outcome_b = try_change_role(db_b, coach_id, auth::role::mentor, coach_id); }};
	ta.join();
	tb.join();

	INFO("a: threw=" << outcome_a.threw << " what=\"" << outcome_a.what
	                  << "\" result=" << static_cast<int>(outcome_a.result));
	INFO("b: threw=" << outcome_b.threw << " what=\"" << outcome_b.what
	                  << "\" result=" << static_cast<int>(outcome_b.result));

	const bool a_committed = !outcome_a.threw && outcome_a.result == auth::admin_error::none;
	const bool b_committed = !outcome_b.threw && outcome_b.result == auth::admin_error::none;

	// The invariant this test exists to prove, never relaxed regardless of
	// scheduling: at most one of the two demotions may actually take
	// effect. Two managers, one guard -- if both committed, the site would
	// be left with none.
	CHECK_FALSE((a_committed && b_committed));

	// On an unloaded machine the loser reads the winner's fully committed
	// result and is refused with last_manager, deterministically -- that is
	// what every run so far has shown (see the report for repeated-run
	// counts). Under enough system load, SQLite's busy handler can exceed
	// its 1-second budget waiting for the winner's RESERVED lock before the
	// winner even commits, and Wt::Dbo surfaces that as a thrown exception
	// (SQLITE_BUSY) rather than a clean last_manager. That is a liveness
	// limit of polling-based SQLite locking under load, not a correctness
	// failure of the guard: either way the loser's change never committed,
	// which is exactly what the invariant above already covers. Tolerating
	// a timeout here, instead of requiring last_manager specifically, keeps
	// a busy CI box from reporting a false regression while still failing
	// loudly the one way that actually matters: the loser silently
	// succeeding.
	if(a_committed)
	{
		CHECK((outcome_b.threw || outcome_b.result == auth::admin_error::last_manager));
	}
	else if(b_committed)
	{
		CHECK((outcome_a.threw || outcome_a.result == auth::admin_error::last_manager));
	}
	else
	{
		// Neither committed -- believed unreachable under SQLite's locking
		// model (whichever connection actually acquires the RESERVED lock
		// faces no further contention for it and should always finish), but
		// reported rather than silently accepted if it ever happens. It is
		// still not the lockout this test exists to catch: no change
		// committed at all, so manager_count() below reflects that.
		FAIL_CHECK("neither demotion committed under this run's scheduling");
	}

	// The invariant the guard exists to protect: never zero. Exactly one
	// manager account lost manage_users if either demotion committed;
	// neither did if the (believed-unreachable) branch above was taken.
	const std::size_t expected_managers = (a_committed || b_committed) ? 1 : 2;
	auth::user_db     verify{db_path.string()};
	CHECK(verify.manager_count() == expected_managers);
}

TEST_CASE("change_role can only grant capabilities the actor already holds")
{
	// This protects against an actor handing out authority they don't
	// themselves have -- change_role must refuse whenever the target role
	// would carry a capability bit the actor's own role lacks.
	//
	// With exactly one capability defined today (manage_users), there is no
	// pair in auth::all_roles where that rule actually bites: coach and
	// admin hold identical capability sets, and every other role holds
	// none. So this cannot be demonstrated refusing anything real yet --
	// that is expected, not a gap in this test. What makes it worth having
	// now is that the expected outcome below is computed from
	// capabilities_for(), the same source of truth capabilities_for() will
	// grow in sub-project 3: the day admin gains a capability coach lacks,
	// this test starts requiring a refusal for that pair with no edit here.
	for(const auto actor_role: auth::all_roles)
	{
		for(const auto target_role: auth::all_roles)
		{
			INFO("actor role: " << auth::role_label(actor_role) << ", target role: " << auth::role_label(target_role));

			auth::user_db db{":memory:"};

			// create_user(), not make_signed_up_user(): change_role never
			// looks at credentials, so there is no need to pay bcrypt's cost
			// (deliberately expensive, see dummy_password_hash()) 75 times
			// over for this loop.
			//
			// A permanent second manager, unrelated to the pair under test,
			// so the last-manager guard can never fire here -- the only
			// thing this loop is allowed to observe is the capability-grant
			// rule (and the pre-existing "actor must hold manage_users to
			// act at all" rule it sits beside).
			REQUIRE(db.create_user("keeper", "Keeper", auth::role::admin, 0).has_value());
			const auto actor  = db.create_user("actor", "Actor", actor_role, 0);
			const auto target = db.create_user("target", "Target", auth::role::student, 0);
			REQUIRE(actor.has_value());
			REQUIRE(target.has_value());
			const auto actor_id  = actor->user_id;
			const auto target_id = target->user_id;

			const auto actor_caps  = auth::capabilities_for(actor_role);
			const auto target_caps = auth::capabilities_for(target_role);

			// Acting at all still requires manage_users (the actor check
			// this task's earlier fix added); granting a role additionally
			// requires that its capabilities be no more than the actor's
			// own. Both conditions come from capabilities_for(), not from
			// naming either role.
			const bool actor_may_act  = auth::can(actor_caps, auth::capability::manage_users);
			const bool actor_may_grant = (target_caps & ~actor_caps) == 0;

			const auto result = db.change_role(target_id, target_role, actor_id);

			if(actor_may_act && actor_may_grant)
			{
				CHECK(result == auth::admin_error::none);
			}
			else
			{
				// Same code either way -- see change_role()'s comment on why
				// a distinct one would leak which check fired.
				CHECK(result == auth::admin_error::not_permitted);
			}
		}
	}
}
