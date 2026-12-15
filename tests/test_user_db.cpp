#include <catch2/catch_test_macros.hpp>

#include <Wt/Auth/HashFunction.h>
#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WDateTime.h>

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "auth/auth_event.hpp"
#include "auth/display_name_rules.hpp"
#include "auth/user.hpp"
#include "auth/user_db.hpp"
#include "admin/revocation.hpp"
#include "sign_in_fixture.hpp"
#include "temp_path.hpp"
#include "contact/contact_db.hpp"
#include "display/date_format.hpp"

TEST_CASE("a fresh database has no users")
{
	auth::user_db db{":memory:"};
	CHECK(db.user_count() == 0);
	CHECK(db.manager_count() == 0);
	CHECK(db.list_users(auth::actor::system()).empty());
	CHECK_FALSE(db.find_user("nobody").has_value());
}

TEST_CASE("creating a user stores its role and display name")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice Example", auth::role::coach, auth::actor::system());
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

	const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	// 32 random bytes, hex-encoded. The raw value is returned once and never
	// stored — only its SHA-256 hash goes to the database.
	CHECK(created->claim_token.size() == 64);
	CHECK(created->claim_token.find_first_not_of("0123456789abcdef") == std::string::npos);
}

TEST_CASE("two users get different claim tokens")
{
	auth::user_db db{":memory:"};

	const auto a = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	const auto b = db.create_user("bob", "Bob", auth::role::student, auth::actor::system());
	REQUIRE(a.has_value());
	REQUIRE(b.has_value());

	CHECK(a->claim_token != b->claim_token);
}

TEST_CASE("a duplicate username is refused")
{
	auth::user_db db{":memory:"};

	REQUIRE(db.create_user("alice", "Alice", auth::role::student, auth::actor::system()).has_value());

	const auto again = db.create_user("alice", "Alice Two", auth::role::admin, auth::actor::system());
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
		const auto result = db.create_user(bad, "Display", auth::role::student, auth::actor::system());
		INFO("username: " << bad);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error() == auth::create_error::invalid_username);
	}

	CHECK(db.user_count() == 0);
}

TEST_CASE("manager_count counts only roles holding manage_users")
{
	auth::user_db db{":memory:"};

	db.create_user("student1", "S", auth::role::student, auth::actor::system());
	db.create_user("parent1", "P", auth::role::parent, auth::actor::system());
	db.create_user("mentor1", "M", auth::role::mentor, auth::actor::system());
	CHECK(db.manager_count() == 0);

	db.create_user("coach1", "C", auth::role::coach, auth::actor::system());
	CHECK(db.manager_count() == 1);

	db.create_user("admin1", "A", auth::role::admin, auth::actor::system());
	CHECK(db.manager_count() == 2);
}

TEST_CASE("list_users is ordered by username")
{
	auth::user_db db{":memory:"};

	db.create_user("carol", "C", auth::role::student, auth::actor::system());
	db.create_user("alice", "A", auth::role::student, auth::actor::system());
	db.create_user("bob", "B", auth::role::student, auth::actor::system());

	const auto users = db.list_users(auth::actor::system());
	REQUIRE(users.size() == 3);
	CHECK(users[0].username == "alice");
	CHECK(users[1].username == "bob");
	CHECK(users[2].username == "carol");
}

TEST_CASE("list_users_with_capability filters by capability, gated on the actor holding it too")
{
	auth::user_db db{":memory:"};

	const auto coach = db.create_user("coach", "Coach", auth::role::coach, auth::actor::system());
	REQUIRE(coach.has_value());
	db.create_user("dave", "Dave", auth::role::parent, auth::actor::user(coach->user_id));
	const auto carol = db.create_user("carol", "Carol", auth::role::student, auth::actor::user(coach->user_id));
	REQUIRE(carol.has_value());
	db.create_user("alice", "Alice", auth::role::mentor, auth::actor::user(coach->user_id));

	// carol (a student) holds no manage_users, so list_users(auth::actor::user(carol.id)) comes
	// back empty — this is the whole reason the task board's assignee
	// picker cannot use list_users() to find its own teammates. But she DOES
	// hold use_task_board herself, so she may enumerate ITS holders.
	const auto board_eligible =
	  db.list_users_with_capability(auth::actor::user(carol->user_id), auth::capability::use_task_board);
	REQUIRE(board_eligible.size() == 3);              // coach, carol, alice; not dave (parent)
	CHECK(board_eligible[0].display_name == "Alice"); // ordered by username
	CHECK(board_eligible[1].display_name == "Carol");
	CHECK(board_eligible[2].display_name == "Coach");

	// The returned entries carry only what a picker needs to show a name —
	// this line is really a compile-time check: capability_holder has no
	// `username` or `has_password` field to read, unlike user_entry, so
	// there is no login-name or unclaimed-account leak to accidentally
	// render.
	for(const auto& member: board_eligible)
	{
		CHECK(member.id != 0);
	}

	// carol does NOT hold manage_users, so asking for ITS holders comes back
	// empty even though a real one (coach) exists to find — the emptiness
	// is the actor gate, not an absence of matching accounts.
	CHECK(db.list_users_with_capability(auth::actor::user(carol->user_id), auth::capability::manage_users).empty());
}

TEST_CASE("list_users_with_capability's actor gate is re-read at call time, not cached")
{
	// Mirrors "only a manager may list the roster"'s own reasoning: a live
	// Wt session's capability set is filled once at sign-in
	// (session_data::capabilities) and never refreshes, so THIS function —
	// re-reading the actor's row on every call — is what actually catches a
	// demoted or removed account whose session is still open.
	auth::user_db db{":memory:"};

	const auto admin = db.create_user("admin", "Admin", auth::role::admin, auth::actor::system());
	REQUIRE(admin.has_value());
	const auto coach = db.create_user("coach", "Coach", auth::role::coach, auth::actor::user(admin->user_id));
	REQUIRE(coach.has_value());

	// While still a coach, manage_tasks holders are visible.
	CHECK_FALSE(
	  db.list_users_with_capability(auth::actor::user(coach->user_id), auth::capability::manage_tasks).empty());

	// Demoted to student: manage_tasks is gone from their own row, so the
	// SAME id can no longer enumerate manage_tasks holders, even though the
	// admin (a real one) still exists to find.
	REQUIRE(db.change_role(coach->user_id, auth::role::student, auth::actor::user(admin->user_id)) ==
	        auth::admin_error::none);
	CHECK(db.list_users_with_capability(auth::actor::user(coach->user_id), auth::capability::manage_tasks).empty());
	// use_task_board survives the demotion — a student holds it too.
	CHECK_FALSE(
	  db.list_users_with_capability(auth::actor::user(coach->user_id), auth::capability::use_task_board).empty());

	// Removed outright: the row is gone but a live session still holds the id.
	const auto mentor = db.create_user("mentor", "Mentor", auth::role::mentor, auth::actor::user(admin->user_id));
	REQUIRE(mentor.has_value());
	REQUIRE(db.remove_user(mentor->user_id, auth::actor::user(admin->user_id)) == auth::admin_error::none);
	CHECK(
	  db.list_users_with_capability(auth::actor::user(mentor->user_id), auth::capability::use_task_board).empty());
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
		REQUIRE(db.create_user("alice", "Alice", auth::role::student, auth::actor::system()).has_value());
	}

	// A second session, independent of the one above, so create_user's
	// application-level "is this username taken" check is never consulted —
	// only the schema itself stands in the way.
	Wt::Dbo::Session session;
	session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
	session.mapClass<user_record>("auth_user");

	Wt::Dbo::Transaction t{session};
	auto                 dup = std::make_unique<user_record>();
	dup->username            = "alice";
	dup->display_name        = "Alice Two";
	dup->password_hash       = "";
	dup->role_name           = "admin";
	dup->created_at          = Wt::WDateTime::currentDateTime();
	session.add(std::move(dup));

	CHECK_THROWS_AS(session.flush(), Wt::Dbo::Exception);

	std::filesystem::remove(db_path);
}

TEST_CASE("two members who choose the same password get different salts and hashes")
{
	// Until auth::hash_password, a claim hashed under an empty salt, which Wt
	// pads to the same value every time: identical passwords stored
	// identical hashes. Read back through a second session, because user_db
	// never hands a hash out.
	const auto db_path =
	  std::filesystem::temp_directory_path() / ("ntr-test-user-db-salt-" + std::to_string(::getpid()) + ".sqlite3");
	std::filesystem::remove(db_path);
	{
		auth::user_db db{db_path.string()};
		for(const auto* name: {"alice", "bob"})
		{
			const auto created = db.create_user(name, name, auth::role::student, auth::actor::system());
			REQUIRE(created.has_value());
			REQUIRE(db.redeem_claim(created->claim_token, "the-same-passphrase").error == auth::claim_error::none);
		}
		auth::session_data alice_session;
		CHECK(db.authenticate("alice", "the-same-passphrase", alice_session));
		auth::session_data bob_session;
		CHECK(db.authenticate("bob", "the-same-passphrase", bob_session));
	}

	Wt::Dbo::Session session;
	session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
	session.mapClass<user_record>("auth_user");
	std::vector<std::string> hashes;
	{
		Wt::Dbo::Transaction t{session};
		for(const auto& user: session.find<user_record>().orderBy("username").resultList())
		{
			hashes.push_back(user->password_hash);
		}
	}
	REQUIRE(hashes.size() == 2);
	REQUIRE(hashes[0].size() == 60);
	REQUIRE(hashes[1].size() == 60);
	CHECK(hashes[0].substr(7, 22) != hashes[1].substr(7, 22));
	CHECK(hashes[0] != hashes[1]);
	CHECK(hashes[0].substr(7, 22) != "OSD/OSD/OSD/OSD/OSD/OO");

	std::filesystem::remove(db_path);
}

TEST_CASE("has_usable_credential is false before claim and true after")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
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

	const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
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

	const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	REQUIRE(db.redeem_claim(created->claim_token, "a-fine-passphrase").error == auth::claim_error::none);

	const auto again = db.redeem_claim(created->claim_token, "another-passphrase");
	CHECK(again.error == auth::claim_error::invalid_token);
}

TEST_CASE("opening a claim link without finishing does not consume it")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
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

	const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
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

	const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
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

	const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	// This is the password-reset path: a coach mints a new link. The old one
	// must stop working, or a leaked first link would outlive the reset.
	const auto reminted = db.mint_claim_token(created->user_id, auth::actor::system());
	REQUIRE(reminted.has_value());
	CHECK(*reminted != created->claim_token);

	CHECK_FALSE(db.claim_token_user(created->claim_token).has_value());
	CHECK(db.claim_token_user(*reminted) == created->user_id);
}

TEST_CASE("minting a claim token for a missing user fails")
{
	auth::user_db db{":memory:"};
	const auto    missing = db.mint_claim_token(4242, auth::actor::system());
	REQUIRE_FALSE(missing.has_value());
	CHECK(missing.error() == auth::admin_error::not_found);
}

namespace
{
	// Create a user and finish their claim, so they can actually sign in.
	long long make_signed_up_user(auth::user_db& db, const std::string& username, const std::string& display_name,
	                              auth::role user_role, const std::string& password)
	{
		const auto created = db.create_user(username, display_name, user_role, auth::actor::system());
		REQUIRE(created.has_value());
		REQUIRE(db.redeem_claim(created->claim_token, password).error == auth::claim_error::none);
		return created->user_id;
	}

