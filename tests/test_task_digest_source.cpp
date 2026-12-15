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

#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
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
		const auto created = users.create_user("root", "Root", auth::role::admin, auth::actor::system());
		REQUIRE(created.has_value());
		return created->user_id;
	}

	long long make_member(auth::user_db& users, const std::string& username, const std::string& display_name,
	                      auth::role user_role, long long admin_id)
	{
		const auto created = users.create_user(username, display_name, user_role, auth::actor::user(admin_id));
		REQUIRE(created.has_value());
		return created->user_id;
	}

	// The whole verification dance, because verified_email() answers for
	// nothing less — set_email always leaves an address unproved.
	void verify_address(auth::user_db& users, long long user_id, const std::string& address)
	{
		REQUIRE(users.set_email(user_id, address, auth::actor::user(user_id)) == auth::email_error::none);
		const auto token = users.mint_verification_token(user_id, auth::actor::user(user_id), address);
		REQUIRE(token.has_value());
		REQUIRE(users.redeem_verification(*token));
	}

	// Opted in, watching a task, and with something on it they have not read.
	// Returns the id of the unread comment.
	long long opt_in_with_unread(tasks::task_db& board, long long user_id, long long author_id)
	{
		tasks::user_prefs_entry prefs;
		prefs.digest_at_minutes = 8 * 60;
		board.set_prefs(user_id, prefs);

		const auto task_id = board.create_task(minimal_task("Chassis mount"), author_id);
		board.set_watching(user_id, task_id, true);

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

	// Makes unread_for throw, for everyone: the table it reads is renamed
	// away. unread_for is one query over task_notification now, with no
	// per-row lookup a single corrupt row could make throw, so the only
	// failure left to inject in it is the whole table's. That is enough for
	// "never scanned", whose test has one candidate.
	void hide_notifications(const std::string& db_path)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
		Wt::Dbo::Transaction t{session};
		session.execute("alter table task_notification rename to task_notification_hidden");
		t.commit();
	}
} // namespace

TEST_CASE("an opted-in member with a verified address and the board is a recipient", "[task_digest_source]")
{
	// The positive control. Without it, a guard that rejected EVERYONE would
	// pass every other case in this file.
	temp_db        file{"tasks-digest-source-ok"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::mentor, admin);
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

TEST_CASE("a member whose role no longer holds use_task_board is sent nothing", "[task_digest_source]")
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
	const auto ada   = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);
	REQUIRE(tasks::digest_recipients(board, users, always_due).size() == 1);

	REQUIRE(users.change_role(ada, auth::role::parent, auth::actor::user(admin)) == auth::admin_error::none);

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
	const auto ada   = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	REQUIRE(users.set_email(ada, "ada@example.org", auth::actor::user(ada)) == auth::email_error::none);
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
	const auto ada   = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);
	REQUIRE(users.remove_user(ada, auth::actor::user(admin)) == auth::admin_error::none);

	REQUIRE(board.digest_candidates().size() == 1);
	CHECK(tasks::digest_recipients(board, users, always_due).empty());
}

TEST_CASE("one member's failing due check does not cost everybody else their digest", "[task_digest_source]")
{
	// docs/known-issues.md promises that "one bad address or one corrupt row
	// must not stop everybody after it in the list from being mailed". The
	// per-recipient try in mail_service.cpp cannot deliver that on its own: it
	// wraps the watermark read, the compose and the enqueue, all of which
	// operate on an ALREADY-BUILT list. Every fallible per-member call —
	// find_user_by_id, verified_email, the due check, unread_for — happens
	// here instead, so without a try inside this loop one throwing call
	// aborts the whole list and nobody is mailed at all, that tick or any
	// tick after it. What this case injects is a due check that throws for
	// Ada alone (a corrupt mail watermark row); the next case injects at
	// unread_for.
	temp_db        file{"tasks-digest-source-one-bad-row"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);

	// Ada first, so she is ahead of Bob in digest_candidates() — which has no
	// orderBy and so comes back in insertion order.
	const auto ada = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);

	const auto bob = make_member(users, "bob", "Bob", auth::role::mentor, admin);
	verify_address(users, bob, "bob@example.org");
	opt_in_with_unread(board, bob, admin);

	REQUIRE(tasks::digest_recipients(board, users, always_due).size() == 2);

	// The per-member failure that is still real: the due check reads mail's
	// watermark row through resultValue(), which throws on a duplicate. Here
	// it throws for Ada's address and answers yes for everyone else's.
	// (unread_for no longer has a per-row lookup one corrupt row could make
	// throw -- it is a single query over task_notification.)
	const mail::digest_due_predicate throws_for_ada = [](const std::string& address, int) {
		if(address == "ada@example.org")
		{
			throw std::runtime_error("duplicate watermark row");
		}
		return true;
	};

	// The failure is logged, not thrown; keep it out of the test's output.
	std::ostringstream                       captured;
	auto* const                              old_buf = std::cerr.rdbuf(captured.rdbuf());
	std::vector<mail::task_digest_recipient> recipients;
	CHECK_NOTHROW(recipients = tasks::digest_recipients(board, users, throws_for_ada));
	std::cerr.rdbuf(old_buf);

	// Ada's digest is the only casualty.
	REQUIRE(recipients.size() == 1);
	CHECK(recipients[0].address == "bob@example.org");
	CHECK(recipients[0].items.size() == 1);
	CHECK(captured.str().find("task digest") != std::string::npos);
}

