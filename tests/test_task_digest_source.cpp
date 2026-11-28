// test_task_digest_source — the adapter that decides who a daily task digest
// is actually built for.
//
// Both of its gates are egress checks, so neither is a nicety: an address that
// was never proved, and a role that no longer holds use_task_board. The second
// is the one nothing else catches — change_role purges neither the digest
// preference nor the watches, so a demoted member keeps their opt-in and keeps
// matching digest_candidates() forever.
#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <chrono>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

#include "auth/user_db.hpp"
#include "tasks/digest_source.hpp"
#include "tasks/task.hpp"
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
	// Returns the id of the unread comment, which the corruption helper below
	// needs.
	long long opt_in_with_unread(tasks::task_db& board, long long user_id, long long author_id)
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
		const auto comment_id = board.post_comment(task_id, author_id, "starting on this", {});
		REQUIRE(comment_id != 0);
		REQUIRE(!board.unread_for(user_id, 0).empty());
		return comment_id;
	}

	// The due-predicate every case that is not ABOUT dueness passes in: yes to
	// everybody, so those cases keep testing the gate they are named for.
	// mail::service's real one reads a watermark row and the clock, neither of
	// which exists in this file.
	const mail::digest_due_predicate always_due = [](const std::string&, int) { return true; };

	const mail::digest_due_predicate never_due = [](const std::string&, int) { return false; };

	// Records what the source asked about, so a test can pin WHEN it was
	// asked as well as what came back. `answer` is what every call returns.
	struct recording_predicate
	{
		std::vector<std::pair<std::string, int>> calls;
		bool                                     answer{true};

		mail::digest_due_predicate as_predicate()
		{
			return [this](const std::string& address, int digest_at_minutes) {
				calls.emplace_back(address, digest_at_minutes);
				return answer;
			};
		}
	};

	// Corrupts ONE member's unread scan, and only that one.
	//
	// Nothing in digest_recipients can be made to fail from the outside — the
	// two gates it applies are answers, not errors. So the failure is injected
	// where a per-member failure actually lives: unread_for() resolves
	// "was this comment a mention of me?" through
	// find<task_mention_record>().where("comment_id = ? and user_id = ?")
	// .resultValue(), and task_mention is the one collaboration table with no
	// unique index on that pair (task_db.cpp creates them for task_watch,
	// task_read_mark and task_user_prefs, and none for task_mention). Two rows
	// for the same pair therefore make resultValue() throw
	// NoUniqueResultException — a real database anomaly, scoped to whichever
	// member the rows name, which is exactly the shape the per-candidate try
	// exists for.
	void duplicate_mention_rows(const std::string& db_path, long long comment_id, long long user_id)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
		session.mapClass<tasks::task_mention_record>("task_mention");

		Wt::Dbo::Transaction t{session};
		for(int i = 0; i < 2; ++i)
		{
			auto row        = std::make_unique<tasks::task_mention_record>();
			row->comment_id = comment_id;
			row->user_id    = user_id;
			session.add(std::move(row));
		}
		t.commit();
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

	const auto recipients = tasks::digest_recipients(board, users, always_due);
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
	REQUIRE(tasks::digest_recipients(board, users, always_due).size() == 1);

	REQUIRE(users.change_role(ada, auth::role::parent, admin) == auth::admin_error::none);

	// Everything that made them a candidate survives the demotion — which is
	// precisely why the capability has to be re-read here.
	REQUIRE(board.digest_candidates().size() == 1);
	REQUIRE(users.verified_email(ada).has_value());
	REQUIRE(!board.unread_for(ada, 0).empty());

	CHECK(tasks::digest_recipients(board, users, always_due).empty());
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

	CHECK(tasks::digest_recipients(board, users, always_due).empty());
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
	CHECK(tasks::digest_recipients(board, users, always_due).empty());
}