	// A user row, without redeeming the claim. change_role() never inspects
	// credentials, so the concurrency tests below have no reason to pay
	// redeem_claim()'s deliberately expensive bcrypt hash -- which matters
	// once a test seeds a fresh database on every iteration of a loop.
	long long make_user(auth::user_db& db, const std::string& username, auth::role user_role)
	{
		const auto created = db.create_user(username, username, user_role, auth::actor::system());
		REQUIRE(created.has_value());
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
	change_role_outcome try_change_role(auth::user_db& db, long long user_id, auth::role new_role,
	                                    long long actor_id)
	{
		change_role_outcome outcome;
		try
		{
			outcome.result = db.change_role(user_id, new_role, auth::actor::user(actor_id));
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

	// What one pass of the two-thread demotion race produced.
	struct race_result
	{
		change_role_outcome a;
		change_role_outcome b;
		std::size_t         managers_left{0};
	};

	// Seeds a fresh two-manager database at db_path and races two demotions
	// against it from two independent connections, one per thread -- exactly
	// as two simultaneous admin sessions would be, since northtown_app holds
	// one connection per session. Returns both outcomes plus the manager
	// count the database was actually left in.
	race_result run_demotion_race(const std::filesystem::path& db_path)
	{
		std::filesystem::remove(db_path);

		long long admin_id = 0;
		long long coach_id = 0;
		{
			auth::user_db seed{db_path.string()};
			admin_id = make_user(seed, "root", auth::role::admin);
			coach_id = make_user(seed, "coach", auth::role::coach);
		}

		auth::user_db db_a{db_path.string()};
		auth::user_db db_b{db_path.string()};

		race_result result;

		// Both threads try, at the same moment, to demote the OTHER of the
		// two remaining managers to mentor. Without the guard taking the
		// write lock first, both could read "one manager remains" before
		// either committed and both could succeed, leaving zero -- the exact
		// lockout this guard exists to prevent.
		//
		// try_change_role() is what stands between a real SQLITE_BUSY under
		// load and taking this whole binary down: see its own comment. An
		// exception escaping a std::thread's entry function is
		// std::terminate, not a failed CHECK, and this test must never be the
		// reason every other case in this file gets reported as a
		// catastrophic regression.
		std::thread ta{[&] { result.a = try_change_role(db_a, admin_id, auth::role::mentor, admin_id); }};
		std::thread tb{[&] { result.b = try_change_role(db_b, coach_id, auth::role::mentor, coach_id); }};
		ta.join();
		tb.join();

		auth::user_db verify{db_path.string()};
		result.managers_left = verify.manager_count();
		return result;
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

TEST_CASE("display preferences default to browser and 12-hour, and round-trip")
{
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
	CHECK(session.prefs.order == display::order_setting::browser);
	CHECK_FALSE(session.prefs.clock_24h);

	REQUIRE(
	  db.set_display_prefs(id, auth::display_prefs{.order = display::order_setting::day_first, .clock_24h = true}));

	// A fresh sign-in reads them back from the account, not from the session.
	auth::session_data out;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", out));
	CHECK(out.prefs.order == display::order_setting::day_first);
	CHECK(out.prefs.clock_24h);

	// And back to the defaults.
	REQUIRE(db.set_display_prefs(id, auth::display_prefs{}));
	auth::session_data again;
	REQUIRE(sign_in_for_test(db, id, again));
	CHECK(again.prefs.order == display::order_setting::browser);
	CHECK_FALSE(again.prefs.clock_24h);

	// An unknown account is refused rather than created.
	CHECK_FALSE(db.set_display_prefs(id + 1000, auth::display_prefs{}));
}

TEST_CASE("an unknown stored date order reads as the browser's")
{
	const auto path =
	  std::filesystem::temp_directory_path() / ("user-db-prefs-" + std::to_string(::getpid()) + ".sqlite3");
	std::filesystem::remove(path);
	long long id = 0;
	{
		auth::user_db db{path.string()};
		id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");
	}
	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{raw};
		raw.execute("update auth_user set date_order = 'sideways', clock_24h = 7 where id = " + std::to_string(id));
		t.commit();
	}
	{
		auth::user_db      db{path.string()};
		auth::session_data out;
		REQUIRE(sign_in_for_test(db, id, out));
		CHECK(out.prefs.order == display::order_setting::browser);
		// Anything but 1 is the default 12-hour clock.
		CHECK_FALSE(out.prefs.clock_24h);
	}
	std::filesystem::remove(path);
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
	const auto created = db.create_user("alice", "Alice", auth::role::admin, auth::actor::system());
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

TEST_CASE("pay_authentication_cost takes comparable time to a failed authenticate() call")
{
	// The timing oracle this guards against: a caller that must reject an
	// attempt for a reason unrelated to the password (the sign-in widget's
	// rate limiter) but returns early anyway makes that rejection answer in
	// microseconds while every other failure pays bcrypt's cost — and that
	// gap tells an attacker exactly when the limiter's window reopens.
	// pay_authentication_cost() exists so that caller can pay the same cost
	// without ever establishing a session. Same loose bound and same
	// reasoning as the test above: the gap an early return would leave is
	// orders of magnitude, so 50% is nowhere near the noise.
	auth::user_db db{":memory:"};
	make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	auth::session_data session;

	const auto start_authenticate = std::chrono::steady_clock::now();
	db.authenticate("alice", "wrong-password-here", session);
	const auto authenticate_elapsed = std::chrono::steady_clock::now() - start_authenticate;

	const auto start_paid = std::chrono::steady_clock::now();
	db.pay_authentication_cost("alice", "wrong-password-here");
	const auto paid_elapsed = std::chrono::steady_clock::now() - start_paid;

	CHECK(paid_elapsed * 2 >= authenticate_elapsed);
}

TEST_CASE("sign_in_for_test fills a session without checking a password")
{
	// The path a restored cookie takes: the token was already verified, so
	// there is no password to check.
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(sign_in_for_test(db, id, session));
	CHECK(session.logged_in);
	CHECK(session.username == "alice");
	CHECK(session.user_role == auth::role::mentor);
	CHECK_FALSE(auth::can(session.capabilities, auth::capability::manage_users));
}

TEST_CASE("sign_in_for_test fails for a user that no longer exists")
{
	auth::user_db db{":memory:"};

	auth::session_data session;
	CHECK_FALSE(sign_in_for_test(db, 4242, session));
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
		auto                 row = session.find<user_record>().where("id = ?").bind(id).resultValue();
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

TEST_CASE("read_only_session_lookup verifies a real token without running schema setup", "[read_only]")
{
	// A real file, not :memory: -- the read-only constructor deliberately
	// never runs db::migrator::run or the CREATE UNIQUE INDEX, so this
	// proves it against tables an EARLIER, ordinary user_db already
	// created on this same file, exactly the sequence attachment_resource
	// relies on in production (some session's own user_db has always
	// already migrated auth by the time a request could carry a
	// plausible cookie at all -- see user_db.hpp's comment on
	// read_only_session_lookup_t for the full argument).
	const auto db_path = std::filesystem::temp_directory_path() / "ntr-test-user-db-readonly.sqlite3";
	std::filesystem::remove(db_path);

	long long   id{0};
	std::string raw;
	{
		auth::user_db setup{db_path.string()};
		id  = make_signed_up_user(setup, "alice", "Alice", auth::role::admin, "a-fine-passphrase");
		raw = setup.create_session_token(id);
	}

	{
		auth::user_db reader{db_path.string(), auth::read_only_session_lookup};

		auth::session_data session;
		REQUIRE(reader.verify_session_token(raw, session));
		CHECK(session.logged_in);
		CHECK(session.user_id == id);
		CHECK(session.username == "alice");
		CHECK(auth::can(session.capabilities, auth::capability::manage_users));

		// An unknown token is refused exactly like the ordinary
		// constructor's -- not a different, throwing code path.
		auth::session_data refused;
		CHECK_FALSE(reader.verify_session_token(std::string(64, 'b'), refused));
		CHECK_FALSE(refused.logged_in);
	}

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

	const auto         raw = db.create_session_token(id);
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

	const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	const auto expired = db.mint_claim_token(created->user_id, auth::actor::system(), -1);
	REQUIRE(expired.has_value());

	CHECK_FALSE(db.claim_token_user(*expired).has_value());
	CHECK(db.redeem_claim(*expired, "a-fine-passphrase").error == auth::claim_error::invalid_token);
}

TEST_CASE("changing a role changes what the next session can do")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    id       = make_signed_up_user(db, "alice", "Alice", auth::role::student, "another-passphrase");

	CHECK(db.change_role(id, auth::role::coach, auth::actor::user(admin_id)) == auth::admin_error::none);

	auth::session_data session;
	REQUIRE(sign_in_for_test(db, id, session));
	CHECK(session.user_role == auth::role::coach);
	CHECK(auth::can(session.capabilities, auth::capability::manage_users));
}

TEST_CASE("changing the role of a missing user fails")
{
	auth::user_db db{":memory:"};
	CHECK(db.change_role(4242, auth::role::coach, auth::actor::system()) == auth::admin_error::not_found);
}

TEST_CASE("the last manage_users holder cannot be demoted")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");

	// Demoting the only account that can administer accounts leaves the site
	// with no way back in short of database surgery.
	CHECK(db.change_role(admin_id, auth::role::mentor, auth::actor::user(admin_id)) ==
	      auth::admin_error::last_manager);
	CHECK(db.find_user("root")->user_role == auth::role::admin);

	// With a second manager present it is allowed.
	const auto coach_id = make_signed_up_user(db, "coach", "Coach", auth::role::coach, "another-passphrase");
	CHECK(db.manager_count() == 2);
	CHECK(db.change_role(admin_id, auth::role::mentor, auth::actor::user(coach_id)) == auth::admin_error::none);
	CHECK(db.manager_count() == 1);
}

TEST_CASE("promoting the last manager to another managing role is allowed")
{
	// The guard is about the COUNT of managers, not about the identity of the
	// role. Coach -> admin keeps one manager and must not be refused.
	auth::user_db db{":memory:"};
	const auto    coach_id = make_signed_up_user(db, "coach", "Coach", auth::role::coach, "a-fine-passphrase");

	CHECK(db.change_role(coach_id, auth::role::admin, auth::actor::user(coach_id)) == auth::admin_error::none);
	CHECK(db.find_user("coach")->user_role == auth::role::admin);
}

TEST_CASE("removing a user removes their tokens too")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    id       = make_signed_up_user(db, "alice", "Alice", auth::role::mentor, "another-passphrase");

	const auto session_raw = db.create_session_token(id);
	REQUIRE(db.mint_claim_token(id, auth::actor::user(admin_id)).has_value());
	// A verification token too, mirroring the two above: remove_user's third
	// purge loop is what this pins. Ids are AUTOINCREMENT, so no future
	// account could ever be bound to a leftover row -- but the row itself
	// would keep this address forever, which is exactly what "nothing of
	// the person remains" rules out.
	REQUIRE(db.set_email(id, "alice@example.org", auth::actor::user(id)) == auth::email_error::none);
	const auto verification_raw = db.mint_verification_token(id, auth::actor::user(id), "alice@example.org");
	REQUIRE(verification_raw.has_value());
	REQUIRE(db.session_token_count() == 1);
	REQUIRE(db.claim_token_count() == 1);
	REQUIRE(db.verification_token_count() == 1);

	CHECK(db.remove_user(id, auth::actor::user(admin_id)) == auth::admin_error::none);

	CHECK_FALSE(db.find_user("alice").has_value());
	CHECK(db.session_token_count() == 0);
	CHECK(db.claim_token_count() == 0);
	CHECK(db.verification_token_count() == 0);

	// Their live session dies with them.
	auth::session_data session;
	CHECK_FALSE(db.verify_session_token(session_raw, session));

	// And the link, if it somehow survived, could not have verified anyone:
	// the account row it pointed to is gone.
	CHECK_FALSE(db.redeem_verification(*verification_raw));
}

TEST_CASE("redeeming a claim link ends that account's existing sessions")
{
	// Self-service reset is the remedy offered to a member whose account is
	// compromised. Without this, it does not remedy: the attacker's cookie
	// keeps full access for the rest of session_lifetime_days, silently.
	// The purge is unconditional, so the coach-minted provisioning path
	// takes it too -- redeeming ANY claim link ends that account's sessions.
	auth::user_db db{":memory:"};
	const auto    id  = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");
	const auto    bob = make_signed_up_user(db, "bob", "Bob", auth::role::student, "another-passphrase");

	const auto laptop = db.create_session_token(id);
	const auto phone  = db.create_session_token(id);
	const auto theirs = db.create_session_token(bob);

	const auto token = db.mint_claim_token(id, auth::actor::system());
	REQUIRE(token.has_value());
	REQUIRE(db.redeem_claim(*token, "a-brand-new-passphrase").error == auth::claim_error::none);

	auth::session_data session;
	CHECK_FALSE(db.verify_session_token(laptop, session));
	CHECK_FALSE(db.verify_session_token(phone, session));

	// This account's, and nobody else's.
	CHECK(db.verify_session_token(theirs, session));
}

TEST_CASE("a refused redeem leaves the account's sessions alone")
{
	// The other half of the guarantee above, and the more important half:
	// if a failed redeem purged sessions, anybody who can POST a guess at a
	// token could sign a named member out at will, over and over.
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	const auto laptop = db.create_session_token(id);

	// A token that never existed.
	CHECK(db.redeem_claim(std::string(64, 'a'), "a-fine-passphrase").error == auth::claim_error::invalid_token);

	// A real token for this very account, expired.
	const auto expired = db.mint_claim_token(id, auth::actor::system(), -1);
	REQUIRE(expired.has_value());
	CHECK(db.redeem_claim(*expired, "a-fine-passphrase").error == auth::claim_error::invalid_token);

	// A live token, refused on the password: the token survives this, so the
	// session must too, or a rejected first attempt would sign the member out
	// mid-reset.
	const auto live = db.mint_claim_token(id, auth::actor::system());
	REQUIRE(live.has_value());
	CHECK(db.redeem_claim(*live, "short").error == auth::claim_error::weak_password);

	auth::session_data session;
	CHECK(db.verify_session_token(laptop, session));
}

TEST_CASE("removal keeps the audit trail but not the name")
{
	// This test carries the branch's headline privacy guarantee, so what it
	// scans matters. It used to assert only that the name did not appear in
	// auth_event_entry::event_type -- a field that only ever holds one of a
	// handful of hardcoded literals, none of which is derived from any input.
	// It could not have failed. It would have gone on passing while a
	// name-bearing column was added right beside it, which is exactly the
	// change it exists to catch.
	//
	// So it scans the auth_event TABLE, every column of it, discovered from
	// the schema rather than listed here: a new column is in scope the moment
	// it exists. That needs a real file and a second connection -- :memory:
	// is private to the connection that opened it, and user_db exposes no way
	// to read columns it does not model.
	const auto db_path = unique_temp_db_path("ntr-test-audit-privacy");
	std::filesystem::remove(db_path);

	long long id       = 0;
	long long admin_id = 0;
	{
		auth::user_db db{db_path.string()};
		admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
		id       = make_signed_up_user(db, "alice", "Alice Example", auth::role::student, "another-passphrase");

		// Every act this account can be the subject of, so the scan below has
		// something of each kind to look at rather than a single row.
		REQUIRE(db.mint_claim_token(id, auth::actor::user(admin_id)).has_value());
		REQUIRE(db.change_role(id, auth::role::mentor, auth::actor::user(admin_id)) == auth::admin_error::none);
		REQUIRE(db.remove_user(id, auth::actor::user(admin_id)) == auth::admin_error::none);

		// The history of what was done survives and still names the actor by id.
		const auto events = db.events_for(id);
		REQUIRE(events.size() >= 4);
		CHECK(events.back().event_type == "deleted");
		CHECK(events.back().actor_id == admin_id);
		CHECK_FALSE(db.find_user_by_id(id).has_value());
	}

	Wt::Dbo::Session session;
	session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
	Wt::Dbo::Transaction t{session};

	// Column names from the schema itself. Listing them here would reproduce
	// the original defect one level up: the test would keep passing over a
	// column it had never been told about.
	std::vector<std::string> columns;
	for(const auto& name:
	    session.query<std::string>("select name from pragma_table_info('auth_event')").resultList())
	{
		columns.push_back(name);
	}
	REQUIRE(columns.size() >= 4);

	// Both the display name and the username: a takedown that left either
	// behind would not be a takedown. This is the account-side half of the
	// guarantee the media manifest already makes for staff and alumni.
	for(const auto& column: columns)
	{
		for(const auto* const needle: {"Alice", "alice", "Alice Example"})
		{
			INFO("column: " << column << ", needle: " << needle);
			const int hits =
			  session.query<int>("select count(*) from auth_event where cast(\"" + column + "\" as text) like ?")
			    .bind(std::string{"%"} + needle + "%")
			    .resultValue();
			CHECK(hits == 0);
		}
	}

	t.commit();
	std::filesystem::remove(db_path);
}

TEST_CASE("a user cannot remove their own account")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    id       = make_signed_up_user(db, "alice", "Alice", auth::role::student, "another-passphrase");

	// Removal is always someone else's act. That prevents an admin locking
	// the site out, and it makes the path identical to the one a member
	// already uses to ask for their photo or alumni entry to be removed.
	CHECK(db.remove_user(id, auth::actor::user(id)) == auth::admin_error::self_removal);
	CHECK(db.find_user("alice").has_value());

	CHECK(db.remove_user(admin_id, auth::actor::user(admin_id)) == auth::admin_error::self_removal);
	CHECK(db.find_user("root").has_value());
}

TEST_CASE("the last manage_users holder cannot be removed")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    coach_id = make_signed_up_user(db, "coach", "Coach", auth::role::coach, "another-passphrase");

	CHECK(db.remove_user(admin_id, auth::actor::user(coach_id)) == auth::admin_error::none);
	CHECK(db.manager_count() == 1);

	// Now `coach` is the only one left. Any real account permitted to act
	// here (see "only a manager may act", below) itself holds manage_users
	// and is not the target, so it would remain behind as a manager --
	// remove_user can never actually reach zero through a real actor once
	// actor_is_permitted_locked is in force. Only actor::system()
	// (--create-admin's, uncounted because it is not a row) can
	// still reach this guard for removal.
	CHECK(db.remove_user(coach_id, auth::actor::system()) == auth::admin_error::last_manager);
	CHECK(db.find_user("coach").has_value());

	// A student trying the same removal is refused for a different reason
	// first: they are never a permitted actor at all, last manager or not.
	const auto other_id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "third-passphrase");
	CHECK(db.remove_user(coach_id, auth::actor::user(other_id)) == auth::admin_error::not_permitted);
	CHECK(db.find_user("coach").has_value());
}

TEST_CASE("removing a missing user fails")
{
	auth::user_db db{":memory:"};
	CHECK(db.remove_user(4242, auth::actor::user(1)) == auth::admin_error::not_found);
}

TEST_CASE("the audit trail records creation, claim and role change in order")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");

	const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::user(admin_id));
	REQUIRE(created.has_value());
	REQUIRE(db.redeem_claim(created->claim_token, "another-passphrase").error == auth::claim_error::none);
	REQUIRE(db.change_role(created->user_id, auth::role::mentor, auth::actor::user(admin_id)) ==
	        auth::admin_error::none);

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
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    student_id =
	  make_signed_up_user(db, "student1", "Student", auth::role::student, "another-passphrase");
	const auto mentor_id = make_signed_up_user(db, "mentor1", "Mentor", auth::role::mentor, "third-passphrase");
	const auto coach_id  = make_signed_up_user(db, "coach1", "Coach", auth::role::coach, "fourth-passphrase");
	const auto target_id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "fifth-passphrase");

	// actor_id only fed the audit row before this fix -- neither a student
	// nor a mentor holds manage_users, so neither may act, no matter what
	// they are trying to do.
	CHECK(db.change_role(target_id, auth::role::coach, auth::actor::user(student_id)) ==
	      auth::admin_error::not_permitted);
	CHECK(db.change_role(target_id, auth::role::coach, auth::actor::user(mentor_id)) ==
	      auth::admin_error::not_permitted);
	CHECK(db.find_user("alice")->user_role == auth::role::student);

	// A coach and an admin both hold manage_users, so both may.
	CHECK(db.change_role(target_id, auth::role::coach, auth::actor::user(coach_id)) == auth::admin_error::none);
	CHECK(db.find_user("alice")->user_role == auth::role::coach);
	CHECK(db.change_role(target_id, auth::role::student, auth::actor::user(admin_id)) == auth::admin_error::none);
	CHECK(db.find_user("alice")->user_role == auth::role::student);

	// And the system -- actor::system(), which create_user and
	// --create-admin already use -- always may, with no user row behind it.
	CHECK(db.change_role(target_id, auth::role::mentor, auth::actor::system()) == auth::admin_error::none);
	CHECK(db.find_user("alice")->user_role == auth::role::mentor);
}

TEST_CASE("only a manager may remove an account")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    student_id =
	  make_signed_up_user(db, "student1", "Student", auth::role::student, "another-passphrase");
	const auto mentor_id = make_signed_up_user(db, "mentor1", "Mentor", auth::role::mentor, "third-passphrase");
	const auto coach_id  = make_signed_up_user(db, "coach1", "Coach", auth::role::coach, "fourth-passphrase");
	const auto victim1   = make_signed_up_user(db, "victim1", "Victim One", auth::role::student, "fifth-passphrase");
	const auto victim2   = make_signed_up_user(db, "victim2", "Victim Two", auth::role::student, "sixth-passphrase");
	const auto victim3 =
	  make_signed_up_user(db, "victim3", "Victim Three", auth::role::student, "seventh-passphrase");

	CHECK(db.remove_user(victim1, auth::actor::user(student_id)) == auth::admin_error::not_permitted);
	CHECK(db.remove_user(victim1, auth::actor::user(mentor_id)) == auth::admin_error::not_permitted);
	CHECK(db.find_user("victim1").has_value());

	// A coach, an admin, and the system all may.
	CHECK(db.remove_user(victim1, auth::actor::user(coach_id)) == auth::admin_error::none);
	CHECK(db.remove_user(victim2, auth::actor::user(admin_id)) == auth::admin_error::none);
	CHECK(db.remove_user(victim3, auth::actor::system()) == auth::admin_error::none);
	CHECK_FALSE(db.find_user("victim1").has_value());
	CHECK_FALSE(db.find_user("victim2").has_value());
	CHECK_FALSE(db.find_user("victim3").has_value());
}

TEST_CASE("only a manager may create an account")
{
	// The third sibling of the two cases above, and the one that was
	// missing. It is not a symmetry argument: create_user was the single
	// remaining administrative call that took actor_id and used it only to
	// label the audit row. A session whose authority is revoked mid-life
	// keeps a stale capability set (northtown_app derives it once, at
	// construction, and never refreshes it), so its rendered admin panel
	// still offered a create form after delete and role-change had started
	// refusing -- and a new admin account plus the claim link printed on the
	// creator's own screen is a complete way back in.
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    student_id =
	  make_signed_up_user(db, "student1", "Student", auth::role::student, "another-passphrase");
	const auto mentor_id = make_signed_up_user(db, "mentor1", "Mentor", auth::role::mentor, "third-passphrase");
	const auto coach_id  = make_signed_up_user(db, "coach1", "Coach", auth::role::coach, "fourth-passphrase");

	// Neither a student nor a mentor holds manage_users, so neither may
	// create an account -- least of all the privileged one.
	const auto by_student = db.create_user("newbie1", "Newbie", auth::role::admin, auth::actor::user(student_id));
	REQUIRE_FALSE(by_student.has_value());
	CHECK(by_student.error() == auth::create_error::not_permitted);

	const auto by_mentor = db.create_user("newbie2", "Newbie", auth::role::student, auth::actor::user(mentor_id));
	REQUIRE_FALSE(by_mentor.has_value());
	CHECK(by_mentor.error() == auth::create_error::not_permitted);

	// And nothing was written: no row, and no audit event either.
	CHECK_FALSE(db.find_user("newbie1").has_value());
	CHECK_FALSE(db.find_user("newbie2").has_value());
	CHECK(db.user_count() == 4);

	// An actor who has been removed outright is the live version of the same
	// bug: their Wt session outlives their row.
	REQUIRE(db.remove_user(coach_id, auth::actor::user(admin_id)) == auth::admin_error::none);
	const auto by_ghost = db.create_user("newbie3", "Newbie", auth::role::admin, auth::actor::user(coach_id));
	REQUIRE_FALSE(by_ghost.has_value());
	CHECK(by_ghost.error() == auth::create_error::not_permitted);
	CHECK_FALSE(db.find_user("newbie3").has_value());

	// A manager may, and so may the system -- actor::system(), which
	// --create-admin uses, with no user row behind it.
	CHECK(db.create_user("newbie4", "Newbie Four", auth::role::student, auth::actor::user(admin_id)).has_value());
	CHECK(db.create_user("newbie5", "Newbie Five", auth::role::admin, auth::actor::system()).has_value());
}