TEST_CASE("a due candidate whose unread scan throws is logged and skipped, not propagated", "[task_digest_source]")
{
	// The test above injects at the due check. This one injects at
	// unread_for itself, AFTER the due check, so the per-candidate try is
	// shown to cover the scan too: the table it reads is hidden, the
	// candidate is due, and the source must log and return rather than
	// throw out of the sending thread's tick.
	temp_db        file{"tasks-digest-source-scan-throws"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);
	REQUIRE(tasks::digest_recipients(board, users, always_due).size() == 1);

	hide_notifications(file.path());
	REQUIRE_THROWS(board.unread_for(ada, 0));

	recording_predicate                      asked;
	std::ostringstream                       captured;
	auto* const                              old_buf = std::cerr.rdbuf(captured.rdbuf());
	std::vector<mail::task_digest_recipient> recipients;
	CHECK_NOTHROW(recipients = tasks::digest_recipients(board, users, asked.as_predicate()));
	std::cerr.rdbuf(old_buf);

	// She was due (asked once, answered yes), so the scan ran and threw.
	CHECK(asked.calls.size() == 1);
	CHECK(recipients.empty());
	CHECK(captured.str().find("task digest") != std::string::npos);
}

TEST_CASE("a candidate who is not due is never scanned at all", "[task_digest_source]")
{
	// The whole point of passing the predicate IN rather than filtering the
	// finished list: on 95 of the day's 96 ticks the scan would be thrown
	// away.
	//
	// "Never scanned" is read the only way it can be from the outside: the
	// table unread_for() reads is hidden, so it THROWS for her. If the due
	// check ran after the scan the way it used to, that throw would be caught
	// and logged by the per-candidate try. Nothing is logged, so nothing was
	// scanned.
	temp_db        file{"tasks-digest-source-not-due-unscanned"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);

	hide_notifications(file.path());
	REQUIRE_THROWS(board.unread_for(ada, 0));

	std::ostringstream                       captured;
	auto* const                              old_buf = std::cerr.rdbuf(captured.rdbuf());
	std::vector<mail::task_digest_recipient> recipients;
	CHECK_NOTHROW(recipients = tasks::digest_recipients(board, users, never_due));
	std::cerr.rdbuf(old_buf);

	CHECK(recipients.empty());
	// Nothing failed, because nothing was attempted.
	CHECK(captured.str().empty());
}

TEST_CASE("the predicate is asked with the member's verified address and chosen time", "[task_digest_source]")
{
	// mail's watermark rows are keyed by ADDRESS, so a predicate handed a user
	// id, or an unverified address, or the wrong minute would look up the
	// wrong row and answer a question about somebody else.
	temp_db        file{"tasks-digest-source-predicate-args"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);

	recording_predicate asked;
	const auto          recipients = tasks::digest_recipients(board, users, asked.as_predicate());

	REQUIRE(asked.calls.size() == 1);
	CHECK(asked.calls[0].first == "ada@example.org");
	CHECK(asked.calls[0].second == 8 * 60);
	CHECK(recipients.size() == 1);
}

TEST_CASE("a candidate the capability gate rejects is never asked about at all", "[task_digest_source]")
{
	// Ordering, not politeness: the predicate is asked AFTER the role gate.
	// Asking first would put a demoted member's address to mail's watermark
	// table, and — since a "yes" would then be followed by the capability
	// check anyway — buy nothing for the row read it costs.
	temp_db        file{"tasks-digest-source-predicate-after-role"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);
	REQUIRE(users.change_role(ada, auth::role::parent, auth::actor::user(admin)) == auth::admin_error::none);

	recording_predicate asked;
	CHECK(tasks::digest_recipients(board, users, asked.as_predicate()).empty());
	CHECK(asked.calls.empty());
}

