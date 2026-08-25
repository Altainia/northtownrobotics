// test_task_digest_source — the adapter that decides who a daily task digest
// is actually built for.
//
// Both of its gates are egress checks, so neither is a nicety: an address that
// was never proved, and a role that no longer holds use_task_board. The second
// is the one nothing else catches — change_role purges neither the digest
// preference nor the watches, so a demoted member keeps their opt-in and keeps
// matching digest_candidates() forever.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
#include <thread>

#include "auth/user_db.hpp"
#include "tasks/digest_source.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	// An admin to act as, since create_user and change_role both re-read the
	// actor's authority from their row rather than trusting a caller.
	long long make_admin(auth::user_db& users)
	{
		const auto created = users.create_user("root", "Root", auth::role::admin, 0);
		REQUIRE(created.has_value());
		return created->user_id;
	}

	long long make_member(auth::user_db&     users,
	                      const std::string& username,
	                      const std::string& display_name,
	                      auth::role         user_role,
	                      long long          admin_id)
	{
		const auto created = users.create_user(username, display_name, user_role, admin_id);
		REQUIRE(created.has_value());
		return created->user_id;
	}

	// The whole verification dance, because verified_email() answers for
	// nothing less — set_email always leaves an address unproved.
	void verify_address(auth::user_db& users, long long user_id, const std::string& address)
	{
		REQUIRE(users.set_email(user_id, address, user_id) == auth::email_error::none);
		const auto token = users.mint_verification_token(user_id, user_id, address);
		REQUIRE(token.has_value());
		REQUIRE(users.redeem_verification(*token));
	}

	// Opted in, watching a task, and with something on it they have not read.
	void opt_in_with_unread(tasks::task_db& board, long long user_id, long long author_id)
	{
		tasks::user_prefs_entry prefs;
		prefs.digest_at_minutes = 8 * 60;
		board.set_prefs(user_id, prefs);

		const auto task_id = board.create_task(minimal_task("Chassis mount"), author_id);
		board.set_watching(user_id, task_id, true);

		// set_watching seeds a read mark at "now" (task_db_collab.cpp), and
		// WDateTime here is second resolution — a comment landing in the SAME
		// second as the seed reads as history that predates the watch, and is
		// wrongly excluded. The same wait test_task_notifications.cpp takes.
		std::this_thread::sleep_for(std::chrono::milliseconds(1100));
		REQUIRE(board.post_comment(task_id, author_id, "starting on this", {}) != 0);
		REQUIRE(!board.unread_for(user_id, 0).empty());
	}
} // namespace

TEST_CASE("an opted-in member with a verified address and the board is a recipient",
          "[task_digest_source]")
{
	// The positive control. Without it, a guard that rejected EVERYONE would
	// pass every other case in this file.
	temp_db        file{"tasks-digest-source-ok"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::student, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);

	const auto recipients = tasks::digest_recipients(board, users);
	REQUIRE(recipients.size() == 1);
	CHECK(recipients[0].address == "ada@example.org");
	CHECK(recipients[0].digest_at_minutes == 8 * 60);
	REQUIRE(recipients[0].items.size() == 1);
	CHECK(recipients[0].items[0].task_title == "Chassis mount");
	CHECK(recipients[0].items[0].actor_name == "Root");
}

TEST_CASE("a member whose role no longer holds use_task_board is sent nothing",
          "[task_digest_source]")
{
	// The concrete case: a student moved to parent. role::parent holds no
	// capabilities at all, and change_role purges neither the digest
	// preference nor the watches — so they remain a digest_candidate with
	// unread activity and a verified address, and only this gate stops a
	// daily mail of task titles, actor names and event kinds for a board
	// that now 404s them.
	temp_db        file{"tasks-digest-source-demoted"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::student, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);
	REQUIRE(tasks::digest_recipients(board, users).size() == 1);

	REQUIRE(users.change_role(ada, auth::role::parent, admin) == auth::admin_error::none);

	// Everything that made them a candidate survives the demotion — which is
	// precisely why the capability has to be re-read here.
	REQUIRE(board.digest_candidates().size() == 1);
	REQUIRE(users.verified_email(ada).has_value());
	REQUIRE(!board.unread_for(ada, 0).empty());

	CHECK(tasks::digest_recipients(board, users).empty());
}

TEST_CASE("a member whose address was never verified is sent nothing", "[task_digest_source]")
{
	// set_email leaves an address UNVERIFIED, and unverified is the same
	// answer as absent everywhere a sender asks.
	temp_db        file{"tasks-digest-source-unverified"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::student, admin);
	REQUIRE(users.set_email(ada, "ada@example.org", ada) == auth::email_error::none);
	opt_in_with_unread(board, ada, admin);

	CHECK(tasks::digest_recipients(board, users).empty());
}

TEST_CASE("a candidate whose account is gone is sent nothing", "[task_digest_source]")
{
	// A prefs row outlives the account: remove_user drops the user row, its
	// sessions and its claim tokens, and nothing in tasks/ hears about it.
	temp_db        file{"tasks-digest-source-removed"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::student, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);
	REQUIRE(users.remove_user(ada, admin) == auth::admin_error::none);

	REQUIRE(board.digest_candidates().size() == 1);
	CHECK(tasks::digest_recipients(board, users).empty());
}