TEST_CASE("create_user refuses before it reveals whether a username is taken")
{
	// Ordering, not merely presence: if the username lookup ran first, an
	// actor with no authority could still use create_user as an oracle for
	// which usernames exist. Both calls below must answer the same way.
	auth::user_db db{":memory:"};
	const auto student_id = make_signed_up_user(db, "student1", "Student", auth::role::student, "a-fine-passphrase");

	const auto taken = db.create_user("student1", "Clash", auth::role::student, auth::actor::user(student_id));
	REQUIRE_FALSE(taken.has_value());
	CHECK(taken.error() == auth::create_error::not_permitted);

	const auto free_name =
	  db.create_user("nobody-has-this", "Free", auth::role::student, auth::actor::user(student_id));
	REQUIRE_FALSE(free_name.has_value());
	CHECK(free_name.error() == auth::create_error::not_permitted);
}

TEST_CASE("create_user can only grant capabilities the actor already holds")
{
	// The sibling of "change_role can only grant capabilities the actor
	// already holds", written the same way and for the same reason: the
	// expected outcome is computed from capabilities_for(), never from
	// naming a role. With one capability defined today there is no pair in
	// all_roles where the ceiling actually bites -- coach and admin hold
	// identical sets and every other role holds none -- so this
	// demonstrates no refusal yet. That is expected. The day a capability
	// makes coach and admin diverge, this starts requiring a refusal for
	// that pair with no edit here.
	for(const auto actor_role: auth::all_roles)
	{
		for(const auto new_role: auth::all_roles)
		{
			INFO("actor role: " << auth::role_label(actor_role) << ", new role: " << auth::role_label(new_role));

			auth::user_db db{":memory:"};
			const auto    actor = db.create_user("actor", "Actor", actor_role, auth::actor::system());
			REQUIRE(actor.has_value());

			const auto actor_caps = auth::capabilities_for(actor_role);
			const auto new_caps   = auth::capabilities_for(new_role);

			const bool actor_may_act   = auth::can(actor_caps, auth::capability::manage_users);
			const bool actor_may_grant = (new_caps & ~actor_caps) == 0;

			const auto result = db.create_user("target", "Target", new_role, auth::actor::user(actor->user_id));

			if(actor_may_act && actor_may_grant)
			{
				REQUIRE(result.has_value());
				CHECK(db.find_user("target")->user_role == new_role);
			}
			else
			{
				REQUIRE_FALSE(result.has_value());
				// One code for both causes -- see create_user's comment on
				// why a distinct one would leak which check fired.
				CHECK(result.error() == auth::create_error::not_permitted);
				CHECK_FALSE(db.find_user("target").has_value());
			}
		}
	}
}

TEST_CASE("only a manager may mint a claim link")
{
	// A fresh claim link is a complete takeover of the account it names: hold
	// one and you set that account's password. So this needs the same actor
	// check as the three administrative writes, and it needs it most for the
	// admin's own row -- which is exactly the row a "New claim link" button
	// on the Members page renders alongside every other.
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    student_id =
	  make_signed_up_user(db, "student1", "Student", auth::role::student, "another-passphrase");
	const auto mentor_id = make_signed_up_user(db, "mentor1", "Mentor", auth::role::mentor, "third-passphrase");

	const auto by_student = db.mint_claim_token(admin_id, auth::actor::user(student_id));
	REQUIRE_FALSE(by_student.has_value());
	CHECK(by_student.error() == auth::admin_error::not_permitted);

	const auto by_mentor = db.mint_claim_token(admin_id, auth::actor::user(mentor_id));
	REQUIRE_FALSE(by_mentor.has_value());
	CHECK(by_mentor.error() == auth::admin_error::not_permitted);

	// Nothing was minted, and the admin's existing password still works.
	CHECK(db.claim_token_count() == 0);
	auth::session_data session;
	CHECK(db.authenticate("root", "a-fine-passphrase", session));

	// Refused before the user lookup, so this cannot be used as an oracle for
	// which ids exist: an unknown id answers the same way as a real one.
	const auto probe = db.mint_claim_token(4242, auth::actor::user(student_id));
	REQUIRE_FALSE(probe.has_value());
	CHECK(probe.error() == auth::admin_error::not_permitted);

	// A manager may.
	CHECK(db.mint_claim_token(student_id, auth::actor::user(admin_id)).has_value());
}

TEST_CASE("a claim link cannot be minted for one's own account")
{
	// Whoever is signed in to mint already has a way to set their own
	// password (My account), so a link for oneself has no use — and the
	// screen offers none. Refused here too, so a forged post cannot.
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    before   = db.claim_token_count();

	const auto own = db.mint_claim_token(admin_id, auth::actor::user(admin_id));
	REQUIRE_FALSE(own.has_value());
	CHECK(own.error() == auth::admin_error::self_claim);
	CHECK(db.claim_token_count() == before);
	auth::session_data session;
	CHECK(db.authenticate("root", "a-fine-passphrase", session));
}

TEST_CASE("an actor who may not mint is told so before being told it is their own account")
{
	// The permission check stays first, so the answer for one's own id is
	// the same as for anyone else's.
	auth::user_db db{":memory:"};
	make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto student_id =
	  make_signed_up_user(db, "student1", "Student", auth::role::student, "another-passphrase");

	const auto own = db.mint_claim_token(student_id, auth::actor::user(student_id));
	REQUIRE_FALSE(own.has_value());
	CHECK(own.error() == auth::admin_error::not_permitted);
}

TEST_CASE("the system may mint a claim link for any account")
{
	// actor::system() is the self-service password reset, which mints for the very
	// account that asked; the self rule is about a signed-in person.
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	CHECK(db.mint_claim_token(admin_id, auth::actor::system()).has_value());
}

TEST_CASE("re-issuing a claim link leaves an audit event")
{
	// Every other administrative act leaves a row. This one did not, which
	// was harmless while nothing called it. Handing someone a link that takes
	// over an account is precisely what the trail exists to record.
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    id = make_signed_up_user(db, "alice", "Alice Example", auth::role::student, "another-passphrase");

	REQUIRE(db.mint_claim_token(id, auth::actor::user(admin_id)).has_value());

	const auto events = db.events_for(id);
	REQUIRE_FALSE(events.empty());
	CHECK(events.back().event_type == "claim_reissued");
	CHECK(events.back().actor_id == admin_id);
	CHECK(events.back().subject_id == id);

	// Distinct from password_changed on purpose: no password has changed at
	// the moment a link is minted, and conflating the two would make the
	// trail read as though the target had done something they have not.
	for(const auto& e: events)
	{
		CHECK(e.event_type != "password_changed");
	}
}

TEST_CASE("only a manager may list the roster")
{
	// Read-only, but the roster is every member's name and username, and a
	// revoked session must not keep enumerating it. There is no error
	// channel on a read, so refusal is an empty vector.
	auth::user_db db{":memory:"};
	const auto    admin_id = make_signed_up_user(db, "root", "Root", auth::role::admin, "a-fine-passphrase");
	const auto    student_id =
	  make_signed_up_user(db, "student1", "Student", auth::role::student, "another-passphrase");
	const auto mentor_id = make_signed_up_user(db, "mentor1", "Mentor", auth::role::mentor, "third-passphrase");
	const auto coach_id  = make_signed_up_user(db, "coach1", "Coach", auth::role::coach, "fourth-passphrase");

	CHECK(db.list_users(auth::actor::user(student_id)).empty());
	CHECK(db.list_users(auth::actor::user(mentor_id)).empty());
	// A removed actor: the row is gone but a live Wt session still holds the id.
	REQUIRE(db.remove_user(coach_id, auth::actor::user(admin_id)) == auth::admin_error::none);
	CHECK(db.list_users(auth::actor::user(coach_id)).empty());

	// A manager, and the system, both see the whole roster.
	CHECK(db.list_users(auth::actor::user(admin_id)).size() == 3);
	CHECK(db.list_users(auth::actor::system()).size() == 3);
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
	// them apart even in principle. ("a demotion that waits for the write
	// lock reads the state it waited for", below, is what actually
	// establishes ordering: it releases the lock partway through instead of
	// holding it open forever, so what the guarded call reads depends on
	// whether it locked before reading or after.) Nothing here asserts a
	// duration for exactly that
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
	CHECK_THROWS(db.change_role(admin_id, auth::role::mentor, auth::actor::user(admin_id)));

	t_holder.rollback();
}

namespace
{
	// Another connection holding SQLite's write lock (RESERVED) for `hold`,
	// then committing: a second coach's save in flight. `held` turns true
	// once the lock is taken.
	std::thread hold_write_lock(const std::filesystem::path& db_path, long long row_id,
	                            std::chrono::milliseconds hold, std::atomic<bool>& held)
	{
		return std::thread{[db_path, row_id, hold, &held] {
			Wt::Dbo::Session holder;
			holder.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
			holder.mapClass<user_record>("auth_user");
			Wt::Dbo::Transaction t{holder};
			auto                 row   = holder.find<user_record>().where("id = ?").bind(row_id).resultValue();
			row.modify()->display_name = "Somebody Else Saving";
			holder.flush();
			held.store(true);
			std::this_thread::sleep_for(hold);
			t.commit();
		}};
	}
} // namespace

TEST_CASE("account writes wait for another connection's write instead of failing as locked")
{
	// A deferred transaction that has read cannot be upgraded to a write
	// while another connection holds RESERVED: SQLite answers SQLITE_BUSY at
	// once rather than waiting (it could deadlock), and Wt's session died
	// on the exception. The e2e suite lost claims and account creations to
	// it under load. BEGIN IMMEDIATE waits under the busy timeout instead.
	const temp_db_file db_file{unique_temp_db_path("ntr-test-user-db-write-waits")};
	const auto&        db_path = db_file.path();

	long long   admin_id = 0;
	std::string claim;
	{
		auth::user_db seed{db_path.string()};
		admin_id = make_signed_up_user(seed, "root", "Root", auth::role::admin, "a-fine-passphrase");
		const auto pending =
		  seed.create_user("newcomer", "Newcomer", auth::role::student, auth::actor::user(admin_id));
		REQUIRE(pending.has_value());
		claim = pending->claim_token;
	}
	auth::user_db db{db_path.string()};

	SECTION("create_user")
	{
		std::atomic<bool> held{false};
		auto              other = hold_write_lock(db_path, admin_id, std::chrono::milliseconds{300}, held);
		while(!held.load())
		{
			std::this_thread::yield();
		}
		std::expected<auth::created_account, auth::create_failure> created = std::unexpected{auth::create_error::none};
		std::string                                                thrown;
		try
		{
			created = db.create_user("another", "Another", auth::role::student, auth::actor::user(admin_id));
		}
		catch(const std::exception& e)
		{
			thrown = e.what();
		}
		other.join();
		CHECK(thrown.empty());
		CHECK(created.has_value());
	}
	SECTION("redeem_claim")
	{
		std::atomic<bool> held{false};
		auto              other = hold_write_lock(db_path, admin_id, std::chrono::milliseconds{300}, held);
		while(!held.load())
		{
			std::this_thread::yield();
		}
		auth::claim_result result{.error = auth::claim_error::invalid_token};
		std::string        thrown;
		try
		{
			result = db.redeem_claim(claim, "a-perfectly-fine-passphrase");
		}
		catch(const std::exception& e)
		{
			thrown = e.what();
		}
		other.join();
		CHECK(thrown.empty());
		CHECK(result.error == auth::claim_error::none);
	}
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

	// Run repeatedly, not once. Which thread wins, and whether the two
	// transactions overlap at all, is the operating system's choice, so a
	// single pass samples exactly one scheduling out of many. Twenty passes
	// sample twenty, and cost well under a tenth of a second in total now
	// that seeding uses make_user() instead of paying bcrypt twice per pass
	// -- cheap enough to keep in the default suite, which is the only place
	// this invariant is ever going to be checked. The number is a sampling
	// choice, not a probability argument: the invariant below must hold in
	// every single pass, so more passes only ever means more chances to
	// catch a scheduling that breaks it.
	constexpr int passes = 20;

	// How many passes ended with the losing thread giving a considered
	// answer (last_manager) rather than giving up on the lock (a thrown
	// SQLITE_BUSY). Required to be non-zero after the loop -- see the
	// reasoning there for why that is a floor and not a per-pass rule.
	int conclusive = 0;

	for(int pass = 0; pass < passes; ++pass)
	{
		INFO("pass " << pass);

		const auto result = run_demotion_race(db_file.path());

		INFO("a: threw=" << result.a.threw << " what=\"" << result.a.what
		                 << "\" result=" << static_cast<int>(result.a.result));
		INFO("b: threw=" << result.b.threw << " what=\"" << result.b.what
		                 << "\" result=" << static_cast<int>(result.b.result));

		const bool a_committed = !result.a.threw && result.a.result == auth::admin_error::none;
		const bool b_committed = !result.b.threw && result.b.result == auth::admin_error::none;

		// The invariant this test exists to prove, never relaxed regardless
		// of scheduling: at most one of the two demotions may actually take
		// effect. Two managers, one guard -- if both committed, the site
		// would be left with none.
		CHECK_FALSE((a_committed && b_committed));

		// And the same invariant read back off the database rather than
		// inferred from return values: never zero managers, whatever
		// happened above.
		const std::size_t expected_managers = (a_committed || b_committed) ? 1 : 2;
		CHECK(result.managers_left == expected_managers);

		if(a_committed || b_committed)
		{
			const auto& loser = a_committed ? result.b : result.a;

			// The loser must not have committed -- which the invariant above
			// already covers -- and must have been turned away for one of
			// only two acceptable reasons: it read the winner's committed
			// state and refused (last_manager), or it ran out of busy-timeout
			// patience waiting for the winner's lock (SQLITE_BUSY, thrown).
			// The second is a liveness limit of polling-based SQLite locking
			// under load, not a correctness failure, and tolerating it here
			// keeps a loaded CI box from reporting a false regression.
			//
			// What this branch on its own CANNOT do is tell a working guard
			// from a broken one, and it is important not to pretend
			// otherwise: a broken, deferred-BEGIN guard loses this race by
			// throwing too, so "threw" is very nearly orthogonal to the
			// property under test. See the next test case, which forces the
			// distinguishing answer instead of hoping for it.
			CHECK((loser.threw || loser.result == auth::admin_error::last_manager));

			if(!loser.threw && loser.result == auth::admin_error::last_manager)
			{
				++conclusive;
			}
		}
		else
		{
			// Neither committed -- believed unreachable under SQLite's
			// locking model (whichever connection actually acquires the
			// RESERVED lock faces no further contention for it and should
			// always finish), but reported rather than silently accepted if
			// it ever happens. It is still not the lockout this test exists
			// to catch: no change committed at all, which the manager count
			// checked above already reflects.
			FAIL_CHECK("neither demotion committed under this pass's scheduling");
		}
	}

	// A floor, not a per-pass requirement: at least one of the twenty passes
	// must have produced the answer only an ordered guard can produce. A
	// deferred BEGIN loses this race by throwing every time (measured: 0
	// conclusive passes out of 60, across three runs of this loop with the
	// BEGIN IMMEDIATE override disabled), because it has already read the
	// stale count before it ever asks for the write lock. The fixed guard
	// blocks at the BEGIN and reads the winner's committed state, so it
	// answers last_manager (measured: 20 of 20, repeatedly).
	//
	// Deliberately a floor rather than "every pass", so that a genuinely
	// loaded machine timing a pass out cannot report a false regression, and
	// deliberately not the only thing standing behind this property: two
	// transactions that happened not to overlap at all would let even a
	// broken guard answer last_manager, which is a scheduling accident this
	// loop cannot rule out by construction, only by repetition. The next
	// test case removes the scheduling from the question entirely and is
	// where the guarantee actually lives.
	INFO("conclusive passes: " << conclusive << " of " << passes);
	CHECK(conclusive > 0);
}