TEST_CASE("one member's bad row does not cost everybody else their digest",
          "[task_digest_source]")
{
	// docs/known-issues.md promises that "one bad address or one corrupt row
	// must not stop everybody after it in the list from being mailed". The
	// per-recipient try in mail_service.cpp cannot deliver that on its own: it
	// wraps the watermark read, the compose and the enqueue, all of which
	// operate on an ALREADY-BUILT list. Every fallible per-member call —
	// find_user_by_id, verified_email, unread_for — happens here instead, so
	// without a try inside this loop one throwing row aborts the whole list
	// and nobody is mailed at all, that tick or any tick after it.
	temp_db        file{"tasks-digest-source-one-bad-row"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);

	// Ada first, so she is ahead of Bob in digest_candidates() — which has no
	// orderBy and so comes back in insertion order.
	const auto ada = make_member(users, "ada", "Ada", auth::role::student, admin);
	verify_address(users, ada, "ada@example.org");
	const auto ada_comment = opt_in_with_unread(board, ada, admin);

	const auto bob = make_member(users, "bob", "Bob", auth::role::student, admin);
	verify_address(users, bob, "bob@example.org");
	opt_in_with_unread(board, bob, admin);

	REQUIRE(tasks::digest_recipients(board, users, always_due).size() == 2);

	duplicate_mention_rows(file.path(), ada_comment, ada);
	// The injection is real: the call the loop makes for Ada now throws.
	REQUIRE_THROWS(board.unread_for(ada, 0));

	// The failure is logged, not thrown; keep it out of the test's output.
	std::ostringstream captured;
	auto* const        old_buf = std::cerr.rdbuf(captured.rdbuf());
	std::vector<mail::task_digest_recipient> recipients;
	CHECK_NOTHROW(recipients = tasks::digest_recipients(board, users, always_due));
	std::cerr.rdbuf(old_buf);

	// Ada's digest is the only casualty.
	REQUIRE(recipients.size() == 1);
	CHECK(recipients[0].address == "bob@example.org");
	CHECK(recipients[0].items.size() == 1);
	CHECK(captured.str().find("task digest") != std::string::npos);
}

TEST_CASE("a candidate who is not due is never scanned at all", "[task_digest_source]")
{
	// The whole point of passing the predicate IN rather than filtering the
	// finished list. unread_for() is a watch-list query plus four per watched
	// task plus a mention lookup per surviving comment, and on 95 of the day's
	// 96 ticks it is thrown away.
	//
	// "Never scanned" is read the only way it can be from the outside: Ada's
	// mention rows are duplicated, so unread_for() THROWS for her. If the due
	// check ran after the scan the way it used to, that throw would be caught
	// and logged by the per-candidate try. Nothing is logged, so nothing was
	// scanned.
	temp_db        file{"tasks-digest-source-not-due-unscanned"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::student, admin);
	verify_address(users, ada, "ada@example.org");
	const auto ada_comment = opt_in_with_unread(board, ada, admin);

	duplicate_mention_rows(file.path(), ada_comment, ada);
	REQUIRE_THROWS(board.unread_for(ada, 0));

	std::ostringstream captured;
	auto* const        old_buf = std::cerr.rdbuf(captured.rdbuf());
	std::vector<mail::task_digest_recipient> recipients;
	CHECK_NOTHROW(recipients = tasks::digest_recipients(board, users, never_due));
	std::cerr.rdbuf(old_buf);

	CHECK(recipients.empty());
	// Nothing failed, because nothing was attempted.
	CHECK(captured.str().empty());
}

TEST_CASE("the predicate is asked with the member's verified address and chosen time",
          "[task_digest_source]")
{
	// mail's watermark rows are keyed by ADDRESS, so a predicate handed a user
	// id, or an unverified address, or the wrong minute would look up the
	// wrong row and answer a question about somebody else.
	temp_db        file{"tasks-digest-source-predicate-args"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::student, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);

	recording_predicate asked;
	const auto recipients = tasks::digest_recipients(board, users, asked.as_predicate());

	REQUIRE(asked.calls.size() == 1);
	CHECK(asked.calls[0].first == "ada@example.org");
	CHECK(asked.calls[0].second == 8 * 60);
	CHECK(recipients.size() == 1);
}