TEST_CASE("a candidate with no verified address is never asked about at all", "[task_digest_source]")
{
	// The other half of the ordering: the predicate needs a real address to
	// key on, so it cannot be asked before verified_email() has answered. An
	// unverified address must never reach it — it is the key a watermark row
	// would be written under.
	temp_db        file{"tasks-digest-source-predicate-after-address"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	REQUIRE(users.set_email(ada, "ada@example.org", auth::actor::user(ada)) == auth::email_error::none);
	opt_in_with_unread(board, ada, admin);

	recording_predicate asked;
	CHECK(tasks::digest_recipients(board, users, asked.as_predicate()).empty());
	CHECK(asked.calls.empty());
}

TEST_CASE("a throwing predicate costs one member their digest, not the list", "[task_digest_source]")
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
	const auto ada = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	verify_address(users, ada, "ada@example.org");
	opt_in_with_unread(board, ada, admin);

	const auto bob = make_member(users, "bob", "Bob", auth::role::mentor, admin);
	verify_address(users, bob, "bob@example.org");
	opt_in_with_unread(board, bob, admin);

	const mail::digest_due_predicate throws_for_ada = [](const std::string& address, int) {
		if(address == "ada@example.org")
		{
			throw std::runtime_error{"duplicate watermark row"};
		}
		return true;
	};

	std::ostringstream                       captured;
	auto* const                              old_buf = std::cerr.rdbuf(captured.rdbuf());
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
	const auto ada   = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	const auto grace = make_member(users, "grace", "Grace", auth::role::mentor, admin);
	verify_address(users, ada, "ada@example.org");
	verify_address(users, grace, "grace@example.org");
	REQUIRE(users.set_display_prefs(
	  ada, auth::display_prefs{.order = display::order_setting::year_first, .clock_24h = true}));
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

TEST_CASE("an assignment and its removal reach the digest as English, not tokens", "[task_digest_source]")
{
	temp_db        file{"tasks-digest-source-assigned"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	verify_address(users, ada, "ada@example.org");
	tasks::user_prefs_entry prefs;
	prefs.digest_at_minutes = 8 * 60;
	board.set_prefs(ada, prefs);

	auto create               = minimal_task("Chassis mount");
	create.assignee_ids       = {ada};
	const auto           id   = board.create_task(create, admin);
	const auto           task = *board.find_task(id);
	tasks::update_fields f;
	f.title = task.title;
	REQUIRE(board.update_task(id, f, task.version, admin).has_value());

	const auto recipients = tasks::digest_recipients(board, users, always_due);
	REQUIRE(recipients.size() == 1);
	std::vector<std::string> kinds;
	for(const auto& item: recipients[0].items)
	{
		kinds.push_back(item.kind);
	}
	// Newest first; each fits the digest's "<actor> <phrase> on "<title>"".
	CHECK(kinds == std::vector<std::string>{"removed you as an assignee", "assigned you"});
}

TEST_CASE("someone else editing or deleting a member's comment reaches their digest in words",
          "[task_digest_source]")
{
	temp_db        file{"tasks-digest-source-comment-notices"};
	auth::user_db  users{file.path()};
	tasks::task_db board{file.path()};

	const auto admin = make_admin(users);
	const auto ada   = make_member(users, "ada", "Ada", auth::role::mentor, admin);
	verify_address(users, ada, "ada@example.org");
	tasks::user_prefs_entry prefs;
	prefs.digest_at_minutes = 8 * 60;
	board.set_prefs(ada, prefs);

	const std::vector<tasks::roster_entry> roster{{ada, "Ada"}, {admin, "Root"}};
	const auto                             task_id = board.create_task(minimal_task("Chassis mount"), admin);
	const auto                             first   = board.post_comment(task_id, ada, "first", roster);
	const auto                             second  = board.post_comment(task_id, ada, "second", roster);
	REQUIRE(first != 0);
	REQUIRE(second != 0);
	const auto versions = board.comments_for(task_id);
	REQUIRE(board.edit_comment(first, "first, fixed", versions.front().version, admin, roster).has_value());
	REQUIRE(board.delete_comment(second, admin, roster));

	const auto recipients = tasks::digest_recipients(board, users, always_due);
	REQUIRE(recipients.size() == 1);
	std::vector<std::string> kinds;
	for(const auto& item: recipients[0].items)
	{
		kinds.push_back(item.kind);
	}
	CHECK(kinds == std::vector<std::string>{"deleted your comment", "edited your comment"});
}

TEST_CASE("every kind has its own digest verb, in the words the template needs", "[task_digest_source]")
{
	const std::vector<std::pair<std::string, std::string>> table{
	  {"created", "created"},
	  {"edited", "edited"},
	  {"moved", "moved"},
	  {"archived", "archived"},
	  {"unarchived", "restored"},
	  {"commented", "commented"},
	  {"mentioned", "mentioned you"},
	  {"comment_edited", "edited your comment"},
	  {"comment_deleted", "deleted your comment"},
	  {"assignee_purged", "removed a departed assignee"},
	  {"attachment_removed", "removed an attachment"},
	  {"assigned", "assigned you"},
	  {"unassigned", "removed you as an assignee"},
	  {"blocked", "put a block"},
	  {"unblocked", "lifted the block"},
	  {"blocker_added", "added a blocker"},
	  {"blocker_removed", "removed a blocker"},
	  {"review_submitted", "submitted changes for review"},
	};
	for(const auto& [kind, words]: table)
	{
		INFO(kind);
		CHECK(tasks::digest_verb(kind) == words);
	}
	CHECK(tasks::digest_verb("no-such-kind") == "updated");
}