TEST_CASE("a demotion that waits for the write lock reads the state it waited for")
{
	// This is the test that actually separates the fixed guard from a broken
	// one, and it does it without depending on how two threads interleave.
	//
	// The setup forces the ordering question to be answered out loud. A
	// second connection -- "the winner" -- takes SQLite's write lock and
	// demotes the coach, then holds the transaction open. change_role() is
	// then asked, on its own connection, to demote the admin: the other of
	// the two managers.
	//
	//   * Reading BEFORE taking the lock (Wt::Dbo's default deferred BEGIN)
	//     sees the committed database, in which the coach is still a manager,
	//     concludes "one other manager remains, this demotion is fine", and
	//     only then tries to write. SQLite will not promote a read
	//     transaction to a write one while another connection holds RESERVED,
	//     and returns SQLITE_BUSY without even consulting the busy handler,
	//     because waiting would deadlock. So the broken version can only ever
	//     throw here. It can never return last_manager.
	//   * Taking the lock BEFORE reading (BEGIN IMMEDIATE) blocks at the
	//     BEGIN, holding nothing, until the winner commits. It then reads a
	//     database in which the coach is already a mentor, finds itself
	//     demoting the last manager, and refuses with last_manager.
	//
	// "The loser returned last_manager" is therefore a signal only the fixed
	// code can produce, and this test requires it rather than tolerating a
	// throw in its place.
	const temp_db_file db_file{unique_temp_db_path("ntr-test-user-db-lock-then-read")};
	const auto&        db_path = db_file.path();

	long long admin_id = 0;
	long long coach_id = 0;
	{
		auth::user_db seed{db_path.string()};
		admin_id = make_user(seed, "root", auth::role::admin);
		coach_id = make_user(seed, "coach", auth::role::coach);
	}

	// The winner: an independent connection that takes the write lock and
	// demotes the coach. flush() (not commit()) issues the UPDATE now and
	// leaves the transaction open, so the change is real but not yet visible
	// to anyone else -- which is precisely the state a stale read would miss.
	Wt::Dbo::Session winner;
	winner.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
	winner.mapClass<user_record>("auth_user");

	Wt::Dbo::Transaction t_winner{winner};
	auto                 row = winner.find<user_record>().where("id = ?").bind(coach_id).resultValue();
	REQUIRE(row);
	row.modify()->role_name = std::string{auth::to_string(auth::role::mentor)};
	winner.flush();

	auth::user_db       loser_db{db_path.string()};
	change_role_outcome outcome;
	std::atomic<bool>   loser_started{false};

	// try_change_role(), not change_role(), for the same reason as the race
	// above: an exception out of a thread entry function is std::terminate.
	std::thread loser{[&] {
		loser_started.store(true, std::memory_order_release);
		outcome = try_change_role(loser_db, admin_id, auth::role::mentor, admin_id);
	}};

	// Wait until the losing call is genuinely under way, then give it a
	// generous head start before releasing the lock. This delay is not what
	// makes the fixed code pass -- if the winner committed first the fixed
	// code would read the committed state and refuse just the same. It is
	// what guarantees a BROKEN version is actually exercised: its stale read
	// has to happen while the winner's write is still uncommitted, or there
	// is nothing for this test to catch. 200ms is far longer than the read
	// needs and still far inside the connection's 1-second busy timeout, so
	// the fixed version has ample budget left to acquire the lock afterwards.
	while(!loser_started.load(std::memory_order_acquire))
	{
		std::this_thread::yield();
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(200));

	t_winner.commit();
	loser.join();

	INFO("loser: threw=" << outcome.threw << " what=\"" << outcome.what
	                     << "\" result=" << static_cast<int>(outcome.result));

	// A throw here is the broken guard's only possible outcome, so it is a
	// failure, not a tolerated timeout: the call had the whole remainder of
	// its busy timeout to acquire the lock after the winner committed.
	CHECK_FALSE(outcome.threw);
	CHECK(outcome.result == auth::admin_error::last_manager);

	// And the guard's whole point: the admin is still a manager.
	auth::user_db verify{db_path.string()};
	CHECK(verify.manager_count() == 1);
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
			REQUIRE(db.create_user("keeper", "Keeper", auth::role::admin, auth::actor::system()).has_value());
			const auto actor  = db.create_user("actor", "Actor", actor_role, auth::actor::system());
			const auto target = db.create_user("target", "Target", auth::role::student, auth::actor::system());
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
			const bool actor_may_act   = auth::can(actor_caps, auth::capability::manage_users);
			const bool actor_may_grant = (target_caps & ~actor_caps) == 0;

			const auto result = db.change_role(target_id, target_role, auth::actor::user(actor_id));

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

TEST_CASE("change_role refuses inside a caller's transaction rather than degrading")
{
	auth::user_db db{":memory:"};

	const auto first = db.create_user("coach1", "Coach One", auth::role::coach, auth::actor::system());
	REQUIRE(first.has_value());
	const auto second = db.create_user("coach2", "Coach Two", auth::role::coach, auth::actor::system());
	REQUIRE(second.has_value());

	{
		// The shape docs/known-issues.md predicted for this sub-project's
		// editors: a caller already holds a transaction and calls in.
		auth::user_db::transaction_scope outer{db};
		REQUIRE(db.in_transaction());

		// The last-manager guard is only correct when the write lock is
		// taken before its read. Inside someone else's transaction that
		// ordering cannot happen, so acting anyway would run the guard
		// unprotected -- the exact concurrent-demotion race BEGIN IMMEDIATE
		// exists to close.
		CHECK(db.change_role(second->user_id, auth::role::student, auth::actor::user(first->user_id)) ==
		      auth::admin_error::nested_transaction);
	}

	// Refused means refused: no write happened.
	const auto unchanged = db.find_user_by_id(second->user_id);
	REQUIRE(unchanged.has_value());
	CHECK(unchanged->user_role == auth::role::coach);
}

TEST_CASE("remove_user refuses inside a caller's transaction too")
{
	auth::user_db db{":memory:"};

	const auto first = db.create_user("coach1", "Coach One", auth::role::coach, auth::actor::system());
	REQUIRE(first.has_value());
	const auto second = db.create_user("coach2", "Coach Two", auth::role::coach, auth::actor::system());
	REQUIRE(second.has_value());

	{
		auth::user_db::transaction_scope outer{db};
		CHECK(db.remove_user(second->user_id, auth::actor::user(first->user_id)) ==
		      auth::admin_error::nested_transaction);
	}

	CHECK(db.find_user_by_id(second->user_id).has_value());
}

TEST_CASE("a refused nested call leaves no immediate request behind")
{
	auth::user_db db{":memory:"};

	const auto first = db.create_user("coach1", "Coach One", auth::role::coach, auth::actor::system());
	REQUIRE(first.has_value());
	const auto second = db.create_user("coach2", "Coach Two", auth::role::coach, auth::actor::system());
	REQUIRE(second.has_value());

	{
		auth::user_db::transaction_scope outer{db};
		CHECK(db.change_role(second->user_id, auth::role::student, auth::actor::user(first->user_id)) ==
		      auth::admin_error::nested_transaction);
	}

	// The leak half of the documented defect: a request set but never
	// consumed makes the NEXT top-level transaction open IMMEDIATE without
	// asking. Nothing observable would reveal it, which is why it is
	// asserted directly.
	CHECK_FALSE(db.has_pending_immediate_request());
}

TEST_CASE("a top-level call still takes the write lock first")
{
	auth::user_db db{":memory:"};

	const auto first = db.create_user("coach1", "Coach One", auth::role::coach, auth::actor::system());
	REQUIRE(first.has_value());
	const auto second = db.create_user("coach2", "Coach Two", auth::role::coach, auth::actor::system());
	REQUIRE(second.has_value());

	// Refusing when nested must not disable the mechanism when not nested,
	// or the concurrent-demotion race the existing threaded test covers
	// reopens silently.
	CHECK(db.change_role(second->user_id, auth::role::student, auth::actor::user(first->user_id)) ==
	      auth::admin_error::none);
	CHECK(db.last_transaction_was_immediate());
}

TEST_CASE("a transaction_scope rolls back unless it is committed")
{
	// transaction_scope deliberately inverts Wt::Dbo::Transaction, whose
	// destructor COMMITS an uncommitted transaction unless an exception is
	// in flight. Nothing else in this file writes inside a scope, so
	// without this case every transaction_scope test would pass just as
	// happily against a destructor that committed -- and the surprising
	// half of a new public API would be asserted by nothing.
	auth::user_db db{":memory:"};

	const auto seed = db.create_user("coach1", "Coach One", auth::role::coach, auth::actor::system());
	REQUIRE(seed.has_value());
	REQUIRE(db.user_count() == 1);

	{
		auth::user_db::transaction_scope abandoned{db};
		REQUIRE(db.in_transaction());
		REQUIRE(
		  db.create_user("dropped", "Dropped", auth::role::student, auth::actor::user(seed->user_id)).has_value());
		// Destroyed here without commit().
	}

	// The write is gone, not merely unreported: read back off the database,
	// not inferred from a return value.
	CHECK_FALSE(db.in_transaction());
	CHECK_FALSE(db.find_user("dropped").has_value());
	CHECK(db.user_count() == 1);

	{
		auth::user_db::transaction_scope kept{db};
		REQUIRE(db.create_user("stored", "Stored", auth::role::student, auth::actor::user(seed->user_id)).has_value());
		kept.commit();
	}

	// And commit() is the difference -- the same scope shape, one call
	// apart, keeps its work.
	CHECK_FALSE(db.in_transaction());
	CHECK(db.find_user("stored").has_value());
	CHECK(db.user_count() == 2);
}

TEST_CASE("a transaction_scope refuses to nest inside another")
{
	auth::user_db db{":memory:"};

	const auto seed = db.create_user("coach1", "Coach One", auth::role::coach, auth::actor::system());
	REQUIRE(seed.has_value());

	{
		auth::user_db::transaction_scope outer{db};
		REQUIRE(db.in_transaction());
		REQUIRE(db.create_user("outer-work", "Outer Work", auth::role::student, auth::actor::user(seed->user_id))
		          .has_value());

		// Wt's Transaction::commit() returns false without committing and
		// without clearing active_ for an INNER transaction, so an inner
		// scope's commit() would report success to its caller and its
		// destructor would then roll back -- discarding the outer scope's
		// entire transaction, silently. That is the failure mode this whole
		// task exists to remove, so it is refused at construction instead.
		CHECK_THROWS_AS(auth::user_db::transaction_scope{db}, std::logic_error);

		// And the refusal cost the outer scope nothing: a half-built inner
		// scope must not destruct a Wt::Dbo::Transaction on the way out.
		CHECK(db.in_transaction());
		outer.commit();
	}

	CHECK(db.find_user("outer-work").has_value());
	CHECK(db.user_count() == 2);
}

// ── change_role's write-side validation ───────────────────────────────────

TEST_CASE("change_role refuses a role value that is not one of the five")
{
	// to_string() returns "" for an out-of-range enumerator, so without this
	// check the write stored role_name = "" — a row that role_from_string
	// then refuses to parse forever, leaving the account with no resolvable
	// authority and no way back through the admin UI. Unreachable from the
	// shipped combo box, which guards currentIndex() < 0; reachable from any
	// other caller, and from a future screen that forgets that guard.
	const temp_db_file file{unique_temp_db_path("ntr-role-invalid")};
	auth::user_db      db{file.path().string()};

	const auto admin = db.create_user("boss", "The Boss", auth::role::admin, auth::actor::system());
	REQUIRE(admin.has_value());
	const auto target = db.create_user("member", "A Member", auth::role::student, auth::actor::system());
	REQUIRE(target.has_value());

	const auto bogus = static_cast<auth::role>(99);
	CHECK(db.change_role(target->user_id, bogus, auth::actor::user(admin->user_id)) ==
	      auth::admin_error::invalid_role);

	// Refused means refused: the row still parses, and still says what it did.
	const auto after = db.find_user_by_id(target->user_id);
	REQUIRE(after.has_value());
	CHECK(after->user_role == auth::role::student);
}

TEST_CASE("a corrupted role column reports itself rather than masquerading as last_manager")
{
	// This database is hand-edited in lieu of an admin UI for everything
	// (docs/known-issues.md), so an unparseable role_name is a real row, not a
	// hypothetical. When every managing row is corrupt, manager_count_locked
	// skips them all and returns 0, so EVERY demotion is refused as
	// last_manager — which fails closed correctly but sends the operator
	// hunting for a last-manager situation that does not exist.
	const temp_db_file file{unique_temp_db_path("ntr-role-corrupt")};

	long long admin_id = 0;
	long long other_id = 0;
	{
		auth::user_db db{file.path().string()};
		const auto    admin = db.create_user("boss", "The Boss", auth::role::admin, auth::actor::system());
		REQUIRE(admin.has_value());
		admin_id         = admin->user_id;
		const auto other = db.create_user("second", "Second Admin", auth::role::admin, auth::actor::system());
		REQUIRE(other.has_value());
		other_id = other->user_id;
	}

	// Corrupt the OTHER admin's role directly, exactly as a hand-edit would —
	// through a second, independent session, never user_db's own write paths,
	// mirroring the corrupted-hash test above.
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path().string()));
		session.mapClass<user_record>("auth_user");

		Wt::Dbo::Transaction t{session};
		auto                 row = session.find<user_record>().where("id = ?").bind(other_id).resultValue();
		REQUIRE(row);
		row.modify()->role_name = "wizard";
		t.commit();
	}

	auth::user_db db{file.path().string()};

	// The remaining admin demoting themselves would leave nobody able to
	// manage: still refused, and that refusal is correct. What changes is that
	// the caller is told the count is unreliable because a row does not parse.
	CHECK(db.change_role(admin_id, auth::role::mentor, auth::actor::user(admin_id)) ==
	      auth::admin_error::corrupt_role_data);
}

// ── Mid-session revocation ────────────────────────────────────────────────────

TEST_CASE("refreshing a session re-reads the actor's role and its capabilities")
{
	// The gap this closes: northtown_app fills auth::session_data once, in its
	// constructor, and never again. A coach demoted by another admin therefore
	// kept administer_site (and every screen it unlocks) for as long as their
	// tab stayed open. refresh_session is the re-read.
	auth::user_db db{":memory:"};

	const auto admin_id = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto coach_id = db.create_user("cass", "Cass Reyes", auth::role::coach, auth::actor::system())->user_id;

	auth::session_data session;
	REQUIRE(sign_in_for_test(db, coach_id, session));
	REQUIRE(auth::can(session.capabilities, auth::capability::administer_site));

	REQUIRE(db.change_role(coach_id, auth::role::student, auth::actor::user(admin_id)) == auth::admin_error::none);

	CHECK(db.refresh_session(session) == auth::refresh_result::refreshed);
	CHECK(session.user_role == auth::role::student);
	CHECK_FALSE(auth::can(session.capabilities, auth::capability::administer_site));
	CHECK_FALSE(auth::can(session.capabilities, auth::capability::manage_tasks));
	// A student still holds the board, so this is a demotion and not a
	// wholesale zeroing of the set — which a refresh that simply cleared the
	// field would also have passed the two checks above.
	CHECK(auth::can(session.capabilities, auth::capability::use_task_board));
	// Still signed in: a demotion is not a sign-out.
	CHECK(session.logged_in);
}

TEST_CASE("refreshing a removed account's session says the account is gone, not that it is refused")
{
	// The distinction the return type exists for. "Refused" implies there is
	// still someone to refuse; there is not, and the caller must sign the
	// session out rather than re-render a screen for nobody.
	auth::user_db db{":memory:"};

	const auto admin_id = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto coach_id = db.create_user("cass", "Cass Reyes", auth::role::coach, auth::actor::system())->user_id;

	auth::session_data session;
	REQUIRE(sign_in_for_test(db, coach_id, session));

	REQUIRE(db.remove_user(coach_id, auth::actor::user(admin_id)) == auth::admin_error::none);

	CHECK(db.refresh_session(session) == auth::refresh_result::account_gone);
}

TEST_CASE("refreshing a signed-out session touches nothing")
{
	// A signed-out session has no actor to re-read, and must not come back
	// from a refresh carrying anybody's authority — least of all user id 0,
	// which every administrative call in this class once treated as the system.
	auth::user_db db{":memory:"};
	REQUIRE(db.create_user("root", "Root", auth::role::admin, auth::actor::system()).has_value());

	auth::session_data session;
	CHECK(db.refresh_session(session) == auth::refresh_result::not_signed_in);
	CHECK_FALSE(session.logged_in);
	CHECK(session.user_id == 0);
	CHECK(session.capabilities == 0);
	CHECK(session.user_role == auth::role::student);
}

TEST_CASE("a refresh replaces authority and nothing else")
{
	// refresh_session answers one question — "what may this person do right
	// now" — and writes only the two fields that answer it. Identity is not
	// its business: the session's own username and display name are what the
	// header and every audit row already read, and a refresh that rewrote
	// them would make this call a second, silent identity path competing with
	// sign_in_for_test.
	auth::user_db db{":memory:"};

	const auto admin_id = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto coach_id = db.create_user("cass", "Cass Reyes", auth::role::coach, auth::actor::system())->user_id;

	auth::session_data session;
	REQUIRE(sign_in_for_test(db, coach_id, session));

	// Deliberately made to disagree with the row, so "unchanged" is a real
	// assertion rather than one the database would satisfy either way.
	session.username     = "sentinel-username";
	session.display_name = "Sentinel Display Name";

	REQUIRE(db.change_role(coach_id, auth::role::mentor, auth::actor::user(admin_id)) == auth::admin_error::none);
	REQUIRE(db.refresh_session(session) == auth::refresh_result::refreshed);

	CHECK(session.username == "sentinel-username");
	CHECK(session.display_name == "Sentinel Display Name");
	CHECK(session.user_id == coach_id);
	CHECK(session.user_role == auth::role::mentor);
}

TEST_CASE("a refresh picks up display preferences saved from another tab")
{
	// Dates and times are saved on /members in one tab; another tab open on
	// the same account reads them at its next navigation, not after signing
	// out and in again.
	auth::user_db db{":memory:"};
	const auto    id = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;

	auth::session_data session;
	REQUIRE(sign_in_for_test(db, id, session));
	REQUIRE(session.prefs.order == display::order_setting::browser);
	REQUIRE_FALSE(session.prefs.clock_24h);

	REQUIRE(
	  db.set_display_prefs(id, auth::display_prefs{.order = display::order_setting::day_first, .clock_24h = true}));
	REQUIRE(db.refresh_session(session) == auth::refresh_result::refreshed);
	CHECK(session.prefs.order == display::order_setting::day_first);
	CHECK(session.prefs.clock_24h);
}

TEST_CASE("removing a user runs every removal hook in its transaction")
{
	// Review focus 3: a user removed while their contact read marks exist.
	// The marks go, and remove_user still succeeds inside its single
	// transaction -- the purge runs on the session it is handed, the one
	// connection already holding the write lock.
	temp_db_file  file{unique_temp_db_path("ntr-test-user-db-removal-hooks")};
	contact_db    contact{file.path().string()};
	auth::user_db db{file.path().string()};

	const auto admin  = db.create_user("admin", "Admin", auth::role::admin, auth::actor::system());
	const auto leaver = db.create_user("leaver", "Leaver", auth::role::coach, auth::actor::system());
	const auto stayer = db.create_user("stayer", "Stayer", auth::role::coach, auth::actor::system());
	REQUIRE(admin.has_value());
	REQUIRE(leaver.has_value());
	REQUIRE(stayer.has_value());

	contact_submission_entry entry;
	entry.name         = "A. Parent";
	entry.email        = "p@example.com";
	entry.body         = "Hello";
	entry.received_at  = Wt::WDateTime::currentDateTime();
	const auto message = contact.record(entry);
	contact.mark_read(message, leaver->user_id);
	contact.mark_read(message, stayer->user_id);

	std::vector<std::string> order;
	bool                     saw_open_transaction = false;
	db.add_removal_hook([&](long long user_id, Wt::Dbo::Session&) {
		CHECK(user_id == leaver->user_id);
		saw_open_transaction = db.in_transaction();
		order.push_back("first");
	});
	db.add_removal_hook([&](long long user_id, Wt::Dbo::Session& session) {
		order.push_back("second");
		contact_db::purge_reads_of(user_id, session);
	});

	REQUIRE(db.remove_user(leaver->user_id, auth::actor::user(admin->user_id)) == auth::admin_error::none);
	CHECK(order == std::vector<std::string>{"first", "second"});
	CHECK(saw_open_transaction);
	CHECK_FALSE(contact.is_read_by(message, leaver->user_id));
	CHECK(contact.is_read_by(message, stayer->user_id));
	CHECK_FALSE(db.find_user("leaver").has_value());
}