TEST_CASE("a candidate the capability gate rejects is never asked about at all",
          "[task_digest_source]")
{
	// Ordering, not politeness: the predicate is asked AFTER the role gate.
	// Asking first would put a demoted member's address to mail's watermark
	// table, and — since a "yes" would then be followed by the capability
	// check anyway — buy nothing for the row read it costs.
	temp_db        file{"tasks-digest-source-predicate-after-role"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::student, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);
	REQUIRE(users.change_role(ada, auth::role::parent, admin) == auth::admin_error::none);

	recording_predicate asked;
	CHECK(tasks::digest_recipients(board, users, asked.as_predicate()).empty());
	CHECK(asked.calls.empty());
}

TEST_CASE("a candidate with no verified address is never asked about at all",
          "[task_digest_source]")
{
	// The other half of the ordering: the predicate needs a real address to
	// key on, so it cannot be asked before verified_email() has answered. An
	// unverified address must never reach it — it is the key a watermark row
	// would be written under.
	temp_db        file{"tasks-digest-source-predicate-after-address"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::student, admin);
	REQUIRE(users.set_email(ada, "ada@example.org", ada) == auth::email_error::none);
	opt_in_with_unread(board, ada, admin);

	recording_predicate asked;
	CHECK(tasks::digest_recipients(board, users, asked.as_predicate()).empty());
	CHECK(asked.calls.empty());
}

TEST_CASE("a throwing predicate costs one member their digest, not the list",
          "[task_digest_source]")
{
	// The predicate reads mail's watermark row through resultValue(), which
	// throws on a duplicate — a real anomaly the outbox has no unique index
	// against (see tests/test_mail_service.cpp's duplicate_watermark_rows).
	// That read used to happen in mail_service, outside this loop; moving the
	// question in here means it must be inside the per-candidate try, or one
	// corrupt row stops the whole board being mailed.
	temp_db        file{"tasks-digest-source-predicate-throws"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);

	// Ada first, so she is ahead of Bob in digest_candidates(), which has no
	// orderBy and so comes back in insertion order.
	const auto ada = make_member(users, "ada", "Ada", auth::role::student, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);

	const auto bob = make_member(users, "bob", "Bob", auth::role::student, admin);
	verify_address(users, bob, "bob@example.org");
	opt_in_with_unread(board, bob, admin);

	const mail::digest_due_predicate throws_for_ada = [](const std::string& address, int) {
		if(address == "ada@example.org")
		{
			throw std::runtime_error{"duplicate watermark row"};
		}
		return true;
	};

	std::ostringstream captured;
	auto* const        old_buf = std::cerr.rdbuf(captured.rdbuf());
	std::vector<mail::task_digest_recipient> recipients;
	CHECK_NOTHROW(recipients = tasks::digest_recipients(board, users, throws_for_ada));
	std::cerr.rdbuf(old_buf);

	REQUIRE(recipients.size() == 1);
	CHECK(recipients[0].address == "bob@example.org");
	CHECK(captured.str().find("task digest") != std::string::npos);
}

TEST_CASE("a recipient's digest is in their own Dates and times setting", "[task_digest_source]")
{
	temp_db        file{"tasks-digest-source-formats"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::student, admin);
	const auto grace = make_member(users, "grace", "Grace", auth::role::student, admin);
	verify_address(users, ada, "ada@example.org");
	verify_address(users, grace, "grace@example.org");
	REQUIRE(users.set_display_prefs(ada, auth::display_prefs{.order = display::order_setting::year_first, .clock_24h = true}));
	opt_in_with_unread(board, ada, admin);
	opt_in_with_unread(board, grace, admin);

	const auto recipients = tasks::digest_recipients(board, users, always_due);
	REQUIRE(recipients.size() == 2);
	for(const auto& r: recipients)
	{
		if(r.address == "ada@example.org")
		{
			CHECK(r.formats.order == display::date_order::year_first);
			CHECK(r.formats.clock_24h);
		}
		else
		{
			// Never chose one, and an email has no browser to ask: the site's
			// default, month first and the 12-hour clock.
			CHECK(r.formats.order == display::date_order::month_first);
			CHECK_FALSE(r.formats.clock_24h);
		}
	}
}