// ── The attendance-editor grant (attendance spec §1) ─────────────────────────

TEST_CASE("a coach can still create an admin")
{
	// Pins the role ceiling that keeps edit_attendance out of capabilities_for.
	// create_user and change_role refuse to hand out a capability the actor's
	// ROLE lacks; if admin's role set ever gained something coach's lacks, both
	// of these would start refusing.
	auth::user_db db{":memory:"};
	const auto    admin = db.create_user("root", "Root", auth::role::admin, auth::actor::system());
	const auto    coach = db.create_user("cass", "Cass", auth::role::coach, auth::actor::system());
	REQUIRE(admin.has_value());
	REQUIRE(coach.has_value());

	// Even a coach who holds the grant: it is not counted in the ceiling, so
	// it neither helps nor hurts.
	REQUIRE(db.set_attendance_editor(auth::actor::user(admin->user_id), coach->user_id, true));

	const auto created =
	  db.create_user("newadmin", "New Admin", auth::role::admin, auth::actor::user(coach->user_id));
	REQUIRE(created.has_value());
	CHECK(db.find_user("newadmin")->user_role == auth::role::admin);

	const auto other = db.create_user("other", "Other", auth::role::mentor, auth::actor::system());
	REQUIRE(other.has_value());
	CHECK(db.change_role(other->user_id, auth::role::admin, auth::actor::user(coach->user_id)) ==
	      auth::admin_error::none);
	CHECK(db.find_user("other")->user_role == auth::role::admin);
}

TEST_CASE("only an admin can grant edit_attendance, and only to a coach or admin")
{
	auth::user_db db{":memory:"};
	const auto    admin   = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    coach   = db.create_user("cass", "Cass", auth::role::coach, auth::actor::system())->user_id;
	const auto    coach2  = db.create_user("cory", "Cory", auth::role::coach, auth::actor::system())->user_id;
	const auto    mentor  = db.create_user("mona", "Mona", auth::role::mentor, auth::actor::system())->user_id;
	const auto    student = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;
	const auto    parent  = db.create_user("pat", "Pat", auth::role::parent, auth::actor::system())->user_id;

	CHECK_FALSE(db.is_attendance_editor(coach));

	// A coach may not grant it, not even to another coach or to themselves.
	CHECK_FALSE(db.set_attendance_editor(auth::actor::user(coach), coach2, true));
	CHECK_FALSE(db.set_attendance_editor(auth::actor::user(coach), coach, true));
	CHECK_FALSE(db.is_attendance_editor(coach2));
	CHECK_FALSE(db.is_attendance_editor(coach));

	// Nor may anyone below coach, nor the system (no row, no role).
	CHECK_FALSE(db.set_attendance_editor(auth::actor::user(mentor), coach, true));
	CHECK_FALSE(db.set_attendance_editor(auth::actor::user(student), coach, true));
	CHECK_FALSE(db.set_attendance_editor(auth::actor::system(), coach, true));
	CHECK_FALSE(db.is_attendance_editor(coach));

	// An admin may, to a coach, and to an admin -- themselves included.
	CHECK(db.set_attendance_editor(auth::actor::user(admin), coach, true));
	CHECK(db.is_attendance_editor(coach));
	CHECK(db.set_attendance_editor(auth::actor::user(admin), admin, true));
	CHECK(db.is_attendance_editor(admin));

	// Never to anyone else.
	for(const auto target: {mentor, student, parent})
	{
		INFO("target id " << target);
		CHECK_FALSE(db.set_attendance_editor(auth::actor::user(admin), target, true));
		CHECK_FALSE(db.is_attendance_editor(target));
	}

	// An unknown target is refused.
	CHECK_FALSE(db.set_attendance_editor(auth::actor::user(admin), 99999, true));

	// And an admin removes it.
	CHECK(db.set_attendance_editor(auth::actor::user(admin), coach, false));
	CHECK_FALSE(db.is_attendance_editor(coach));

	// A coach cannot remove it either.
	REQUIRE(db.set_attendance_editor(auth::actor::user(admin), coach2, true));
	CHECK_FALSE(db.set_attendance_editor(auth::actor::user(coach), coach2, false));
	CHECK(db.is_attendance_editor(coach2));

	// The list carries it for the admin screen.
	for(const auto& entry: db.list_users(auth::actor::user(admin)))
	{
		INFO("user " << entry.username);
		CHECK(entry.attendance_editor == (entry.id == admin || entry.id == coach2));
	}

	// Each act is audited by id.
	const auto events = db.events_for(coach);
	REQUIRE(events.size() >= 2);
	CHECK(events[events.size() - 2].event_type == "attendance_editor_granted");
	CHECK(events.back().event_type == "attendance_editor_revoked");
	CHECK(events.back().actor_id == admin);
}

TEST_CASE("a granted account's session carries edit_attendance; a revoked one does not")
{
	auth::user_db db{":memory:"};
	const auto    admin = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    coach = db.create_user("cass", "Cass", auth::role::coach, auth::actor::system())->user_id;

	auth::session_data before;
	REQUIRE(sign_in_for_test(db, coach, before));
	CHECK_FALSE(auth::can(before.capabilities, auth::capability::edit_attendance));
	CHECK(auth::can(before.capabilities, auth::capability::view_attendance));

	REQUIRE(db.set_attendance_editor(auth::actor::user(admin), coach, true));

	// Every path that builds a session: a sign-in (sign_in_for_test),
	// verify_session_token (a restored cookie), and refresh_session on an
	// already-open tab.
	auth::session_data loaded;
	REQUIRE(sign_in_for_test(db, coach, loaded));
	CHECK(auth::can(loaded.capabilities, auth::capability::edit_attendance));
	// On top of the role, not instead of it.
	CHECK((loaded.capabilities & auth::capabilities_for(auth::role::coach)) ==
	      auth::capabilities_for(auth::role::coach));

	const auto         token = db.create_session_token(coach);
	auth::session_data verified;
	REQUIRE(db.verify_session_token(token, verified));
	CHECK(auth::can(verified.capabilities, auth::capability::edit_attendance));

	REQUIRE(db.refresh_session(before) == auth::refresh_result::refreshed);
	CHECK(auth::can(before.capabilities, auth::capability::edit_attendance));

	// Revoked: the open tab loses it at its next refresh.
	REQUIRE(db.set_attendance_editor(auth::actor::user(admin), coach, false));
	REQUIRE(db.refresh_session(before) == auth::refresh_result::refreshed);
	CHECK_FALSE(auth::can(before.capabilities, auth::capability::edit_attendance));
	CHECK(auth::can(before.capabilities, auth::capability::view_attendance));

	auth::session_data reloaded;
	REQUIRE(sign_in_for_test(db, coach, reloaded));
	CHECK_FALSE(auth::can(reloaded.capabilities, auth::capability::edit_attendance));
}

TEST_CASE("changing a granted coach to mentor clears the grant and runs the role-change hooks")
{
	temp_db_file  file{unique_temp_db_path("ntr-test-user-db-role-hooks")};
	auth::user_db db{file.path().string()};
	const auto    admin = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    coach = db.create_user("cass", "Cass", auth::role::coach, auth::actor::system())->user_id;
	REQUIRE(db.set_attendance_editor(auth::actor::user(admin), coach, true));

	struct call
	{
		long long  user_id;
		auth::role from;
		auth::role to;
		bool       in_transaction;
		bool       grant_visible;
	};
	std::vector<call>        calls;
	std::vector<std::string> order;
	db.add_role_change_hook([&](long long user_id, auth::role from, auth::role to, Wt::Dbo::Session& session) {
		order.push_back("first");
		// The hook's session is the one holding change_role's transaction:
		// the grant's removal is already visible on it.
		const auto still =
		  session.query<int>("select attendance_editor from auth_user where id = ?").bind(user_id).resultValue();
		calls.push_back(call{user_id, from, to, db.in_transaction(), still != 0});
	});
	db.add_role_change_hook(
	  [&](long long, auth::role, auth::role, Wt::Dbo::Session&) { order.push_back("second"); });

	// coach -> admin keeps it: both may hold it.
	REQUIRE(db.change_role(coach, auth::role::admin, auth::actor::user(admin)) == auth::admin_error::none);
	CHECK(db.is_attendance_editor(coach));
	REQUIRE(calls.size() == 1);
	CHECK(calls[0].from == auth::role::coach);
	CHECK(calls[0].to == auth::role::admin);
	CHECK(calls[0].grant_visible);

	// admin -> mentor clears it, inside the same transaction the hooks run in.
	REQUIRE(db.change_role(coach, auth::role::mentor, auth::actor::user(admin)) == auth::admin_error::none);
	CHECK_FALSE(db.is_attendance_editor(coach));
	REQUIRE(calls.size() == 2);
	CHECK(calls[1].user_id == coach);
	CHECK(calls[1].from == auth::role::admin);
	CHECK(calls[1].to == auth::role::mentor);
	CHECK(calls[1].in_transaction);
	CHECK_FALSE(calls[1].grant_visible);
	CHECK(order == std::vector<std::string>{"first", "second", "first", "second"});

	// And promoting back does not bring it back: it was removed, not hidden.
	REQUIRE(db.change_role(coach, auth::role::coach, auth::actor::user(admin)) == auth::admin_error::none);
	CHECK_FALSE(db.is_attendance_editor(coach));

	auth::session_data session;
	REQUIRE(sign_in_for_test(db, coach, session));
	CHECK_FALSE(auth::can(session.capabilities, auth::capability::edit_attendance));
}

TEST_CASE("a role-change hook that throws rolls the role change and the grant removal back")
{
	temp_db_file  file{unique_temp_db_path("ntr-test-user-db-role-hook-throws")};
	auth::user_db db{file.path().string()};
	const auto    admin = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    coach = db.create_user("cass", "Cass", auth::role::coach, auth::actor::system())->user_id;
	REQUIRE(db.set_attendance_editor(auth::actor::user(admin), coach, true));

	db.add_role_change_hook(
	  [](long long, auth::role, auth::role, Wt::Dbo::Session&) { throw std::runtime_error{"hook failed"}; });
	const auto events_before = db.events_for(coach).size();

	CHECK_THROWS(db.change_role(coach, auth::role::mentor, auth::actor::user(admin)));
	CHECK(db.find_user_by_id(coach)->user_role == auth::role::coach);
	CHECK(db.is_attendance_editor(coach));
	// No audit row for a change that did not happen.
	CHECK(db.events_for(coach).size() == events_before);

	// And on disk, through a connection that shares no object cache with db.
	auth::user_db other{file.path().string()};
	CHECK(other.find_user_by_id(coach)->user_role == auth::role::coach);
	CHECK(other.is_attendance_editor(coach));
	CHECK(other.events_for(coach).size() == events_before);
}

TEST_CASE("a refused role change runs no hooks")
{
	auth::user_db db{":memory:"};
	const auto    admin  = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    mentor = db.create_user("mona", "Mona", auth::role::mentor, auth::actor::system())->user_id;

	int ran = 0;
	db.add_role_change_hook([&](long long, auth::role, auth::role, Wt::Dbo::Session&) { ++ran; });

	// The last manager may not be demoted; a mentor may not change roles.
	CHECK(db.change_role(admin, auth::role::student, auth::actor::user(admin)) == auth::admin_error::last_manager);
	CHECK(db.change_role(admin, auth::role::student, auth::actor::user(mentor)) == auth::admin_error::not_permitted);
	CHECK(ran == 0);
}

TEST_CASE("a removal hook that throws leaves the account in place, even after the next query")
{
	// The rollback has to reach Wt::Dbo's object cache too: it re-queues a
	// rolled-back edit for the next flush, so without discarding it the very
	// next read on this user_db would have committed the removal after all.
	temp_db_file  file{unique_temp_db_path("ntr-test-user-db-removal-hook-throws")};
	auth::user_db db{file.path().string()};
	const auto    admin = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    coach = db.create_user("cass", "Cass", auth::role::coach, auth::actor::system())->user_id;
	// remove_user deletes these BEFORE the hooks run, and those deletions are
	// what Wt::Dbo re-queues after the rollback.
	const auto token = db.create_session_token(coach);
	REQUIRE(db.session_token_count() == 1);
	REQUIRE(db.claim_token_count() == 2);
	db.add_removal_hook([](long long, Wt::Dbo::Session&) { throw std::runtime_error{"hook failed"}; });

	CHECK_THROWS(db.remove_user(coach, auth::actor::user(admin)));
	CHECK(db.find_user_by_id(coach).has_value());
	CHECK(db.user_count() == 2);
	CHECK(db.session_token_count() == 1);
	CHECK(db.claim_token_count() == 2);

	auth::user_db      other{file.path().string()};
	auth::session_data session;
	CHECK(other.find_user_by_id(coach).has_value());
	CHECK(other.verify_session_token(token, session));
}

namespace
{
	// What a hook that writes and then fails looks like: an object add()ed on
	// the session it is handed, never flushed, then an exception.
	void add_event_then_throw(Wt::Dbo::Session& session)
	{
		auto e         = std::make_unique<auth_event_record>();
		e->event_type  = "written-by-a-failing-hook";
		e->occurred_at = Wt::WDateTime::currentDateTime();
		session.add(std::move(e));
		throw std::runtime_error{"hook failed after writing"};
	}

	long long rows_written_by_failing_hook(const std::string& path)
	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{raw};
		return raw.query<long long>("select count(*) from auth_event where event_type = 'written-by-a-failing-hook'")
		  .resultValue();
	}
} // namespace

TEST_CASE("a removal hook that adds a row and then throws leaves no row behind, even after a later write")
{
	// Wt::Dbo keeps an unflushed new object queued through a rollback, and
	// the next write on the session would have inserted it.
	temp_db_file  file{unique_temp_db_path("ntr-test-user-db-removal-hook-adds")};
	auth::user_db db{file.path().string()};
	const auto    admin = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    coach = db.create_user("cass", "Cass", auth::role::coach, auth::actor::system())->user_id;
	db.add_removal_hook([](long long, Wt::Dbo::Session& session) { add_event_then_throw(session); });

	CHECK_THROWS(db.remove_user(coach, auth::actor::user(admin)));
	// An unrelated write on the same user_db: its flush is where a queued
	// object would have gone to disk.
	REQUIRE(db.create_user("later", "Later", auth::role::student, auth::actor::user(admin)).has_value());

	CHECK(rows_written_by_failing_hook(file.path().string()) == 0);
	auth::user_db other{file.path().string()};
	CHECK(other.find_user_by_id(coach).has_value());
}

TEST_CASE("a role-change hook that adds a row and then throws leaves no row behind, even after a later write")
{
	temp_db_file  file{unique_temp_db_path("ntr-test-user-db-role-hook-adds")};
	auth::user_db db{file.path().string()};
	const auto    admin   = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    student = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;
	db.add_role_change_hook(
	  [](long long, auth::role, auth::role, Wt::Dbo::Session& session) { add_event_then_throw(session); });

	CHECK_THROWS(db.change_role(student, auth::role::mentor, auth::actor::user(admin)));
	REQUIRE(db.create_user("later", "Later", auth::role::student, auth::actor::user(admin)).has_value());

	CHECK(rows_written_by_failing_hook(file.path().string()) == 0);
	auth::user_db other{file.path().string()};
	CHECK(other.find_user_by_id(student)->user_role == auth::role::student);
}

TEST_CASE("a stored grant on a role that may not hold one is ignored")
{
	// change_role clears the grant on the way out, so only a hand-edited row
	// (the auth database is edited by hand for anything the UI lacks) can
	// carry one on a mentor. It must not reach a session.
	temp_db_file  file{unique_temp_db_path("ntr-test-user-db-stray-grant")};
	auth::user_db db{file.path().string()};
	const auto    mentor = db.create_user("mona", "Mona", auth::role::mentor, auth::actor::system())->user_id;

	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path().string()));
		Wt::Dbo::Transaction t{raw};
		raw.execute("update auth_user set attendance_editor = 1 where id = ?").bind(mentor);
		t.commit();
	}

	CHECK_FALSE(db.is_attendance_editor(mentor));
	auth::session_data session;
	REQUIRE(sign_in_for_test(db, mentor, session));
	CHECK_FALSE(auth::can(session.capabilities, auth::capability::edit_attendance));
}

TEST_CASE("a stray grant does not go live when its account is promoted to coach")
{
	temp_db_file  file{unique_temp_db_path("ntr-test-user-db-stray-promote")};
	auth::user_db db{file.path().string()};
	const auto    admin  = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    mentor = db.create_user("mona", "Mona", auth::role::mentor, auth::actor::system())->user_id;

	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path().string()));
		Wt::Dbo::Transaction t{raw};
		raw.execute("update auth_user set attendance_editor = 1 where id = ?").bind(mentor);
		t.commit();
	}

	REQUIRE(db.change_role(mentor, auth::role::coach, auth::actor::user(admin)) == auth::admin_error::none);
	CHECK_FALSE(db.is_attendance_editor(mentor));
	auth::session_data session;
	REQUIRE(sign_in_for_test(db, mentor, session));
	CHECK_FALSE(auth::can(session.capabilities, auth::capability::edit_attendance));
}

TEST_CASE("role-only capability lookups refuse edit_attendance rather than answer nobody")
{
	auth::user_db db{":memory:"};
	const auto    admin = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	REQUIRE(db.set_attendance_editor(auth::actor::user(admin), admin, true));

	// list_users_with_capability reaches actor_holds_capability_locked first;
	// both refuse, and the message names where to ask instead.
	CHECK_THROWS_AS(db.list_users_with_capability(auth::actor::user(admin), auth::capability::edit_attendance),
	                std::logic_error);
	try
	{
		db.list_users_with_capability(auth::actor::user(admin), auth::capability::edit_attendance);
	}
	catch(const std::logic_error& e)
	{
		CHECK(std::string{e.what()}.find("is_attendance_editor") != std::string::npos);
	}
	// The system actor skips actor_holds_capability_locked's role read, and
	// is refused all the same.
	CHECK_THROWS_AS(db.list_users_with_capability(auth::actor::system(), auth::capability::edit_attendance),
	                std::logic_error);

	// Every other capability is answered as before.
	CHECK(db.list_users_with_capability(auth::actor::user(admin), auth::capability::view_attendance).size() == 1);
}

TEST_CASE("display_prefs_of reads a member's saved setting, and the default for no one")
{
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	CHECK(db.display_prefs_of(id).order == display::order_setting::browser);
	CHECK_FALSE(db.display_prefs_of(id).clock_24h);

	REQUIRE(
	  db.set_display_prefs(id, auth::display_prefs{.order = display::order_setting::year_first, .clock_24h = true}));
	CHECK(db.display_prefs_of(id).order == display::order_setting::year_first);
	CHECK(db.display_prefs_of(id).clock_24h);

	CHECK(db.display_prefs_of(id + 1000).order == display::order_setting::browser);
	CHECK_FALSE(db.display_prefs_of(id + 1000).clock_24h);
}

TEST_CASE("refresh_session answers sign_in_ended once the session's token is deleted")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    id       = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;

	auth::session_data s;
	REQUIRE(sign_in_for_test(db, id, s));
	REQUIRE(db.refresh_session(s) == auth::refresh_result::refreshed);

	// Redeeming a claim link ends every sign-in the account has.
	const auto link = db.mint_claim_token(id, auth::actor::user(admin_id));
	REQUIRE(link.has_value());
	REQUIRE(db.redeem_claim(*link, "a-fine-passphrase").error == auth::claim_error::none);

	CHECK(db.refresh_session(s) == auth::refresh_result::sign_in_ended);
}

TEST_CASE("refresh_session answers sign_in_ended for a signed-in session with no token")
{
	auth::user_db db{":memory:"};
	const auto    id = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;

	auth::session_data s;
	s.logged_in = true;
	s.user_id   = id;
	CHECK(db.refresh_session(s) == auth::refresh_result::sign_in_ended);
}

TEST_CASE("refresh_session answers sign_in_ended for an expired token")
{
	auth::user_db db{":memory:"};
	const auto    id = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;

	auth::session_data s;
	s.user_id = id;
	(void)db.create_session_token(s, -1);
	s.logged_in = true;
	CHECK(db.refresh_session(s) == auth::refresh_result::sign_in_ended);
}

TEST_CASE("refresh_session answers sign_in_ended for another account's token")
{
	auth::user_db db{":memory:"};
	const auto    a = db.create_user("ann", "Ann", auth::role::student, auth::actor::system())->user_id;
	const auto    b = db.create_user("bob", "Bob", auth::role::student, auth::actor::system())->user_id;

	auth::session_data s;
	REQUIRE(sign_in_for_test(db, b, s));
	s.user_id = a;
	CHECK(db.refresh_session(s) == auth::refresh_result::sign_in_ended);
}

TEST_CASE("an account that is gone is still account_gone, not sign_in_ended")
{
	auth::user_db db{":memory:"};
	const auto    admin_id = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    id       = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;

	auth::session_data s;
	REQUIRE(sign_in_for_test(db, id, s));
	REQUIRE(db.remove_user(id, auth::actor::user(admin_id)) == auth::admin_error::none);
	CHECK(db.refresh_session(s) == auth::refresh_result::account_gone);
}

TEST_CASE("verify_session_token and create_session_token(session) fill token_hash")
{
	auth::user_db db{":memory:"};
	const auto    id = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;

	auth::session_data minted;
	minted.user_id = id;
	const auto raw = db.create_session_token(minted);
	CHECK_FALSE(minted.token_hash.empty());

	auth::session_data verified;
	REQUIRE(db.verify_session_token(raw, verified));
	CHECK_FALSE(verified.token_hash.empty());
	CHECK(verified.token_hash == minted.token_hash);
}

TEST_CASE("cause_of_sign_out tells an ended sign-in from an account that is gone or unreadable")
{
	const temp_db_file file{unique_temp_db_path("ntr-sign-out-cause")};
	long long          admin_id  = 0;
	long long          ended_id  = 0;
	long long          gone_id   = 0;
	long long          wizard_id = 0;
	auth::session_data ended;
	auth::session_data gone;
	auth::session_data wizard;
	{
		auth::user_db db{file.path().string()};
		admin_id  = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
		ended_id  = db.create_user("ada", "Ada", auth::role::student, auth::actor::system())->user_id;
		gone_id   = db.create_user("bea", "Bea", auth::role::student, auth::actor::system())->user_id;
		wizard_id = db.create_user("cal", "Cal", auth::role::student, auth::actor::system())->user_id;
		REQUIRE(sign_in_for_test(db, ended_id, ended));
		REQUIRE(sign_in_for_test(db, gone_id, gone));
		REQUIRE(sign_in_for_test(db, wizard_id, wizard));

		// Ended elsewhere: a claim link redeemed deletes every token.
		const auto claim = db.mint_claim_token(ended_id, auth::actor::user(admin_id));
		REQUIRE(claim.has_value());
		REQUIRE(db.redeem_claim(*claim, "a-brand-new-passphrase").error == auth::claim_error::none);
		// Gone: removed by an admin.
		REQUIRE(db.remove_user(gone_id, auth::actor::user(admin_id)) == auth::admin_error::none);
	}
	// Unreadable: the row is still there, its role does not parse (a hand
	// edit), and its sign-in is still live.
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path().string()));
		session.mapClass<user_record>("auth_user");
		Wt::Dbo::Transaction t{session};
		auto                 row = session.find<user_record>().where("id = ?").bind(wizard_id).resultValue();
		REQUIRE(row);
		row.modify()->role_name = "wizard";
		t.commit();
	}

	auth::user_db db{file.path().string()};
	CHECK(admin::cause_of_sign_out(db, ended) == admin::sign_out_cause::sign_in_ended);
	CHECK(admin::cause_of_sign_out(db, gone) == admin::sign_out_cause::account_gone);
	CHECK(admin::cause_of_sign_out(db, wizard) == admin::sign_out_cause::account_gone);

	// Asked on a copy: the session the callback is handed is left as it was.
	CHECK(ended.logged_in);
	CHECK(ended.user_id == ended_id);
	CHECK_FALSE(ended.token_hash.empty());
}

namespace
{
	std::size_t count_events(auth::user_db& db, long long id, const std::string& type)
	{
		std::size_t n = 0;
		for(const auto& e: db.events_for(id))
		{
			if(e.event_type == type)
			{
				++n;
			}
		}
		return n;
	}
} // namespace

TEST_CASE("change_password with a rejected new password changes nothing, even with the right current password")
{
	auth::user_db      db{":memory:"};
	const auto         id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");
	auth::session_data s;
	REQUIRE(sign_in_for_test(db, id, s));
	const auto tokens = db.session_token_count();

	const auto r = db.change_password(id, s.token_hash, "", "a-fine-passphrase", "short");
	CHECK(r.error == auth::change_password_error::rejected_new);
	CHECK(r.problem == auth::password_problem::too_short);

	auth::session_data again;
	CHECK(db.authenticate("alice", "a-fine-passphrase", again));
	CHECK(db.session_token_count() == tokens);
	CHECK(count_events(db, id, "password_changed") == 0);
}

TEST_CASE("change_password with a wrong current password changes nothing")
{
	auth::user_db      db{":memory:"};
	const auto         id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");
	auth::session_data s;
	REQUIRE(sign_in_for_test(db, id, s));
	const auto tokens = db.session_token_count();

	const auto r = db.change_password(id, s.token_hash, "", "not-the-password", "another-fine-passphrase");
	CHECK(r.error == auth::change_password_error::wrong_current);

	auth::session_data again;
	CHECK(db.authenticate("alice", "a-fine-passphrase", again));
	CHECK_FALSE(db.authenticate("alice", "another-fine-passphrase", again));
	CHECK(db.session_token_count() == tokens);
	CHECK(count_events(db, id, "password_changed") == 0);
}

TEST_CASE("a bad replacement is reported before the current password is checked")
{
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	const auto r = db.change_password(id, "", "", "not-the-password", "short");
	CHECK(r.error == auth::change_password_error::rejected_new);
	CHECK(r.problem == auth::password_problem::too_short);
}

TEST_CASE("change_password keeps exactly the given token and deletes the account's others")
{
	auth::user_db db{":memory:"};
	const auto    id    = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");
	const auto    other = make_signed_up_user(db, "bob", "Bob", auth::role::student, "a-fine-passphrase");

	auth::session_data keep;
	auth::session_data a2;
	auth::session_data a3;
	auth::session_data b;
	REQUIRE(sign_in_for_test(db, id, keep));
	REQUIRE(sign_in_for_test(db, id, a2));
	REQUIRE(sign_in_for_test(db, id, a3));
	REQUIRE(sign_in_for_test(db, other, b));
	REQUIRE(db.session_token_count() == 4);

	const auto r = db.change_password(id, keep.token_hash, "", "a-fine-passphrase", "another-fine-passphrase");
	REQUIRE(r.error == auth::change_password_error::none);

	CHECK(db.session_token_count() == 2);
	auth::session_data check;
	CHECK(db.authenticate("alice", "another-fine-passphrase", check));
	CHECK_FALSE(db.authenticate("alice", "a-fine-passphrase", check));
	CHECK(db.refresh_session(keep) == auth::refresh_result::refreshed);
	CHECK(db.refresh_session(a2) == auth::refresh_result::sign_in_ended);
	CHECK(db.refresh_session(a3) == auth::refresh_result::sign_in_ended);
	CHECK(db.refresh_session(b) == auth::refresh_result::refreshed);
}

TEST_CASE("change_password deletes an outstanding claim link")
{
	auth::user_db db{":memory:"};
	const auto    id  = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");
	const auto    raw = db.mint_claim_token(id, auth::actor::system());
	REQUIRE(raw.has_value());
	REQUIRE(db.claim_token_user(*raw).has_value());

	REQUIRE(db.change_password(id, "", "", "a-fine-passphrase", "another-fine-passphrase").error ==
	        auth::change_password_error::none);
	CHECK_FALSE(db.claim_token_user(*raw).has_value());
}

TEST_CASE("change_password records a password_changed event")
{
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	REQUIRE(db.change_password(id, "", "", "a-fine-passphrase", "another-fine-passphrase").error ==
	        auth::change_password_error::none);
	CHECK(count_events(db, id, "password_changed") == 1);
}

TEST_CASE("change_password refuses inside an open transaction")
{
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	{
		auth::user_db::transaction_scope outer{db};
		REQUIRE(db.in_transaction());
		CHECK(db.change_password(id, "", "", "a-fine-passphrase", "another-fine-passphrase").error ==
		      auth::change_password_error::busy);
	}

	auth::session_data s;
	CHECK(db.authenticate("alice", "a-fine-passphrase", s));
	CHECK(count_events(db, id, "password_changed") == 0);
}

TEST_CASE("change_password on an account with no password is no_password")
{
	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	const auto r = db.change_password(created->user_id, "", "", "anything", "another-fine-passphrase");
	CHECK(r.error == auth::change_password_error::no_password);
	CHECK_FALSE(db.has_usable_credential(created->user_id));
}

TEST_CASE("change_password with a corrupt stored hash is wrong_current and does not throw")
{
	const auto db_path = std::filesystem::temp_directory_path() / "ntr-test-user-db-change-corrupt.sqlite3";
	std::filesystem::remove(db_path);

	long long id = 0;
	{
		auth::user_db db{db_path.string()};
		id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");
	}
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
		session.mapClass<user_record>("auth_user");
		Wt::Dbo::Transaction t{session};
		auto                 row = session.find<user_record>().where("id = ?").bind(id).resultValue();
		REQUIRE(row);
		row.modify()->password_hash = "not-a-real-bcrypt-hash";
		t.commit();
	}

	auth::user_db                db{db_path.string()};
	auth::change_password_result r;
	CHECK_NOTHROW(r = db.change_password(id, "", "", "a-fine-passphrase", "another-fine-passphrase"));
	CHECK(r.error == auth::change_password_error::wrong_current);

	std::filesystem::remove(db_path);
}

TEST_CASE("change_password accepts a replacement equal to the current password")
{
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	CHECK(db.change_password(id, "", "", "a-fine-passphrase", "a-fine-passphrase").error ==
	      auth::change_password_error::none);
	auth::session_data s;
	CHECK(db.authenticate("alice", "a-fine-passphrase", s));
}

TEST_CASE("change_password for an unknown account is busy, not wrong_current")
{
	auth::user_db db{":memory:"};
	CHECK(db.change_password(9999, "", "", "a-fine-passphrase", "another-fine-passphrase").error ==
	      auth::change_password_error::busy);
}

// ── One sign-in per browser (change-password spec, addendum) ────────────────
namespace
{
	const std::string browser_a(64, 'a');
	const std::string browser_b(64, 'b');

	// A sign-in made by a session that knows its browser id, as northtown_app's
	// sessions do: the row carries the id, and the restored session holds the
	// same id because it is the same browser's cookie.
	auth::session_data signed_in_on(auth::user_db& db, long long user_id, const std::string& browser_id)
	{
		auth::session_data minted;
		minted.user_id         = user_id;
		minted.browser_id      = browser_id;
		const auto         raw = db.create_session_token(minted);
		auth::session_data out;
		out.browser_id = browser_id;
		REQUIRE(db.verify_session_token(raw, out));
		return out;
	}
} // namespace

TEST_CASE("create_session_token records the session's browser id; a restore keeps the cookie's")
{
	auth::user_db db{":memory:"};
	const auto    id = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;

	auth::session_data minted;
	minted.user_id    = id;
	minted.browser_id = browser_a;
	const auto raw    = db.create_session_token(minted);
	CHECK(minted.browser_id == browser_a);

	// The cookie is authoritative: a session restored from a token whose row
	// carries another id keeps the one its own request carried, so a stolen
	// token does not bring its browser's id along.
	auth::session_data restored;
	restored.browser_id = browser_b;
	REQUIRE(db.verify_session_token(raw, restored));
	CHECK(restored.browser_id == browser_b);

	// The row still records the id it was made under.
	auth::session_data same_browser;
	same_browser.browser_id = browser_a;
	REQUIRE(db.verify_session_token(raw, same_browser));
	CHECK(same_browser.browser_id == browser_a);
	db.end_browser_sign_in(std::string(64, 'f'), browser_a);
	CHECK_FALSE(db.verify_session_token(raw, same_browser));
}

TEST_CASE("a token row with no browser id leaves the session's own")
{
	auth::user_db db{":memory:"};
	const auto    id  = db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;
	const auto    raw = db.create_session_token(id);

	auth::session_data restored;
	restored.browser_id = browser_b;
	REQUIRE(db.verify_session_token(raw, restored));
	CHECK(restored.browser_id == browser_b);
}

TEST_CASE("change_password keeps this browser's sign-ins and ends the rest")
{
	auth::user_db db{":memory:"};
	const auto    id    = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");
	const auto    other = make_signed_up_user(db, "bob", "Bob", auth::role::student, "a-fine-passphrase");

	auto tab_1        = signed_in_on(db, id, browser_a);
	auto tab_2        = signed_in_on(db, id, browser_a);
	auto elsewhere    = signed_in_on(db, id, browser_b);
	auto no_id        = signed_in_on(db, id, "");
	auto bob_same_box = signed_in_on(db, other, browser_a);
	REQUIRE(db.session_token_count() == 5);

	const auto r =
	  db.change_password(id, tab_1.token_hash, tab_1.browser_id, "a-fine-passphrase", "another-fine-passphrase");
	REQUIRE(r.error == auth::change_password_error::none);

	CHECK(db.refresh_session(tab_1) == auth::refresh_result::refreshed);
	CHECK(db.refresh_session(tab_2) == auth::refresh_result::refreshed);
	CHECK(db.refresh_session(elsewhere) == auth::refresh_result::sign_in_ended);
	CHECK(db.refresh_session(no_id) == auth::refresh_result::sign_in_ended);
	// Another account is never touched by this one's change.
	CHECK(db.refresh_session(bob_same_box) == auth::refresh_result::refreshed);
	CHECK(db.session_token_count() == 3);
}

TEST_CASE("change_password with no browser id keeps only the hash's row")
{
	auth::user_db db{":memory:"};
	const auto    id = make_signed_up_user(db, "alice", "Alice", auth::role::student, "a-fine-passphrase");

	auto keep    = signed_in_on(db, id, "");
	auto also_no = signed_in_on(db, id, "");
	auto a       = signed_in_on(db, id, browser_a);

	REQUIRE(db.change_password(id, keep.token_hash, "", "a-fine-passphrase", "another-fine-passphrase").error ==
	        auth::change_password_error::none);

	// An empty id never matches another empty id.
	CHECK(db.refresh_session(keep) == auth::refresh_result::refreshed);
	CHECK(db.refresh_session(also_no) == auth::refresh_result::sign_in_ended);
	CHECK(db.refresh_session(a) == auth::refresh_result::sign_in_ended);
	CHECK(db.session_token_count() == 1);
}

TEST_CASE("end_browser_sign_in ends every sign-in of this browser, whatever the account")
{
	auth::user_db db{":memory:"};
	const auto    alice = db.create_user("alice", "Alice", auth::role::student, auth::actor::system())->user_id;
	const auto    bob   = db.create_user("bob", "Bob", auth::role::student, auth::actor::system())->user_id;

	auto tab_1     = signed_in_on(db, alice, browser_a);
	auto tab_2     = signed_in_on(db, alice, browser_a);
	auto bob_tab   = signed_in_on(db, bob, browser_a);
	auto elsewhere = signed_in_on(db, alice, browser_b);
	auto no_id     = signed_in_on(db, alice, "");
	REQUIRE(db.session_token_count() == 5);

	db.end_browser_sign_in(tab_1.token_hash, tab_1.browser_id);

	CHECK(db.refresh_session(tab_1) == auth::refresh_result::sign_in_ended);
	CHECK(db.refresh_session(tab_2) == auth::refresh_result::sign_in_ended);
	CHECK(db.refresh_session(bob_tab) == auth::refresh_result::sign_in_ended);
	CHECK(db.refresh_session(elsewhere) == auth::refresh_result::refreshed);
	CHECK(db.refresh_session(no_id) == auth::refresh_result::refreshed);
	CHECK(db.session_token_count() == 2);
}

TEST_CASE("end_browser_sign_in with no browser id ends only the hash's row")
{
	auth::user_db db{":memory:"};
	const auto    alice = db.create_user("alice", "Alice", auth::role::student, auth::actor::system())->user_id;

	auto mine    = signed_in_on(db, alice, "");
	auto also_no = signed_in_on(db, alice, "");
	auto a       = signed_in_on(db, alice, browser_a);

	db.end_browser_sign_in(mine.token_hash, "");

	CHECK(db.refresh_session(mine) == auth::refresh_result::sign_in_ended);
	CHECK(db.refresh_session(also_no) == auth::refresh_result::refreshed);
	CHECK(db.refresh_session(a) == auth::refresh_result::refreshed);
	CHECK(db.session_token_count() == 2);
}

TEST_CASE("end_browser_sign_in without a sign-in to end deletes nothing, even with a browser id")
{
	auth::user_db db{":memory:"};
	const auto    alice = db.create_user("alice", "Alice", auth::role::student, auth::actor::system())->user_id;
	auto          a1    = signed_in_on(db, alice, browser_a);
	auto          a2    = signed_in_on(db, alice, browser_a);
	db.end_browser_sign_in("", browser_a);
	CHECK(db.refresh_session(a1) == auth::refresh_result::refreshed);
	CHECK(db.refresh_session(a2) == auth::refresh_result::refreshed);
	CHECK(db.session_token_count() == 2);
}

TEST_CASE("end_browser_sign_in with an unknown hash and no id is harmless")
{
	auth::user_db db{":memory:"};
	const auto    alice = db.create_user("alice", "Alice", auth::role::student, auth::actor::system())->user_id;
	auto          a     = signed_in_on(db, alice, browser_a);
	CHECK_NOTHROW(db.end_browser_sign_in("", ""));
	CHECK_NOTHROW(db.end_browser_sign_in(std::string(64, 'f'), ""));
	CHECK(db.refresh_session(a) == auth::refresh_result::refreshed);
}

TEST_CASE("clear_sign_in signs a session out and keeps its browser id")
{
	auth::session_data s;
	s.logged_in    = true;
	s.user_id      = 7;
	s.username     = "sam";
	s.token_hash   = std::string(64, '1');
	s.browser_id   = browser_a;
	s.capabilities = 0xFF;
	auth::clear_sign_in(s);
	CHECK_FALSE(s.logged_in);
	CHECK(s.user_id == 0);
	CHECK(s.username.empty());
	CHECK(s.token_hash.empty());
	CHECK(s.capabilities == 0);
	CHECK(s.browser_id == browser_a);
}

// ── An id of 0 is not the system ──────────────────────────────────────────
// A signed-out session's user id is 0, and 0 used to mean the system, which
// passes every authority check. Each of these is a handler that forgot to
// check the sign-in: it must be refused, never treated as the system.

namespace
{
	struct stray_actor_fixture
	{
		auth::user_db db{":memory:"};
		long long     root{db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id};
		long long     sam{db.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id};
	};
}

TEST_CASE("an actor id of 0 cannot create an account")
{
	stray_actor_fixture f;
	for(const long long id: {0LL, -1LL})
	{
		const auto made = f.db.create_user("x", "X", auth::role::student, auth::actor::user(id));
		REQUIRE_FALSE(made.has_value());
		CHECK(made.error() == auth::create_error::not_permitted);
	}
	CHECK_FALSE(f.db.find_user("x").has_value());
}

TEST_CASE("an actor id of 0 cannot mint a claim link")
{
	stray_actor_fixture f;
	for(const long long id: {0LL, -1LL})
	{
		const auto minted = f.db.mint_claim_token(f.sam, auth::actor::user(id));
		REQUIRE_FALSE(minted.has_value());
		CHECK(minted.error() == auth::admin_error::not_permitted);
	}
}

TEST_CASE("an actor id of 0 cannot change a role or remove an account")
{
	stray_actor_fixture f;
	for(const long long id: {0LL, -1LL})
	{
		CHECK(f.db.change_role(f.sam, auth::role::coach, auth::actor::user(id)) == auth::admin_error::not_permitted);
		CHECK(f.db.remove_user(f.sam, auth::actor::user(id)) == auth::admin_error::not_permitted);
	}
	const auto sam = f.db.find_user_by_id(f.sam);
	REQUIRE(sam.has_value());
	CHECK(sam->user_role == auth::role::student);
}

TEST_CASE("an actor id of 0 lists nobody")
{
	stray_actor_fixture f;
	for(const long long id: {0LL, -1LL})
	{
		CHECK(f.db.list_users(auth::actor::user(id)).empty());
		CHECK(f.db.list_users_with_capability(auth::actor::user(id), auth::capability::use_task_board).empty());
	}
	CHECK_FALSE(f.db.list_users_with_capability(auth::actor::system(), auth::capability::use_task_board).empty());
}

TEST_CASE("an actor id of 0 cannot set someone's email")
{
	stray_actor_fixture f;
	for(const long long id: {0LL, -1LL})
	{
		CHECK(f.db.set_email(f.sam, "s@example.invalid", auth::actor::user(id)) == auth::email_error::not_permitted);
		CHECK(f.db.remove_email(f.sam, auth::actor::user(id)) == auth::email_error::not_permitted);
	}
	CHECK(f.db.email_for(f.sam).address.empty());
}

// The system has no id of its own. Its stored form is 0, so a self-check that
// compared the stored form would mistake it for the holder of an account 0;
// no row has that id, so the honest answer is "no such account".
TEST_CASE("the system is never the account holder")
{
	stray_actor_fixture f;
	CHECK(f.db.remove_user(0, auth::actor::system()) == auth::admin_error::not_found);
	const auto minted = f.db.mint_claim_token(0, auth::actor::system());
	REQUIRE_FALSE(minted.has_value());
	CHECK(minted.error() == auth::admin_error::not_found);
}

TEST_CASE("the system's events are stored with actor 0, a user's with their id")
{
	stray_actor_fixture f;
	const auto          created = f.db.events_for(f.sam);
	REQUIRE_FALSE(created.empty());
	CHECK(created.front().event_type == "created");
	CHECK(created.front().actor_id == 0);

	REQUIRE(f.db.mint_claim_token(f.sam, auth::actor::user(f.root)).has_value());
	const auto events = f.db.events_for(f.sam);
	CHECK(events.back().event_type == "claim_reissued");
	CHECK(events.back().actor_id == f.root);
}

// ── The two content grants (drafts spec §1) ────────────────────────────────

namespace
{
	struct content_grant_fixture
	{
		auth::user_db db{":memory:"};
		long long     admin{0};
		long long     coach{0};
		long long     student{0};
		long long     mentor{0};
		long long     parent{0};

		content_grant_fixture()
		{
			admin   = make_user(db, "root", auth::role::admin);
			coach   = make_user(db, "cass", auth::role::coach);
			student = make_user(db, "sam", auth::role::student);
			mentor  = make_user(db, "mona", auth::role::mentor);
			parent  = make_user(db, "pat", auth::role::parent);
		}

		auth::capability_set caps_of(long long id)
		{
			auth::session_data session;
			REQUIRE(sign_in_for_test(db, id, session));
			return session.capabilities;
		}
	};
} // namespace

TEST_CASE("a content_drafter session holds draft_content and upload_photos")
{
	content_grant_fixture f;
	for(const auto who: {f.student, f.mentor})
	{
		INFO("account " << who);
		REQUIRE(f.db.set_content_drafter(auth::actor::user(f.admin), who, true));
		const auto caps = f.caps_of(who);
		CHECK(auth::can(caps, auth::capability::draft_content));
		CHECK(auth::can(caps, auth::capability::upload_photos));
	}
}

TEST_CASE("a parent may hold uploading but never drafting")
{
	content_grant_fixture f;
	CHECK_FALSE(f.db.set_content_drafter(auth::actor::user(f.admin), f.parent, true));
	CHECK_FALSE(f.db.find_user_by_id(f.parent)->content_drafter);
	REQUIRE(f.db.set_photo_uploader(auth::actor::user(f.admin), f.parent, true));
	const auto caps = f.caps_of(f.parent);
	CHECK(auth::can(caps, auth::capability::upload_photos));
	CHECK_FALSE(auth::can(caps, auth::capability::draft_content));
}

TEST_CASE("a stored drafting grant on a parent reads false, uploading stays")
{
	const auto   path = unique_temp_db_path("ntr-test-parent-stray-draft");
	temp_db_file guard{path};
	long long    parent = 0;
	{
		auth::user_db db{path.string()};
		parent = make_user(db, "pat", auth::role::parent);
	}
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{session};
		session.execute("update auth_user set photo_uploader = 1, content_drafter = 1");
		t.commit();
	}
	auth::user_db db{path.string()};
	const auto    entry = db.find_user_by_id(parent);
	REQUIRE(entry.has_value());
	CHECK(entry->photo_uploader);
	CHECK_FALSE(entry->content_drafter);
}

TEST_CASE("change_role to parent clears drafting and keeps uploading")
{
	content_grant_fixture f;
	REQUIRE(f.db.set_content_drafter(auth::actor::user(f.admin), f.student, true));
	REQUIRE(f.db.set_photo_uploader(auth::actor::user(f.admin), f.student, true));
	REQUIRE(f.db.change_role(f.student, auth::role::parent, auth::actor::user(f.admin)) == auth::admin_error::none);
	const auto entry = f.db.find_user_by_id(f.student);
	CHECK_FALSE(entry->content_drafter);
	CHECK(entry->photo_uploader);
}

TEST_CASE("a photo_uploader session holds upload_photos only")
{
	content_grant_fixture f;
	REQUIRE(f.db.set_photo_uploader(auth::actor::user(f.admin), f.student, true));
	const auto caps = f.caps_of(f.student);
	CHECK(auth::can(caps, auth::capability::upload_photos));
	CHECK_FALSE(auth::can(caps, auth::capability::draft_content));
}

TEST_CASE("list_users_with_capability refuses upload_photos and draft_content")
{
	content_grant_fixture f;
	CHECK_THROWS_AS(f.db.list_users_with_capability(auth::actor::user(f.admin), auth::capability::upload_photos),
	                std::logic_error);
	CHECK_THROWS_AS(f.db.list_users_with_capability(auth::actor::user(f.admin), auth::capability::draft_content),
	                std::logic_error);
}

TEST_CASE("a stored grant on a coach or admin reads false")
{
	const auto   path = unique_temp_db_path("ntr-test-content-grant-stray");
	temp_db_file guard{path};
	long long    coach = 0;
	long long    admin = 0;
	{
		auth::user_db db{path.string()};
		admin = make_user(db, "root", auth::role::admin);
		coach = make_user(db, "cass", auth::role::coach);
	}
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{session};
		session.execute("update auth_user set photo_uploader = 1, content_drafter = 1");
		t.commit();
	}
	auth::user_db db{path.string()};
	for(const auto who: {coach, admin})
	{
		const auto entry = db.find_user_by_id(who);
		REQUIRE(entry.has_value());
		CHECK_FALSE(entry->photo_uploader);
		CHECK_FALSE(entry->content_drafter);
	}
}

TEST_CASE("set_content_drafter records content_drafter_granted and revoked")
{
	content_grant_fixture f;
	REQUIRE(f.db.set_content_drafter(auth::actor::user(f.admin), f.student, true));
	REQUIRE(f.db.set_content_drafter(auth::actor::user(f.admin), f.student, false));
	REQUIRE(f.db.set_photo_uploader(auth::actor::user(f.admin), f.student, true));
	REQUIRE(f.db.set_photo_uploader(auth::actor::user(f.admin), f.student, false));
	std::vector<std::string> types;
	for(const auto& e: f.db.events_for(f.student))
	{
		types.push_back(e.event_type);
	}
	const auto count = [&types](const char* t) { return std::ranges::count(types, std::string{t}); };
	CHECK(count("content_drafter_granted") == 1);
	CHECK(count("content_drafter_revoked") == 1);
	CHECK(count("photo_uploader_granted") == 1);
	CHECK(count("photo_uploader_revoked") == 1);
}

TEST_CASE("the content grants are refused unless the actor holds manage_users, or the target may hold them")
{
	content_grant_fixture f;
	// A student actor, a coach (holds manage_users: allowed), the system, and an unknown id.
	CHECK_FALSE(f.db.set_content_drafter(auth::actor::user(f.student), f.mentor, true));
	CHECK_FALSE(f.db.set_photo_uploader(auth::actor::user(f.mentor), f.student, true));
	CHECK_FALSE(f.db.set_content_drafter(auth::actor::user(f.parent), f.parent, true));
	CHECK_FALSE(f.db.set_content_drafter(auth::actor::system(), f.student, true));
	CHECK_FALSE(f.db.find_user_by_id(f.student)->content_drafter);
	CHECK(f.db.set_content_drafter(auth::actor::user(f.coach), f.student, true));

	// Not on a coach or an admin, nor an unknown account.
	CHECK_FALSE(f.db.set_content_drafter(auth::actor::user(f.admin), f.coach, true));
	CHECK_FALSE(f.db.set_photo_uploader(auth::actor::user(f.admin), f.admin, true));
	CHECK_FALSE(f.db.set_photo_uploader(auth::actor::user(f.admin), 99999, true));
}

TEST_CASE("changing a student to coach clears both grants and records the revocations")
{
	content_grant_fixture f;
	REQUIRE(f.db.set_content_drafter(auth::actor::user(f.admin), f.student, true));
	REQUIRE(f.db.set_photo_uploader(auth::actor::user(f.admin), f.student, true));
	REQUIRE(f.db.change_role(f.student, auth::role::coach, auth::actor::user(f.admin)) == auth::admin_error::none);
	REQUIRE(f.db.change_role(f.student, auth::role::mentor, auth::actor::user(f.admin)) == auth::admin_error::none);
	const auto entry = f.db.find_user_by_id(f.student);
	REQUIRE(entry.has_value());
	CHECK_FALSE(entry->photo_uploader);
	CHECK_FALSE(entry->content_drafter);
	std::vector<std::string> types;
	for(const auto& e: f.db.events_for(f.student))
	{
		types.push_back(e.event_type);
	}
	CHECK(std::ranges::count(types, std::string{"content_drafter_revoked"}) == 1);
	CHECK(std::ranges::count(types, std::string{"photo_uploader_revoked"}) == 1);
}

TEST_CASE("changing a student to a mentor keeps both grants")
{
	content_grant_fixture f;
	REQUIRE(f.db.set_content_drafter(auth::actor::user(f.admin), f.student, true));
	REQUIRE(f.db.change_role(f.student, auth::role::mentor, auth::actor::user(f.admin)) == auth::admin_error::none);
	CHECK(f.db.find_user_by_id(f.student)->content_drafter);
}

// ── Display names and the two grants (accounts names and task grant spec) ──

namespace
{
	struct name_fixture
	{
		auth::user_db db{":memory:"};
		long long     admin{0};
		long long     coach{0};
		long long     sam{0};
		long long     bob{0};
		long long     mentor{0};
		long long     parent{0};

		name_fixture()
		{
			admin  = named_user("root", "Root Admin", auth::role::admin);
			coach  = named_user("cass", "Coach Rivera", auth::role::coach);
			sam    = named_user("sam", "Sam Lee", auth::role::student);
			bob    = named_user("bob", "Bob Okafor", auth::role::student);
			mentor = named_user("mona", "Mona Park", auth::role::mentor);
			parent = named_user("pat", "Pat Lee", auth::role::parent);
		}

		long long named_user(const std::string& username, const std::string& name, auth::role r)
		{
			const auto created = db.create_user(username, name, r, auth::actor::system());
			REQUIRE(created.has_value());
			return created->user_id;
		}

		std::string name_of(long long id)
		{
			const auto entry = db.find_user_by_id(id);
			REQUIRE(entry.has_value());
			return entry->display_name;
		}

		auth::capability_set caps_of(long long id)
		{
			auth::session_data session;
			REQUIRE(sign_in_for_test(db, id, session));
			return session.capabilities;
		}

		std::vector<std::string> events_of(long long id)
		{
			std::vector<std::string> types;
			for(const auto& e: db.events_for(id))
			{
				types.push_back(e.event_type);
			}
			return types;
		}
	};
} // namespace

TEST_CASE("two accounts cannot share a key")
{
	name_fixture f;
	const auto   refused = f.db.set_display_name(auth::actor::user(f.coach), f.bob, "sam lee");
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error() == "That name is already in use. Choose another.");
	CHECK(f.name_of(f.bob) == "Bob Okafor");
	CHECK(f.db.name_history(f.bob).empty());

	// The refused write left nothing queued: the next change is the only one.
	REQUIRE(f.db.set_display_name(auth::actor::user(f.coach), f.bob, "Bobby").has_value());
	CHECK(f.name_of(f.bob) == "Bobby");
	CHECK(f.name_of(f.sam) == "Sam Lee");
	const auto history = f.db.name_history(f.bob);
	REQUIRE(history.size() == 1);
	CHECK(history.front().new_name == "Bobby");
}

TEST_CASE("a self change to one's own name in another case is allowed")
{
	name_fixture f;
	REQUIRE(f.db.set_display_name(auth::actor::user(f.sam), f.sam, "sam lee").has_value());
	CHECK(f.name_of(f.sam) == "sam lee");
}

TEST_CASE("create_user normalizes the name, refuses a bad one, and refuses a taken one")
{
	name_fixture f;
	const auto   ada = f.db.create_user("ada", "  Ada \t Lovelace ", auth::role::student, auth::actor::system());
	REQUIRE(ada.has_value());
	CHECK(f.name_of(ada->user_id) == "Ada Lovelace");

	const auto count = f.db.user_count();
	const auto bad   = f.db.create_user("evil", "a@b", auth::role::student, auth::actor::system());
	REQUIRE_FALSE(bad.has_value());
	CHECK(bad.error() == auth::create_error::invalid_display_name);
	CHECK(bad.error().sentence == *auth::display_name_refusal("a@b"));

	const auto taken = f.db.create_user("sam2", "SAM LEE", auth::role::student, auth::actor::system());
	REQUIRE_FALSE(taken.has_value());
	CHECK(taken.error() == auth::create_error::display_name_taken);
	CHECK(taken.error().sentence == "That name is already in use. Choose another.");
	CHECK(f.db.user_count() == count);
	CHECK_FALSE(f.db.find_user("sam2").has_value());

	// Nothing of the refused account is left queued for the next write.
	REQUIRE(f.db.create_user("sam3", "Sam Three", auth::role::student, auth::actor::system()).has_value());
	CHECK(f.db.user_count() == count + 1);
	CHECK_FALSE(f.db.find_user("sam2").has_value());
}

TEST_CASE("a self change without the permission is refused")
{
	name_fixture f;
	REQUIRE(f.db.set_name_self_service(auth::actor::user(f.coach), f.sam, false));
	const auto refused = f.db.set_display_name(auth::actor::user(f.sam), f.sam, "Samwise");
	REQUIRE_FALSE(refused.has_value());
	CHECK_FALSE(refused.error().empty());
	CHECK(f.name_of(f.sam) == "Sam Lee");
	CHECK(f.db.name_history(f.sam).empty());

	// Given back, it works.
	REQUIRE(f.db.set_name_self_service(auth::actor::user(f.coach), f.sam, true));
	REQUIRE(f.db.set_display_name(auth::actor::user(f.sam), f.sam, "Samwise").has_value());
	CHECK(f.name_of(f.sam) == "Samwise");
}

TEST_CASE("a coach may change anyone's name, permission or not")
{
	name_fixture f;
	REQUIRE(f.db.set_name_self_service(auth::actor::user(f.coach), f.sam, false));
	REQUIRE(f.db.set_display_name(auth::actor::user(f.coach), f.sam, "Samwise").has_value());
	CHECK(f.name_of(f.sam) == "Samwise");
	REQUIRE(f.db.set_display_name(auth::actor::user(f.coach), f.mentor, "Mona P.").has_value());
	CHECK(f.name_of(f.mentor) == "Mona P.");

	// Anyone without manage_users may not change someone else's.
	CHECK_FALSE(f.db.set_display_name(auth::actor::user(f.bob), f.mentor, "Hacked").has_value());
	CHECK_FALSE(f.db.set_display_name(auth::actor::user(f.mentor), f.bob, "Hacked").has_value());
	CHECK(f.name_of(f.mentor) == "Mona P.");
	CHECK(f.name_of(f.bob) == "Bob Okafor");

	// An unknown account.
	CHECK_FALSE(f.db.set_display_name(auth::actor::user(f.coach), 99999, "Nobody").has_value());
}

TEST_CASE("a refused name is refused with its sentence")
{
	name_fixture f;
	const auto   refused = f.db.set_display_name(auth::actor::user(f.sam), f.sam, "Sam​Lee");
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error() == *auth::display_name_refusal("Sam​Lee"));
	CHECK(f.name_of(f.sam) == "Sam Lee");
}

TEST_CASE("each change writes one history row with actor and old and new names")
{
	name_fixture f;
	// A save answers the name as stored.
	const auto stored = f.db.set_display_name(auth::actor::user(f.sam), f.sam, "  Samwise  ");
	REQUIRE(stored.has_value());
	CHECK(*stored == "Samwise");
	REQUIRE(f.db.set_display_name(auth::actor::user(f.coach), f.sam, "Sam Gamgee").has_value());

	const auto history = f.db.name_history(f.sam);
	REQUIRE(history.size() == 2);
	// Newest first.
	CHECK(history[0].subject_id == f.sam);
	CHECK(history[0].actor_id == f.coach);
	CHECK(history[0].old_name == "Samwise");
	CHECK(history[0].new_name == "Sam Gamgee");
	CHECK(history[0].at.isValid());
	CHECK(history[1].actor_id == f.sam);
	CHECK(history[1].old_name == "Sam Lee");
	CHECK(history[1].new_name == "Samwise");

	CHECK(f.db.name_history(f.bob).empty());
}

TEST_CASE("an unchanged name writes no row")
{
	name_fixture f;
	REQUIRE(f.db.set_display_name(auth::actor::user(f.sam), f.sam, "Sam Lee").has_value());
	const auto unchanged = f.db.set_display_name(auth::actor::user(f.coach), f.sam, "  Sam   Lee ");
	REQUIRE(unchanged.has_value());
	CHECK(*unchanged == "Sam Lee");
	CHECK(f.db.name_history(f.sam).empty());
}

TEST_CASE("the account deletion removes the subject's history rows")
{
	name_fixture f;
	REQUIRE(f.db.set_display_name(auth::actor::user(f.sam), f.sam, "Samwise").has_value());
	// Sam as an actor on Bob's history: that row is Bob's, and stays.
	REQUIRE(f.db.set_display_name(auth::actor::user(f.coach), f.bob, "Bobby").has_value());
	REQUIRE(f.db.name_history(f.sam).size() == 1);
	REQUIRE(f.db.remove_user(f.sam, auth::actor::user(f.coach)) == auth::admin_error::none);
	CHECK(f.db.name_history(f.sam).empty());
	CHECK(f.db.name_history(f.bob).size() == 1);

	// The freed name is free again.
	REQUIRE(f.db.set_display_name(auth::actor::user(f.coach), f.bob, "Samwise").has_value());
}

TEST_CASE("the name permission is refused on one's own account, and needs manage_users")
{
	name_fixture f;
	CHECK_FALSE(f.db.set_name_self_service(auth::actor::user(f.coach), f.coach, false));
	CHECK_FALSE(f.db.set_name_self_service(auth::actor::user(f.sam), f.bob, false));
	CHECK_FALSE(f.db.set_name_self_service(auth::actor::user(f.coach), 99999, false));
	CHECK(f.db.find_user_by_id(f.coach)->name_self_service);
	CHECK(f.db.find_user_by_id(f.bob)->name_self_service);

	// Any other role, coach and parent included.
	CHECK(f.db.set_name_self_service(auth::actor::user(f.admin), f.coach, false));
	CHECK(f.db.set_name_self_service(auth::actor::user(f.coach), f.parent, false));
	CHECK_FALSE(f.db.find_user_by_id(f.coach)->name_self_service);
	CHECK_FALSE(f.db.find_user_by_id(f.parent)->name_self_service);
}

TEST_CASE("task_creator cannot be granted to a parent or coach")
{
	name_fixture f;
	CHECK_FALSE(f.db.set_task_creator(auth::actor::user(f.admin), f.parent, true));
	CHECK_FALSE(f.db.set_task_creator(auth::actor::user(f.admin), f.coach, true));
	CHECK_FALSE(f.db.set_task_creator(auth::actor::user(f.coach), f.admin, true));
	CHECK_FALSE(f.db.find_user_by_id(f.parent)->task_creator);

	// A student and a mentor may hold it, given by someone holding manage_users.
	CHECK_FALSE(f.db.set_task_creator(auth::actor::user(f.bob), f.sam, true));
	CHECK(f.db.set_task_creator(auth::actor::user(f.coach), f.sam, true));
	CHECK(f.db.set_task_creator(auth::actor::user(f.coach), f.mentor, true));
	CHECK(f.db.find_user_by_id(f.sam)->task_creator);
	CHECK(f.db.find_user_by_id(f.mentor)->task_creator);
}

TEST_CASE("change_role to parent clears task_creator")
{
	name_fixture f;
	REQUIRE(f.db.set_task_creator(auth::actor::user(f.coach), f.sam, true));
	REQUIRE(f.db.change_role(f.sam, auth::role::mentor, auth::actor::user(f.coach)) == auth::admin_error::none);
	CHECK(f.db.find_user_by_id(f.sam)->task_creator);
	REQUIRE(f.db.change_role(f.sam, auth::role::parent, auth::actor::user(f.coach)) == auth::admin_error::none);
	CHECK_FALSE(f.db.find_user_by_id(f.sam)->task_creator);
	// Removed, not hidden: back to student, it is not restored.
	REQUIRE(f.db.change_role(f.sam, auth::role::student, auth::actor::user(f.coach)) == auth::admin_error::none);
	CHECK_FALSE(f.db.find_user_by_id(f.sam)->task_creator);
	CHECK(std::ranges::count(f.events_of(f.sam), std::string{"task_grant_removed"}) == 1);
}

TEST_CASE("the session holds change_own_name by default and create_tasks only when granted")
{
	name_fixture f;
	for(const auto who: {f.admin, f.coach, f.sam, f.mentor, f.parent})
	{
		INFO("account " << who);
		const auto caps = f.caps_of(who);
		CHECK(auth::can(caps, auth::capability::change_own_name));
		CHECK_FALSE(auth::can(caps, auth::capability::create_tasks));
	}

	REQUIRE(f.db.set_task_creator(auth::actor::user(f.coach), f.sam, true));
	CHECK(auth::can(f.caps_of(f.sam), auth::capability::create_tasks));

	REQUIRE(f.db.set_name_self_service(auth::actor::user(f.coach), f.sam, false));
	CHECK_FALSE(auth::can(f.caps_of(f.sam), auth::capability::change_own_name));

	// An open tab loses it at its next refresh.
	auth::session_data open;
	REQUIRE(sign_in_for_test(f.db, f.sam, open));
	REQUIRE(f.db.set_task_creator(auth::actor::user(f.coach), f.sam, false));
	REQUIRE(f.db.refresh_session(open) == auth::refresh_result::refreshed);
	CHECK_FALSE(auth::can(open.capabilities, auth::capability::create_tasks));
}

TEST_CASE("giving and removing the two grants records auth events")
{
	name_fixture f;
	REQUIRE(f.db.set_name_self_service(auth::actor::user(f.coach), f.sam, false));
	REQUIRE(f.db.set_name_self_service(auth::actor::user(f.coach), f.sam, true));
	// Setting what is already there records nothing.
	REQUIRE(f.db.set_name_self_service(auth::actor::user(f.coach), f.sam, true));
	REQUIRE(f.db.set_task_creator(auth::actor::user(f.coach), f.sam, true));
	REQUIRE(f.db.set_task_creator(auth::actor::user(f.coach), f.sam, false));
	const auto types = f.events_of(f.sam);
	const auto count = [&types](const char* t) { return std::ranges::count(types, std::string{t}); };
	CHECK(count("name_permission_removed") == 1);
	CHECK(count("name_permission_given") == 1);
	CHECK(count("task_grant_given") == 1);
	CHECK(count("task_grant_removed") == 1);
}

TEST_CASE("list_users_with_capability refuses change_own_name and create_tasks")
{
	name_fixture f;
	CHECK_THROWS_AS(f.db.list_users_with_capability(auth::actor::user(f.admin), auth::capability::change_own_name),
	                std::logic_error);
	CHECK_THROWS_AS(f.db.list_users_with_capability(auth::actor::user(f.admin), auth::capability::create_tasks),
	                std::logic_error);
}

// ── Choosing a name when claiming an account ──

namespace
{
	// A student made for a claim, with the token kept.
	struct claim_name_fixture: name_fixture
	{
		long long   zoe{0};
		std::string token;

		claim_name_fixture()
		{
			const auto created = db.create_user("zoe", "Zoe Grant", auth::role::student, auth::actor::system());
			REQUIRE(created.has_value());
			zoe   = created->user_id;
			token = created->claim_token;
		}
	};
} // namespace

TEST_CASE("redeem_claim with no name, a blank one or the same one keeps the name and writes no history")
{
	for(const std::optional<std::string> typed:
	    {std::optional<std::string>{}, std::optional<std::string>{""}, std::optional<std::string>{"   "},
	     std::optional<std::string>{"  Zoe   Grant "}})
	{
		claim_name_fixture f;
		const auto         result = f.db.redeem_claim(f.token, "a-fine-passphrase", typed);
		CHECK(result.error == auth::claim_error::none);
		CHECK(f.name_of(f.zoe) == "Zoe Grant");
		CHECK(f.db.name_history(f.zoe).empty());
		CHECK(f.db.has_usable_credential(f.zoe));
	}
}

TEST_CASE("redeem_claim with a changed name stores it and records the account as its own actor")
{
	claim_name_fixture f;
	const auto         result = f.db.redeem_claim(f.token, "a-fine-passphrase", std::string{"  Zo   Grant "});
	REQUIRE(result.error == auth::claim_error::none);
	CHECK(f.name_of(f.zoe) == "Zo Grant");
	CHECK(f.db.has_usable_credential(f.zoe));
	CHECK_FALSE(f.db.claim_token_user(f.token).has_value());

	const auto history = f.db.name_history(f.zoe);
	REQUIRE(history.size() == 1);
	CHECK(history.front().actor_id == f.zoe);
	CHECK(history.front().old_name == "Zoe Grant");
	CHECK(history.front().new_name == "Zo Grant");
}

TEST_CASE("redeem_claim with a refused name refuses the claim and spends nothing")
{
	SECTION("a name the rules refuse")
	{
		claim_name_fixture f;
		const auto         result = f.db.redeem_claim(f.token, "a-fine-passphrase", std::string{"zoe@example.org"});
		CHECK(result.error == auth::claim_error::name_refused);
		CHECK(result.sentence == "A name cannot contain @.");
		CHECK(f.db.claim_token_user(f.token) == f.zoe);
		CHECK_FALSE(f.db.has_usable_credential(f.zoe));
		CHECK(f.name_of(f.zoe) == "Zoe Grant");
		CHECK(f.db.name_history(f.zoe).empty());
		const auto events = f.events_of(f.zoe);
		CHECK(std::ranges::find(events, "claimed") == events.end());
	}
	SECTION("a name another account holds, whatever its case")
	{
		claim_name_fixture f;
		const auto         result = f.db.redeem_claim(f.token, "a-fine-passphrase", std::string{"sam LEE"});
		CHECK(result.error == auth::claim_error::name_refused);
		CHECK(result.sentence == "That name is already in use. Choose another.");
		CHECK(f.db.claim_token_user(f.token) == f.zoe);
		CHECK_FALSE(f.db.has_usable_credential(f.zoe));
		CHECK(f.name_of(f.zoe) == "Zoe Grant");
		CHECK(f.db.name_history(f.zoe).empty());

		// Nothing of the refused write was left queued: the same link, with
		// another name, claims, and only that change is recorded.
		const auto again = f.db.redeem_claim(f.token, "a-fine-passphrase", std::string{"Zoe G"});
		REQUIRE(again.error == auth::claim_error::none);
		CHECK(f.name_of(f.zoe) == "Zoe G");
		CHECK(f.name_of(f.sam) == "Sam Lee");
		REQUIRE(f.db.name_history(f.zoe).size() == 1);
		CHECK(f.db.has_usable_credential(f.zoe));
	}
}

TEST_CASE("redeem_claim refuses a changed name from an account without change_own_name")
{
	claim_name_fixture f;
	REQUIRE(f.db.set_name_self_service(auth::actor::user(f.coach), f.zoe, false));

	const auto refused = f.db.redeem_claim(f.token, "a-fine-passphrase", std::string{"Zo Grant"});
	CHECK(refused.error == auth::claim_error::name_refused);
	CHECK(refused.sentence == "Your name can be changed by a coach.");
	CHECK(f.db.claim_token_user(f.token) == f.zoe);
	CHECK(f.name_of(f.zoe) == "Zoe Grant");

	// The name as it is still claims.
	CHECK(f.db.redeem_claim(f.token, "a-fine-passphrase", std::string{"Zoe Grant"}).error ==
	      auth::claim_error::none);
}

TEST_CASE("redeem_claim with a weak password still says what is wrong with the name")
{
	claim_name_fixture f;

	const auto with_at = f.db.redeem_claim(f.token, "short", std::string{"zoe@example.org"});
	CHECK(with_at.error == auth::claim_error::weak_password);
	CHECK(with_at.problem == auth::password_problem::too_short);
	CHECK(with_at.sentence == "A name cannot contain @.");

	const auto taken = f.db.redeem_claim(f.token, "short", std::string{"sam LEE"});
	CHECK(taken.error == auth::claim_error::weak_password);
	CHECK(taken.sentence == auth::display_name_taken_sentence);

	const auto fine = f.db.redeem_claim(f.token, "short", std::string{"Zo Grant"});
	CHECK(fine.error == auth::claim_error::weak_password);
	CHECK(fine.sentence.empty());

	CHECK(f.db.claim_token_user(f.token) == f.zoe);
	CHECK(f.name_of(f.zoe) == "Zoe Grant");
	CHECK(f.db.name_history(f.zoe).empty());
}

TEST_CASE("each user_db keeps its own removal hooks on a shared connection", "[shared_connection]")
{
	// Two user_dbs on one file and one thread borrow one connection
	// (db/shared_connection.hpp), but the hooks a session installed are its
	// own: a removal through b never runs a's.
	const auto    path = test_support::unique_temp_path("user-db-own-hooks").string() + ".sqlite3";
	auth::user_db a{path};
	auth::user_db b{path};
	int           a_heard{0};
	a.add_removal_hook([&](long long, Wt::Dbo::Session&) { ++a_heard; });

	const auto admin  = b.create_user("root", "Root", auth::role::admin, auth::actor::system());
	const auto leaver = b.create_user("leaver", "Leaver", auth::role::mentor, auth::actor::system());
	REQUIRE(admin.has_value());
	REQUIRE(leaver.has_value());
	REQUIRE(b.remove_user(leaver->user_id, auth::actor::user(admin->user_id)) == auth::admin_error::none);
	CHECK(a_heard == 0);
	CHECK(&a.session_for_test() == &b.session_for_test());
}

TEST_CASE("a read-only user_db and a full one do not share a session", "[shared_connection]")
{
	const auto    path = test_support::unique_temp_path("user-db-read-only-own").string() + ".sqlite3";
	auth::user_db full{path};
	auth::user_db reader{path, auth::read_only_session_lookup};
	CHECK(&full.session_for_test() != &reader.session_for_test());
	auth::user_db second{path};
	CHECK(&full.session_for_test() == &second.session_for_test());
}
