#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WDateTime.h>

#include <unistd.h>

#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <thread>

#include "admin/history_view.hpp"
#include "admin/list_order.hpp"
#include "admin/revision_db.hpp"
#include "content/content_db.hpp"
#include "paths.hpp"

namespace
{
	// A real, file-backed database path unique to this process. record()'s
	// write-lock guard is a property of two SEPARATE SQLite connections
	// racing against the same file -- :memory: is private to a single
	// connection and cannot reproduce it, exactly as in test_user_db.cpp's
	// concurrent-demotion race.
	std::filesystem::path unique_temp_db_path(const std::string& stem)
	{
		return std::filesystem::temp_directory_path() / (stem + "-" + std::to_string(::getpid()) + ".sqlite3");
	}

	// The outcome of one record() call, safe to hand back across a thread
	// boundary. An uncaught exception escaping a std::thread's entry
	// function is std::terminate, not a failed CHECK, so a real SQLITE_BUSY
	// under contention must become a recorded, assertable outcome here
	// rather than taking the whole test binary down with it.
	struct record_outcome
	{
		bool        threw{false};
		std::string what;
		long long   id{0};
	};

	record_outcome try_record(admin::revision_db& db, admin::entity_kind kind, long long entity_id,
	                          const std::string& snapshot_json, long long actor_id, const std::string& summary)
	{
		record_outcome outcome;
		try
		{
			outcome.id = db.record(kind, entity_id, snapshot_json, actor_id, summary);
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

TEST_CASE("revision numbers increase per entity, independently")
{
	admin::revision_db db{":memory:"};

	db.record(admin::entity_kind::page, 1, R"({"page":{}})", 10, "Edited FRC");
	db.record(admin::entity_kind::page, 1, R"({"page":{}})", 10, "Edited FRC again");
	db.record(admin::entity_kind::page, 2, R"({"page":{}})", 10, "Edited Media");

	const auto page_one = db.history_for(admin::entity_kind::page, 1);
	REQUIRE(page_one.size() == 2);
	// Newest first: the history screen's first row is the current state, and
	// a coach scanning for "what did I just break" reads downward.
	CHECK(page_one[0].revision_no == 2);
	CHECK(page_one[1].revision_no == 1);

	const auto page_two = db.history_for(admin::entity_kind::page, 2);
	REQUIRE(page_two.size() == 1);
	// Per-entity, not global: a page edited once is at revision 1 however
	// busy the rest of the site has been.
	CHECK(page_two[0].revision_no == 1);
}

TEST_CASE("the same entity id in two kinds keeps separate histories")
{
	admin::revision_db db{":memory:"};

	// Ids are per-table, so page 1 and robot 1 both exist and are unrelated.
	// A history keyed on the id alone would interleave them and offer a
	// revert that restored a robot's JSON into a page.
	db.record(admin::entity_kind::page, 1, R"({"page":{}})", 10, "Page edit");
	db.record(admin::entity_kind::robot, 1, R"({"robot":{}})", 10, "Robot edit");

	CHECK(db.history_for(admin::entity_kind::page, 1).size() == 1);
	CHECK(db.history_for(admin::entity_kind::robot, 1).size() == 1);
	CHECK(db.history_for(admin::entity_kind::page, 1)[0].summary == "Page edit");
}

TEST_CASE("a revision retains its snapshot, actor and summary verbatim")
{
	admin::revision_db db{":memory:"};

	const std::string snapshot = R"({"page":{"slug":"frc","title":"FRC"},"sections":[]})";
	const auto        id       = db.record(admin::entity_kind::page, 4, snapshot, 42, "Changed the title");

	const auto found = db.find_revision(id);
	REQUIRE(found.has_value());
	CHECK(found->kind == admin::entity_kind::page);
	CHECK(found->entity_id == 4);
	CHECK(found->snapshot_json == snapshot);
	// Actors are ids, never names, matching auth_event: a removed account
	// leaves revisions that say what happened without saying who it was.
	CHECK(found->actor_id == 42);
	CHECK(found->summary == "Changed the title");
	CHECK(found->created_at.isValid());
}

TEST_CASE("recent spans every kind, newest first")
{
	admin::revision_db db{":memory:"};

	db.record(admin::entity_kind::page, 1, "{}", 1, "One");
	db.record(admin::entity_kind::robot, 1, "{}", 1, "Two");
	db.record(admin::entity_kind::sponsor, 1, "{}", 1, "Three");
	db.record(admin::entity_kind::event, 1, "{}", 1, "Four");

	const auto recent = db.recent(3);
	REQUIRE(recent.size() == 3);
	CHECK(recent[0].summary == "Four");
	CHECK(recent[1].summary == "Three");
	CHECK(recent[2].summary == "Two");
}

TEST_CASE("withdrawing a reorder removes only a list move's row, a page's or a sponsor's")
{
	admin::revision_db db{":memory:"};

	const auto edit  = db.record(admin::entity_kind::page, 1, "{}", 1, "Edited FRC");
	const auto moved = db.record(admin::entity_kind::page, 1, "{}", 1, std::string{admin::page_reorder_summary});
	const auto sponsor_edit = db.record(admin::entity_kind::sponsor, 2, "{}", 1, "Edited the sponsor 'Acme'");
	const auto sponsor_moved =
	  db.record(admin::entity_kind::sponsor, 2, "{}", 1, std::string{admin::sponsor_reorder_summary});

	CHECK_FALSE(db.withdraw_reorder(sponsor_edit));
	CHECK(db.withdraw_reorder(sponsor_moved));
	CHECK_FALSE(db.find_revision(sponsor_moved).has_value());
	CHECK(db.find_revision(sponsor_edit).has_value());

	// History is append-only for content: an edit's row is never withdrawn.
	CHECK_FALSE(db.withdraw_reorder(edit));
	CHECK(db.find_revision(edit).has_value());

	// A move that was recorded but never written is taken back.
	CHECK(db.withdraw_reorder(moved));
	CHECK_FALSE(db.find_revision(moved).has_value());
	CHECK(db.history_for(admin::entity_kind::page, 1).size() == 1);

	// Nothing left to withdraw.
	CHECK_FALSE(db.withdraw_reorder(moved));
}

TEST_CASE("history for an entity with no revisions is empty, not an error")
{
	admin::revision_db db{":memory:"};
	CHECK(db.history_for(admin::entity_kind::page, 999).empty());
	CHECK_FALSE(db.find_revision(999).has_value());
}

TEST_CASE("the revision domain is stamped at the migrator baseline")
{
	admin::revision_db db{":memory:"};
	// Same contract as every other domain: createTables() on a fresh
	// database, then the baseline stamp, so a later migration has somewhere
	// to start from. A domain left at 0 silently re-runs migration 1.
	CHECK(db.schema_version() == db::migrator::baseline_version);
}

TEST_CASE("concurrent saves of the same entity never claim the same revision_no")
{
	// northtown_app holds one revision_db, and therefore one connection, per
	// session, so two admins saving at the same instant are two separate
	// SQLite connections against the same file -- not reproducible with
	// :memory:, which is private to a single connection. A real path unique
	// to this process, removed before every pass and after the test case,
	// so a previous or concurrent run of this binary cannot collide with it.
	const auto db_path = unique_temp_db_path("ntr-test-revision-db-concurrent");
	std::filesystem::remove(db_path);

	// Run repeatedly, not once. Which thread's write lands first, and
	// whether the two transactions overlap at all, is the operating
	// system's choice, so a single pass samples exactly one scheduling out
	// of many -- the same reasoning test_user_db.cpp's demotion race relies
	// on.
	//
	// Measured honestly: unlike that race, a single record() call is such a
	// small critical section (one query, one insert) that letting two
	// threads race it unsynchronised did NOT reproduce the bug even with
	// the BEGIN IMMEDIATE guard removed -- 0 duplicates across 3 runs of 20
	// passes (60 passes total) against the reverted code. This test is kept
	// as a coarse smoke test against real contention (no crashes, no
	// timeouts, no duplicates under realistic scheduling), not as proof the
	// guard works -- see the next test case, which forces the ordering
	// instead of hoping for it, and is where that proof actually lives.
	constexpr int passes = 20;

	for(int pass = 0; pass < passes; ++pass)
	{
		INFO("pass " << pass);
		std::filesystem::remove(db_path);

		admin::revision_db db_a{db_path.string()};
		admin::revision_db db_b{db_path.string()};

		// Both threads race to record a revision against the SAME (kind,
		// entity_id) at the same instant. Two calls each, not one, to give
		// the two connections more chances to overlap mid-pass rather than
		// only at the very first write.
		record_outcome a1, a2, b1, b2;
		std::thread    ta{[&] {
      a1 = try_record(db_a, admin::entity_kind::page, 1, "{}", 1, "A1");
      a2 = try_record(db_a, admin::entity_kind::page, 1, "{}", 1, "A2");
    }};
		std::thread    tb{[&] {
      b1 = try_record(db_b, admin::entity_kind::page, 1, "{}", 2, "B1");
      b2 = try_record(db_b, admin::entity_kind::page, 1, "{}", 2, "B2");
    }};
		ta.join();
		tb.join();

		INFO("a1: threw=" << a1.threw << " what=\"" << a1.what << "\" id=" << a1.id);
		INFO("a2: threw=" << a2.threw << " what=\"" << a2.what << "\" id=" << a2.id);
		INFO("b1: threw=" << b1.threw << " what=\"" << b1.what << "\" id=" << b1.id);
		INFO("b2: threw=" << b2.threw << " what=\"" << b2.what << "\" id=" << b2.id);

		// Read the outcome back off the database rather than trusting the
		// four return values above: what matters is what actually got
		// stored, and a duplicate revision_no is a corrupted history
		// regardless of which caller's return value would have hidden it.
		admin::revision_db verify{db_path.string()};
		const auto         history = verify.history_for(admin::entity_kind::page, 1);

		std::set<int> revision_numbers;
		for(const auto& entry: history)
		{
			revision_numbers.insert(entry.revision_no);
		}

		// The invariant this test exists to prove: however the two writers
		// interleaved, no two recorded revisions for the same (kind,
		// entity_id) may share a revision_no. A duplicate makes the history
		// screen's ordering ambiguous and a revert target unidentifiable --
		// exactly the failure record()'s BEGIN IMMEDIATE guard exists to
		// rule out.
		CHECK(revision_numbers.size() == history.size());
	}

	std::filesystem::remove(db_path);
}

TEST_CASE("a save that waits for the write lock reads the state it waited for")
{
	// This is the test that actually separates the fixed guard from a
	// broken one, and it does it without depending on how two threads
	// happen to interleave -- see the previous test case's comment on why
	// that could not be relied on here.
	//
	// The setup forces the ordering question to be answered out loud. A
	// second connection -- "the winner" -- takes SQLite's write lock and
	// inserts revision 2, then holds the transaction open without
	// committing. record() is then asked, on its own connection, to save a
	// revision for the same (kind, entity_id):
	//
	//   * Reading BEFORE taking the lock (a plain deferred BEGIN, i.e. the
	//     bug) sees only the committed database -- revision 1, the seed --
	//     concludes "the next number is 2", and only then tries to write.
	//     SQLite will not promote a read transaction's SHARED lock to a
	//     write one while another connection holds RESERVED, and returns
	//     SQLITE_BUSY WITHOUT even consulting the busy handler, because
	//     waiting here could deadlock (see Sqlite3.C / SQLite's own docs on
	//     lock promotion). So the broken version cannot merely race to a
	//     duplicate -- it cannot complete this interleaving at all. It
	//     throws, every time: measured at 5 runs, 5 exceptions, with the
	//     deferred BEGIN restored.
	//   * Taking the lock BEFORE reading (BEGIN IMMEDIATE, the fix) blocks
	//     at the very first statement, before any read, until the winner
	//     commits. It then reads a database in which revision 2 already
	//     exists, computes 3, and commits that instead -- no promotion, no
	//     SQLITE_BUSY, no throw.
	//
	// "The call did not throw, and the new revision is numbered 3" is
	// therefore a signal only the fixed code can produce.
	const auto db_path = unique_temp_db_path("ntr-test-revision-db-lock-then-read");
	std::filesystem::remove(db_path);

	{
		// Seeds revision 1 through the real API, then closes -- so the
		// winner and the loser below are each a genuinely independent
		// connection to the same file, exactly as northtown_app gives two
		// concurrent admin sessions.
		admin::revision_db seed{db_path.string()};
		seed.record(admin::entity_kind::page, 1, "{}", 1, "Seed");
	}

	// The winner: an independent connection that takes the write lock and
	// inserts revision 2. flush() (not commit()) issues the INSERT now and
	// leaves the transaction open, so the row is real -- and the write lock
	// is held -- but not yet visible to anyone else. That uncommitted state
	// is exactly what a stale read would miss.
	Wt::Dbo::Session winner;
	winner.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
	winner.mapClass<admin::revision_record>("content_revision");

	Wt::Dbo::Transaction t_winner{winner};
	auto                 winner_row = std::make_unique<admin::revision_record>();
	winner_row->entity_kind_name    = std::string{admin::to_string(admin::entity_kind::page)};
	winner_row->entity_id           = 1;
	winner_row->revision_no         = 2;
	winner_row->snapshot_json       = "{}";
	winner_row->actor_id            = 1;
	winner_row->created_at          = Wt::WDateTime::currentDateTime();
	winner_row->summary             = "Winner";
	winner.add(std::move(winner_row));
	winner.flush();

	admin::revision_db loser_db{db_path.string()};
	record_outcome     outcome;
	std::atomic<bool>  loser_started{false};

	// try_record(), not a direct call: an exception escaping a std::thread's
	// entry function is std::terminate, not a failed CHECK -- see its own
	// comment above.
	std::thread loser{[&] {
		loser_started.store(true, std::memory_order_release);
		outcome = try_record(loser_db, admin::entity_kind::page, 1, "{}", 2, "Loser");
	}};

	// Wait until the losing call is genuinely under way, then give it a
	// generous head start before releasing the lock. This delay is not what
	// makes the fixed code pass -- if the winner had committed first, the
	// fixed code would read the committed state and proceed the same way.
	// It is what guarantees a BROKEN version is actually exercised: its
	// stale read has to happen while the winner's write is still
	// uncommitted, or there is nothing here for this test to catch. 200ms
	// is far longer than the read needs and still far inside the
	// connection's 1-second busy timeout, so the fixed version has ample
	// budget left to acquire the lock afterwards.
	while(!loser_started.load(std::memory_order_acquire))
	{
		std::this_thread::yield();
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(200));

	t_winner.commit();
	loser.join();

	INFO("loser: threw=" << outcome.threw << " what=\"" << outcome.what << "\" id=" << outcome.id);

	// A throw here would mean the call ran out of its busy timeout despite
	// having the whole remainder of it available after the winner
	// committed -- not the failure this test exists to catch, but still not
	// expected, so it is checked rather than silently tolerated.
	CHECK_FALSE(outcome.threw);

	admin::revision_db verify{db_path.string()};
	const auto         history = verify.history_for(admin::entity_kind::page, 1);
	REQUIRE(history.size() == 3);

	std::set<int> revision_numbers;
	for(const auto& entry: history)
	{
		revision_numbers.insert(entry.revision_no);
	}
	// The guard's whole point: three revisions committed, three distinct
	// numbers. A broken (deferred-BEGIN) guard reaches this point with the
	// loser also numbered 2 -- the winner's number, read before the winner
	// had committed and never re-read afterwards.
	CHECK(revision_numbers.size() == 3);
	CHECK(revision_numbers == std::set<int>{1, 2, 3});

	std::filesystem::remove(db_path);
}

// ── revert_to ─────────────────────────────────────────────────────────────────
//
// These drive the free function directly rather than through the screen. It is
// the highest-consequence function in the admin CMS — it writes restored
// content over live rows — and a test that only asserted the history screen
// renders a table would leave every guard below deletable with ctest green.
// tests/test_history_view.cpp presses the actual button; this file pins what
// pressing it does.

TEST_CASE("reverting restores the earlier content and appends a new revision")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug      = "frc";
	p.title     = "Original title";
	p.published = false;
	p.id        = content.add_page(p);

	section_entry s;
	s.page_id = p.id;
	s.ordinal = 1;
	s.type    = "text";
	s.body    = "Original body.";
	s.id      = content.add_section(s);

	// Snapshot the original, then change it — the order a save uses.
	admin::page_snapshot before;
	before.page     = *content.find_page_by_id(p.id);
	before.sections = content.load_sections(p.id);
	const auto rev  = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "First edit");

	auto edited      = *content.find_page_by_id(p.id);
	edited.title     = "Changed title";
	edited.published = true;
	content.update_page(edited);

	auto edited_section = content.load_sections(p.id)[0];
	edited_section.body = "Changed body.";
	content.update_section(edited_section);

	REQUIRE(admin::revert_to(rev, content, revisions, 7));

	const auto restored = content.find_page_by_id(p.id);
	REQUIRE(restored.has_value());
	CHECK(restored->title == "Original title");
	CHECK_FALSE(restored->published);
	CHECK(content.load_sections(p.id)[0].body == "Original body.");

	// Append-only: the revert did not delete the revision it restored, and
	// it recorded one of its own, so reverting a revert is just another
	// revert.
	const auto history = revisions.history_for(admin::entity_kind::page, p.id);
	REQUIRE(history.size() == 2);
	CHECK(history[0].revision_no == 2);
	// Worded as state, not as an action. This row is committed BEFORE the
	// write is attempted, so it exists after a refused or rolled-back revert
	// too — see "a refused revert does not claim in the history that it
	// happened". Asserted exactly rather than by substring, because the whole
	// point is which sentence it is.
	CHECK(history[0].summary == "State before an attempted revert to revision 1");
}

TEST_CASE("the revision a revert appends holds the state it overwrote")
{
	// The half of "the revert is itself revertible" that the count above does
	// not reach: a recorded revision whose snapshot were the OLD content
	// rather than the live content would leave the history two rows deep and
	// still make undoing the revert impossible.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "Original title";
	p.id    = content.add_page(p);

	admin::page_snapshot before;
	before.page     = *content.find_page_by_id(p.id);
	before.sections = content.load_sections(p.id);
	const auto rev  = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "First edit");

	auto edited  = *content.find_page_by_id(p.id);
	edited.title = "Changed title";
	content.update_page(edited);

	REQUIRE(admin::revert_to(rev, content, revisions, 7));

	const auto history = revisions.history_for(admin::entity_kind::page, p.id);
	REQUIRE(history.size() == 2);
	const auto undo = admin::page_from_json(history[0].snapshot_json);
	REQUIRE(undo.has_value());
	CHECK(undo->page.title == "Changed title");

	// And it really is revertible: reverting the revert restores the edit.
	REQUIRE(admin::revert_to(history[0].id, content, revisions, 7));
	CHECK(content.find_page_by_id(p.id)->title == "Changed title");
}

TEST_CASE("reverting a page restores its section set, not just their fields")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "media";
	p.title = "Media";
	p.id    = content.add_page(p);

	section_entry first;
	first.page_id = p.id;
	first.ordinal = 1;
	first.type    = "text";
	content.add_section(first);

	admin::page_snapshot before;
	before.page     = *content.find_page_by_id(p.id);
	before.sections = content.load_sections(p.id);
	const auto rev  = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "Before");

	// Add a section after the snapshot. A revert that only rewrote existing
	// rows would leave this one behind — the page would come back with
	// content the revision never contained.
	section_entry added;
	added.page_id = p.id;
	added.ordinal = 2;
	added.type    = "gallery";
	content.add_section(added);
	REQUIRE(content.load_sections(p.id).size() == 2);

	REQUIRE(admin::revert_to(rev, content, revisions, 7));
	const auto sections = content.load_sections(p.id);
	REQUIRE(sections.size() == 1);
	CHECK(sections[0].type == "text");
	CHECK(sections[0].ordinal == 1);
}

TEST_CASE("reverting a page restores a section the snapshot has and the page does not")
{
	// The mirror image of the case above, and the one a delete-nothing
	// implementation would still pass: the snapshot holds MORE than the live
	// page, because the edit being undone removed a section.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "FRC";
	p.id    = content.add_page(p);

	section_entry first;
	first.page_id = p.id;
	first.ordinal = 1;
	first.type    = "text";
	first.body    = "Kept.";
	content.add_section(first);

	section_entry second;
	second.page_id       = p.id;
	second.ordinal       = 2;
	second.type          = "gallery";
	second.body          = "Deleted later.";
	const auto second_id = content.add_section(second);

	admin::page_snapshot before;
	before.page     = *content.find_page_by_id(p.id);
	before.sections = content.load_sections(p.id);
	const auto rev  = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "Before");

	content.delete_section(second_id);
	content.renumber_sections(p.id);
	REQUIRE(content.load_sections(p.id).size() == 1);

	REQUIRE(admin::revert_to(rev, content, revisions, 7));

	const auto sections = content.load_sections(p.id);
	REQUIRE(sections.size() == 2);
	// Ordinals come back as 1..n in the snapshot's order, so the restored
	// page is a page the site can render rather than one with a gap in it.
	CHECK(sections[0].ordinal == 1);
	CHECK(sections[1].ordinal == 2);
	CHECK(sections[0].type == "text");
	CHECK(sections[1].type == "gallery");
	CHECK(sections[1].body == "Deleted later.");
}

TEST_CASE("reverting to an unknown or corrupt revision changes nothing")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "Kept";
	p.id    = content.add_page(p);

	CHECK_FALSE(admin::revert_to(9999, content, revisions, 7));

	// A snapshot that does not parse must not restore as an empty page —
	// that would blank the page and record the blanking as a success.
	const auto corrupt = revisions.record(admin::entity_kind::page, p.id, "{not json", 7, "Corrupt");
	CHECK_FALSE(admin::revert_to(corrupt, content, revisions, 7));

	CHECK(content.find_page_by_id(p.id)->title == "Kept");
	// The failed reverts appended nothing.
	CHECK(revisions.history_for(admin::entity_kind::page, p.id).size() == 1);
}

TEST_CASE("a snapshot recorded under the wrong kind is refused, not fabricated")
{
	// Every parser checks the "entity_kind" discriminator entity_snapshot.cpp
	// writes, and revert_to has to PROPAGATE that nullopt rather than swallow
	// it. Restoring a robot's JSON as a page would blank the page's every
	// field — the fields simply are not there — and record the blanking as a
	// successful revert.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "Kept";
	p.id    = content.add_page(p);

	robot_entry r;
	r.slug = "hydra";
	r.name = "Hydra";
	r.year = 2024;
	r.id   = content.add_robot(r);

	const auto crossed = revisions.record(admin::entity_kind::page, p.id, admin::to_json(r), 7, "Wrong kind");
	CHECK_FALSE(admin::revert_to(crossed, content, revisions, 7));

	CHECK(content.find_page_by_id(p.id)->title == "Kept");
	CHECK(content.find_page_by_id(p.id)->slug == "frc");
	CHECK(revisions.history_for(admin::entity_kind::page, p.id).size() == 1);

	// The same in the other direction: a page snapshot offered as a robot.
	admin::page_snapshot snap;
	snap.page = *content.find_page_by_id(p.id);

	const auto crossed_robot =
	  revisions.record(admin::entity_kind::robot, r.id, admin::to_json(snap), 7, "Wrong kind");
	CHECK_FALSE(admin::revert_to(crossed_robot, content, revisions, 7));
	CHECK(content.find_robot_by_id(r.id)->name == "Hydra");
	CHECK(revisions.history_for(admin::entity_kind::robot, r.id).size() == 1);
}

TEST_CASE("reverting an entity that no longer exists restores it under its own id")
{
	// This used to refuse, and the reason was real: add_page issues a NEW id,
	// which would orphan every revision keyed on the old one and silently fork
	// the history. content_db::restore_page removed that reason by putting the
	// row back where it was — so the id below is the assertion that matters,
	// not merely that a page exists again.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "Gone";
	p.id    = content.add_page(p);

	admin::page_snapshot before;
	before.page    = *content.find_page_by_id(p.id);
	const auto rev = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "Before delete");

	content.delete_page(p.id);

	CHECK(admin::revert_to(rev, content, revisions, 7));

	const auto restored = content.find_page_by_id(p.id);
	REQUIRE(restored.has_value());
	CHECK(restored->id == p.id);
	CHECK(restored->title == "Gone");
	// The restore is written down too, so the history keeps describing every
	// change made through this path.
	CHECK(revisions.history_for(admin::entity_kind::page, p.id).size() == 2);
}

TEST_CASE("reverting a robot restores its fields and appends a revision")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	robot_entry r;
	r.year        = 2024;
	r.name        = "Hydra";
	r.slug        = "hydra";
	r.description = "Original description.";
	r.id          = content.add_robot(r);

	const auto rev = revisions.record(admin::entity_kind::robot, r.id,
	                                  admin::to_json(*content.find_robot_by_id(r.id)), 7, "Before");

	auto edited        = *content.find_robot_by_id(r.id);
	edited.name        = "Hydra II";
	edited.description = "Changed description.";
	content.update_robot(edited);

	REQUIRE(admin::revert_to(rev, content, revisions, 7));

	const auto restored = content.find_robot_by_id(r.id);
	REQUIRE(restored.has_value());
	CHECK(restored->name == "Hydra");
	CHECK(restored->description == "Original description.");

	const auto history = revisions.history_for(admin::entity_kind::robot, r.id);
	REQUIRE(history.size() == 2);
	CHECK(history[0].summary == "State before an attempted revert to revision 1");
	// The appended revision holds what the revert overwrote, so the revert is
	// itself revertible — the same guarantee the page path gives.
	const auto undo = admin::robot_from_json(history[0].snapshot_json);
	REQUIRE(undo.has_value());
	CHECK(undo->name == "Hydra II");
}

TEST_CASE("reverting a sponsor restores its fields and appends a revision")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	sponsor_entry s;
	s.name       = "Acme Tooling";
	s.tier       = "gold";
	s.sort_order = 1;
	s.id         = content.add_sponsor(s);

	const auto rev = revisions.record(admin::entity_kind::sponsor, s.id,
	                                  admin::to_json(*content.find_sponsor_by_id(s.id)), 7, "Before");

	auto edited = *content.find_sponsor_by_id(s.id);
	edited.tier = "bronze";
	content.update_sponsor(edited);

	REQUIRE(admin::revert_to(rev, content, revisions, 7));

	CHECK(content.find_sponsor_by_id(s.id)->tier == "gold");
	const auto history = revisions.history_for(admin::entity_kind::sponsor, s.id);
	REQUIRE(history.size() == 2);
	const auto undo = admin::sponsor_from_json(history[0].snapshot_json);
	REQUIRE(undo.has_value());
	CHECK(undo->tier == "bronze");
}

TEST_CASE("reverting an event restores its fields and appends a revision")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	event_entry e;
	e.title     = "District Qualifier";
	e.starts_at = Wt::WDateTime::fromString("2026-03-14T09:00", admin::datetime_format);
	e.location  = "Northtown High";
	e.season    = 2026;
	e.kind      = "competition";
	e.id        = content.add_event(e);

	const auto rev = revisions.record(admin::entity_kind::event, e.id,
	                                  admin::to_json(*content.find_event_by_id(e.id)), 7, "Before");

	auto edited     = *content.find_event_by_id(e.id);
	edited.location = "Somewhere else";
	content.update_event(edited);

	REQUIRE(admin::revert_to(rev, content, revisions, 7));

	const auto restored = content.find_event_by_id(e.id);
	REQUIRE(restored.has_value());
	CHECK(restored->location == "Northtown High");
	// Times round-trip through the snapshot's minute-resolution format, so a
	// revert that dropped them would leave an event with no start date at
	// all rather than a wrong one.
	CHECK(restored->starts_at.isValid());
	CHECK(restored->starts_at.toString(admin::datetime_format).toUTF8() == "2026-03-14T09:00");

	const auto history = revisions.history_for(admin::entity_kind::event, e.id);
	REQUIRE(history.size() == 2);
	const auto undo = admin::event_from_json(history[0].snapshot_json);
	REQUIRE(undo.has_value());
	CHECK(undo->location == "Somewhere else");
}

TEST_CASE("a corrupt snapshot is refused for every kind, not only pages")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	robot_entry r;
	r.slug = "hydra";
	r.name = "Hydra";
	r.id   = content.add_robot(r);

	sponsor_entry s;
	s.name = "Acme Tooling";
	s.id   = content.add_sponsor(s);

	event_entry e;
	e.title = "District Qualifier";
	e.id    = content.add_event(e);

	CHECK_FALSE(admin::revert_to(revisions.record(admin::entity_kind::robot, r.id, "{not json", 7, "x"), content,
	                             revisions, 7));
	CHECK_FALSE(admin::revert_to(revisions.record(admin::entity_kind::sponsor, s.id, "{not json", 7, "x"), content,
	                             revisions, 7));
	CHECK_FALSE(admin::revert_to(revisions.record(admin::entity_kind::event, e.id, "{not json", 7, "x"), content,
	                             revisions, 7));

	// Untouched, and no revert revision appended to any of the three.
	CHECK(content.find_robot_by_id(r.id)->name == "Hydra");
	CHECK(content.find_sponsor_by_id(s.id)->name == "Acme Tooling");
	CHECK(content.find_event_by_id(e.id)->title == "District Qualifier");
	CHECK(revisions.history_for(admin::entity_kind::robot, r.id).size() == 1);
	CHECK(revisions.history_for(admin::entity_kind::sponsor, s.id).size() == 1);
	CHECK(revisions.history_for(admin::entity_kind::event, e.id).size() == 1);
}

TEST_CASE("reverting to a slug another page has since taken is refused")
{
	// Nothing in the schema enforces slug uniqueness, and content_db::find_page
	// resolves a slug through Dbo's resultValue(), which THROWS on a multi-row
	// result. A duplicate therefore does not hide one page — it 500s BOTH, and
	// /admin/pages/<slug> with them, so the CMS cannot be used to undo it.
	//
	// page_editor::save() refuses a duplicate for exactly this reason. A revert
	// is the other way a slug gets written, and every step below is permitted
	// by the UI.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry a;
	a.slug  = "frc";
	a.title = "FRC";
	a.id    = content.add_page(a);

	// A revision snapshots page A while it still holds 'frc'.
	admin::page_snapshot before;
	before.page    = *content.find_page_by_id(a.id);
	const auto rev = revisions.record(admin::entity_kind::page, a.id, admin::to_json(before), 7, "Before rename");

	// The coach renames A, freeing the slug...
	auto renamed = *content.find_page_by_id(a.id);
	renamed.slug = "frc-2024";
	content.update_page(renamed);

	// ...and creates page B on it.
	page_entry b;
	b.slug  = "frc";
	b.title = "FRC 2025";
	b.id    = content.add_page(b);

	// Reverting A now would put two pages on 'frc'.
	CHECK_FALSE(admin::revert_to(rev, content, revisions, 7));

	CHECK(content.find_page_by_id(a.id)->slug == "frc-2024");
	CHECK(content.find_page_by_id(b.id)->slug == "frc");
	// Refused before anything was recorded, so the history is untouched too.
	CHECK(revisions.history_for(admin::entity_kind::page, a.id).size() == 1);

	// find_page() is the call that would throw. Exercised directly, because
	// "two rows share a slug" is only a bug through what it does to this.
	CHECK(content.find_page("frc").has_value());
	CHECK(content.find_page("frc-2024").has_value());
}

TEST_CASE("a page may always be reverted to the slug it already holds")
{
	// The other half of the guard: the scan must exclude the page being
	// reverted, or an ordinary revert of a page whose slug never changed would
	// see the page's own row and refuse.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "Original title";
	p.id    = content.add_page(p);

	admin::page_snapshot before;
	before.page    = *content.find_page_by_id(p.id);
	const auto rev = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "Before");

	auto edited  = *content.find_page_by_id(p.id);
	edited.title = "Changed title";
	content.update_page(edited);

	REQUIRE(admin::revert_to(rev, content, revisions, 7));
	CHECK(content.find_page_by_id(p.id)->title == "Original title");
	CHECK(content.find_page_by_id(p.id)->slug == "frc");
}

TEST_CASE("reverting to a slug another robot has since taken is refused")
{
	// content_db::find_robot resolves through resultValue() exactly as
	// find_page does, so a duplicate robot slug 500s /robots/<slug> for both.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	robot_entry a;
	a.slug = "hydra";
	a.name = "Hydra";
	a.year = 2024;
	a.id   = content.add_robot(a);

	const auto rev = revisions.record(admin::entity_kind::robot, a.id,
	                                  admin::to_json(*content.find_robot_by_id(a.id)), 7, "Before");

	auto renamed = *content.find_robot_by_id(a.id);
	renamed.slug = "hydra-2024";
	content.update_robot(renamed);

	robot_entry b;
	b.slug = "hydra";
	b.name = "Hydra II";
	b.year = 2025;
	b.id   = content.add_robot(b);

	CHECK_FALSE(admin::revert_to(rev, content, revisions, 7));

	CHECK(content.find_robot_by_id(a.id)->slug == "hydra-2024");
	CHECK(content.find_robot_by_id(b.id)->slug == "hydra");
	CHECK(revisions.history_for(admin::entity_kind::robot, a.id).size() == 1);
	CHECK(content.find_robot("hydra").has_value());
}

TEST_CASE("a revert that cannot complete leaves the page whole, not blanked")
{
	// The window this test exists for: revert_to deletes every section before
	// re-adding the snapshot's, and between those two loops the page has ZERO
	// sections. As separate transactions, anything that throws in that gap —
	// a crash, a backend error, another connection holding the write lock —
	// leaves a blanked page, with the revert's own revision already recorded
	// as though it had worked.
	//
	// Reproduced the way it actually happens in production: a SECOND
	// connection to the same file holds the write lock for longer than the
	// busy timeout, so the writes inside revert_to fail. Same technique as
	// this file's lock-ordering test and test_user_db's demotion race —
	// ":memory:" is private to one connection and cannot reproduce it.
	const auto db_path = unique_temp_db_path("ntr-test-revert-rollback");
	std::filesystem::remove(db_path);

	// Deliberately NOT the same file. revision_db takes BEGIN IMMEDIATE, so
	// sharing the file would have record() throw on the blocker's lock before
	// any content was touched — which is a refusal worth having, but not the
	// window this test is about. Split, record() succeeds and the failure
	// lands where the page is mid-way through being rebuilt.
	content_db         content{db_path.string()};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "Original title";
	p.id    = content.add_page(p);

	section_entry first;
	first.page_id = p.id;
	first.ordinal = 1;
	first.type    = "text";
	first.body    = "First.";
	content.add_section(first);

	section_entry second;
	second.page_id = p.id;
	second.ordinal = 2;
	second.type    = "text";
	second.body    = "Second.";
	content.add_section(second);

	admin::page_snapshot before;
	before.page     = *content.find_page_by_id(p.id);
	before.sections = content.load_sections(p.id);
	const auto rev  = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "Before");

	auto edited  = *content.find_page_by_id(p.id);
	edited.title = "Changed title";
	content.update_page(edited);

	{
		// The blocker: an independent connection that takes SQLite's write
		// lock and holds it. flush() issues the INSERT now and leaves the
		// transaction open, so the lock is genuinely held.
		Wt::Dbo::Session blocker;
		blocker.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
		blocker.mapClass<page_record>("page");

		Wt::Dbo::Transaction t_blocker{blocker};
		auto                 row = std::make_unique<page_record>();
		row->slug                = "blocker";
		row->title               = "Blocker";
		blocker.add(std::move(row));
		blocker.flush();

		// revert_to must not let the resulting error escape into a Wt event
		// handler, and must not report success.
		CHECK_FALSE(admin::revert_to(rev, content, revisions, 7));

		t_blocker.rollback();
	}

	// The property. Whatever failed, the page still has BOTH its sections and
	// its title — not zero sections, which is what an unscoped revert would
	// have left behind.
	const auto sections = content.load_sections(p.id);
	CHECK(sections.size() == 2);
	CHECK(content.find_page_by_id(p.id)->title == "Changed title");

	std::filesystem::remove(db_path);
}

TEST_CASE("a refused revert does not claim in the history that it happened")
{
	// The revision recorded before a revert is committed BEFORE the write is
	// attempted, and deliberately so: recording afterwards would risk a revert
	// that happened and was never written down. The consequence is that a
	// refused or rolled-back revert leaves that row behind, and the row must
	// therefore describe STATE rather than an action — or the history asserts
	// something that did not happen, on the same screen that is simultaneously
	// reporting that nothing was reverted.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry a;
	a.slug  = "frc";
	a.title = "FRC";
	a.id    = content.add_page(a);

	admin::page_snapshot before;
	before.page    = *content.find_page_by_id(a.id);
	const auto rev = revisions.record(admin::entity_kind::page, a.id, admin::to_json(before), 7, "Before rename");

	auto renamed = *content.find_page_by_id(a.id);
	renamed.slug = "frc-2024";
	content.update_page(renamed);

	page_entry b;
	b.slug  = "frc";
	b.title = "FRC 2025";
	b.id    = content.add_page(b);

	REQUIRE_FALSE(admin::revert_to(rev, content, revisions, 7));

	// This refusal happens before anything is recorded, so there is nothing
	// to word truthfully — the strongest possible answer.
	const auto history = revisions.history_for(admin::entity_kind::page, a.id);
	REQUIRE(history.size() == 1);
	CHECK(history[0].summary == "Before rename");
}

TEST_CASE("the row a rolled-back revert leaves behind describes state, not an action")
{
	// The refusal that CANNOT be caught before recording: the write itself
	// fails. The row is already committed, so the only thing that can make it
	// honest is its wording.
	const auto db_path = unique_temp_db_path("ntr-test-revert-honest-summary");
	std::filesystem::remove(db_path);

	content_db         content{db_path.string()};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "Original title";
	p.id    = content.add_page(p);

	admin::page_snapshot before;
	before.page     = *content.find_page_by_id(p.id);
	before.sections = content.load_sections(p.id);
	const auto rev  = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "Before");

	auto edited  = *content.find_page_by_id(p.id);
	edited.title = "Changed title";
	content.update_page(edited);

	{
		Wt::Dbo::Session blocker;
		blocker.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
		blocker.mapClass<page_record>("page");

		Wt::Dbo::Transaction t_blocker{blocker};
		auto                 row = std::make_unique<page_record>();
		row->slug                = "blocker";
		row->title               = "Blocker";
		blocker.add(std::move(row));
		blocker.flush();

		admin::revert_error reason = admin::revert_error::none;
		REQUIRE_FALSE(admin::revert_to(rev, content, revisions, 7, &reason));
		CHECK(reason == admin::revert_error::write_failed);

		t_blocker.rollback();
	}

	const auto history = revisions.history_for(admin::entity_kind::page, p.id);
	REQUIRE(history.size() == 2);
	// The row exists, and says what it actually is: the state as it stood when
	// a revert was attempted. NOT "Revert to revision 1", which would have the
	// history record an action that was rolled back.
	CHECK(history[0].summary == "State before an attempted revert to revision 1");
	// And its snapshot is the live state, so nothing has been lost either.
	const auto held = admin::page_from_json(history[0].snapshot_json);
	REQUIRE(held.has_value());
	CHECK(held->page.title == "Changed title");

	std::filesystem::remove(db_path);
}

TEST_CASE("a robot revert that cannot write reports write_failed, never an escaped throw")
{
	// The page path caught a lock timeout and said write_failed; the robot,
	// sponsor and event path let it escape into the click handler, where Wt
	// answers with its internal-error page (review #22).
	const auto db_path = unique_temp_db_path("ntr-test-revert-robot-locked");
	std::filesystem::remove(db_path);

	content_db         content{db_path.string()};
	admin::revision_db revisions{":memory:"};

	robot_entry r;
	r.slug         = "hydra";
	r.name         = "Hydra";
	r.year         = 2024;
	r.id           = content.add_robot(r);
	const auto rev = revisions.record(admin::entity_kind::robot, r.id, admin::to_json(r), 7, "Before");

	auto edited = *content.find_robot_by_id(r.id);
	edited.name = "Renamed";
	content.update_robot(edited);

	{
		Wt::Dbo::Session blocker;
		blocker.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
		Wt::Dbo::Transaction t_blocker{blocker};
		blocker.execute("update robot set name = 'Blocker' where id = ?").bind(r.id);

		admin::revert_error reason   = admin::revert_error::none;
		bool                reverted = true;
		CHECK_NOTHROW(reverted = admin::revert_to(rev, content, revisions, 7, &reason));
		CHECK_FALSE(reverted);
		CHECK(reason == admin::revert_error::write_failed);

		t_blocker.rollback();
	}
	CHECK(content.find_robot_by_id(r.id)->name == "Renamed");
	std::filesystem::remove(db_path);
}

TEST_CASE("every refusal reports the reason that actually applies")
{
	// One message covering five refusals told a coach who hit the slug
	// conflict that the snapshot was unreadable AND that the content was
	// deleted — both false, with the reason they could have acted on going
	// only to stderr.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry a;
	a.slug  = "frc";
	a.title = "FRC";
	a.id    = content.add_page(a);

	admin::revert_error reason = admin::revert_error::none;

	CHECK_FALSE(admin::revert_to(9999, content, revisions, 7, &reason));
	CHECK(reason == admin::revert_error::unknown_revision);

	const auto corrupt = revisions.record(admin::entity_kind::page, a.id, "{not json", 7, "Corrupt");
	CHECK_FALSE(admin::revert_to(corrupt, content, revisions, 7, &reason));
	CHECK(reason == admin::revert_error::unreadable_snapshot);

	// Wrong kind is the same refusal as corrupt: the snapshot cannot be read
	// AS THIS KIND, which is the property that matters.
	robot_entry r;
	r.slug             = "hydra";
	r.name             = "Hydra";
	r.id               = content.add_robot(r);
	const auto crossed = revisions.record(admin::entity_kind::page, a.id, admin::to_json(r), 7, "Wrong kind");
	CHECK_FALSE(admin::revert_to(crossed, content, revisions, 7, &reason));
	CHECK(reason == admin::revert_error::unreadable_snapshot);

	// Slug taken by another page.
	admin::page_snapshot before;
	before.page    = *content.find_page_by_id(a.id);
	const auto rev = revisions.record(admin::entity_kind::page, a.id, admin::to_json(before), 7, "Before rename");

	auto renamed = *content.find_page_by_id(a.id);
	renamed.slug = "frc-2024";
	content.update_page(renamed);

	page_entry b;
	b.slug  = "frc";
	b.title = "FRC 2025";
	b.id    = content.add_page(b);

	CHECK_FALSE(admin::revert_to(rev, content, revisions, 7, &reason));
	CHECK(reason == admin::revert_error::slug_unusable);

	// Entity deleted. Deleting it no longer refuses on its own — revert_to
	// restores a deleted entity now — but page b above still holds the slug
	// this revision would restore, so the slug rule refuses it, and that rule
	// applies to a restore exactly as it does to a revert.
	content.delete_page(a.id);
	CHECK_FALSE(admin::revert_to(rev, content, revisions, 7, &reason));
	CHECK(reason == admin::revert_error::slug_unusable);
	// Refused means refused: the page is still gone.
	CHECK_FALSE(content.find_page_by_id(a.id).has_value());

	// A successful revert clears it, so a caller reading the reason after a
	// true return is never looking at a stale value.
	const auto ok_rev  = revisions.record(admin::entity_kind::robot, r.id,
	                                      admin::to_json(*content.find_robot_by_id(r.id)), 7, "Before");
	auto       touched = *content.find_robot_by_id(r.id);
	touched.name       = "Hydra II";
	content.update_robot(touched);

	reason = admin::revert_error::write_failed;
	CHECK(admin::revert_to(ok_rev, content, revisions, 7, &reason));
	CHECK(reason == admin::revert_error::none);
}

TEST_CASE("a revert cannot restore a slug that has since become reserved")
{
	// Milder than the uniqueness collision — this shadows the page rather than
	// 500ing two of them — but it is the same class of bug, and it is the rule
	// page_editor::save() applies that the first version of this guard did not
	// copy. Wt's httpd answers under a mounted prefix before the request
	// reaches the application, silently and with no redirect.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	const auto reserved = paths::reserved_slugs();
	REQUIRE_FALSE(reserved.empty());
	const auto taken = *reserved.begin();

	// Seeded straight into the database, exactly as a slug that was legal when
	// it was written and became reserved when a new prefix was mounted.
	page_entry p;
	p.slug  = taken;
	p.title = "Old page";
	p.id    = content.add_page(p);

	admin::page_snapshot before;
	before.page    = *content.find_page_by_id(p.id);
	const auto rev = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "Before");

	auto renamed = *content.find_page_by_id(p.id);
	renamed.slug = "old-page";
	content.update_page(renamed);

	admin::revert_error reason = admin::revert_error::none;
	CHECK_FALSE(admin::revert_to(rev, content, revisions, 7, &reason));
	CHECK(reason == admin::revert_error::slug_unusable);
	CHECK(content.find_page_by_id(p.id)->slug == "old-page");
}

TEST_CASE("a revert cannot restore a slug no URL can carry")
{
	// A slash above all: the path would parse as two segments and never reach
	// the page. The third rule page_editor::save() applies.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "frc/2024";
	p.title = "FRC";
	p.id    = content.add_page(p);

	admin::page_snapshot before;
	before.page    = *content.find_page_by_id(p.id);
	const auto rev = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "Before");

	auto renamed = *content.find_page_by_id(p.id);
	renamed.slug = "frc-2024";
	content.update_page(renamed);

	admin::revert_error reason = admin::revert_error::none;
	CHECK_FALSE(admin::revert_to(rev, content, revisions, 7, &reason));
	CHECK(reason == admin::revert_error::slug_unusable);
	CHECK(content.find_page_by_id(p.id)->slug == "frc-2024");
}

TEST_CASE("each refusal reason has its own sentence and none of them is empty")
{
	// describe() is what the screen puts in front of a coach. A reason that
	// fell through to a shared default would put the whole finding back.
	const std::array<admin::revert_error, 5> refusals{
	  admin::revert_error::unknown_revision, admin::revert_error::unreadable_snapshot, admin::revert_error::id_taken,
	  admin::revert_error::slug_unusable, admin::revert_error::write_failed};

	std::set<std::string> seen;
	for(const auto reason: refusals)
	{
		const std::string sentence{admin::describe(reason)};
		INFO("reason " << static_cast<int>(reason) << ": " << sentence);
		CHECK_FALSE(sentence.empty());
		CHECK(seen.insert(sentence).second);
	}

	// The one reachable purely through ordinary use of the CMS is the one that
	// has to say what to DO about it.
	const std::string slug_message{admin::describe(admin::revert_error::slug_unusable)};
	CHECK(slug_message.find("web address") != std::string::npos);
	CHECK(slug_message.find("Rename") != std::string::npos);
	// And it must not repeat what the old single message wrongly claimed.
	CHECK(slug_message.find("deleted") == std::string::npos);
	CHECK(slug_message.find("could not be read") == std::string::npos);
}

TEST_CASE("a revision written before ids existed still reverts")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "Original title";
	p.id    = content.add_page(p);

	section_entry s;
	s.page_id = p.id;
	s.ordinal = 1;
	s.type    = "text";
	s.body    = "Original body.";
	s.id      = content.add_section(s);

	// The snapshot format before section ids: no "id" on a section.
	const auto rev = revisions.record(
	  admin::entity_kind::page, p.id,
	  R"({"entity_kind":"page","page":{"slug":"frc","title":"Original title","nav_label":"","meta_description":"","nav_order":0,"published":false},"sections":[{"ordinal":1,"type":"text","heading":"","body":"Original body.","asset_key":""}]})",
	  7, "Old snapshot");

	auto edited  = *content.find_page_by_id(p.id);
	edited.title = "Changed title";
	content.update_page(edited);
	auto edited_section = content.load_sections(p.id)[0];
	edited_section.body = "Changed body.";
	content.update_section(edited_section);

	REQUIRE(admin::revert_to(rev, content, revisions, 7));
	CHECK(content.find_page_by_id(p.id)->title == "Original title");
	const auto sections = content.load_sections(p.id);
	REQUIRE(sections.size() == 1);
	CHECK(sections[0].body == "Original body.");
}

TEST_CASE("a revision carrying section ids reverts without trusting them")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "Original title";
	p.id    = content.add_page(p);
	section_entry s;
	s.page_id = p.id;
	s.ordinal = 1;
	s.type    = "text";
	s.body    = "Original body.";
	s.id      = content.add_section(s);

	admin::page_snapshot before;
	before.page           = *content.find_page_by_id(p.id);
	before.sections       = content.load_sections(p.id);
	before.sections[0].id = 99999; // an identity that matches no live row
	const auto rev        = revisions.record(admin::entity_kind::page, p.id, admin::to_json(before), 7, "With ids");

	auto edited_section = content.load_sections(p.id)[0];
	edited_section.body = "Changed body.";
	content.update_section(edited_section);

	REQUIRE(admin::revert_to(rev, content, revisions, 7));
	const auto sections = content.load_sections(p.id);
	REQUIRE(sections.size() == 1);
	CHECK(sections[0].body == "Original body.");
}

TEST_CASE("latest_revision_id is the newest id for that entity, nullopt when none")
{
	admin::revision_db db{":memory:"};
	CHECK_FALSE(db.latest_revision_id(admin::entity_kind::page, 1).has_value());
	db.record(admin::entity_kind::page, 1, "{}", 7, "a");
	const auto b = db.record(admin::entity_kind::page, 1, "{}", 7, "b");
	db.record(admin::entity_kind::page, 2, "{}", 7, "c");
	CHECK(db.latest_revision_id(admin::entity_kind::page, 1) == b);
	CHECK_FALSE(db.latest_revision_id(admin::entity_kind::robot, 1).has_value());
}

TEST_CASE("every reorder summary is a reorder for History and skipped by latest_revision_id")
{
	// One list: is_reorder_summary and latest_revision_id's filter must
	// agree on every entry, so a third list's summary cannot be added to
	// one and not the other.
	REQUIRE_FALSE(admin::reorder_summaries.empty());
	for(const auto summary: admin::reorder_summaries)
	{
		CHECK(admin::is_reorder_summary(summary));
		admin::revision_db db{":memory:"};
		const auto         edit = db.record(admin::entity_kind::sponsor, 3, "{}", 7, "Edited");
		db.record(admin::entity_kind::sponsor, 3, "{}", 7, std::string{summary});
		CHECK(db.latest_revision_id(admin::entity_kind::sponsor, 3) == edit);
	}
	CHECK_FALSE(admin::is_reorder_summary("Edited"));
}

TEST_CASE("a revert keeps a robot's, sponsor's and event's current Live / Not on site")
{
	// A snapshot taken while the item was Live, reverted after it was taken
	// off the site: the content comes back, the item stays Not on site. And
	// the other way: a Live item reverted to a Not-on-site snapshot stays
	// Live. Only the publish step changes it.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	robot_entry r;
	r.name = "Hydra";
	r.slug = "hydra";
	r.id   = content.add_robot(r);
	const auto robot_rev =
	  revisions.record(admin::entity_kind::robot, r.id, admin::to_json(*content.find_robot_by_id(r.id)), 7, "Live");
	auto hidden_robot      = *content.find_robot_by_id(r.id);
	hidden_robot.name      = "Hydra II";
	hidden_robot.published = false;
	REQUIRE(content.update_robot(hidden_robot));

	sponsor_entry s;
	s.name                  = "Acme";
	s.tier                  = "Business";
	s.published             = false;
	s.id                    = content.add_sponsor(s);
	const auto sponsor_rev  = revisions.record(admin::entity_kind::sponsor, s.id,
	                                           admin::to_json(*content.find_sponsor_by_id(s.id)), 7, "Not on site");
	auto       live_sponsor = *content.find_sponsor_by_id(s.id);
	live_sponsor.name       = "Acme Tooling";
	live_sponsor.published  = true;
	REQUIRE(content.update_sponsor(live_sponsor));

	event_entry e;
	e.title = "Kickoff";
	e.id    = content.add_event(e);
	const auto event_rev =
	  revisions.record(admin::entity_kind::event, e.id, admin::to_json(*content.find_event_by_id(e.id)), 7, "Live");
	auto hidden_event      = *content.find_event_by_id(e.id);
	hidden_event.title     = "Kickoff II";
	hidden_event.published = false;
	REQUIRE(content.update_event(hidden_event));

	REQUIRE(admin::revert_to(robot_rev, content, revisions, 7));
	REQUIRE(admin::revert_to(sponsor_rev, content, revisions, 7));
	REQUIRE(admin::revert_to(event_rev, content, revisions, 7));

	CHECK(content.find_robot_by_id(r.id)->name == "Hydra");
	CHECK_FALSE(content.find_robot_by_id(r.id)->published);
	CHECK(content.find_sponsor_by_id(s.id)->name == "Acme");
	CHECK(content.find_sponsor_by_id(s.id)->published);
	CHECK(content.find_event_by_id(e.id)->title == "Kickoff");
	CHECK_FALSE(content.find_event_by_id(e.id)->published);
}

TEST_CASE("a sponsor's revert keeps its place in the list, and a tier it restores puts it last there")
{
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	sponsor_entry s;
	s.name       = "Acme";
	s.tier       = "Business";
	s.sort_order = 1;
	s.published  = true;
	s.id         = content.add_sponsor(s);
	sponsor_entry other;
	other.name        = "Beacon";
	other.tier        = "Business";
	other.sort_order  = 2;
	const auto beacon = content.add_sponsor(other);
	other.name        = "NASA";
	other.tier        = "Foundations";
	other.sort_order  = 3;
	content.add_sponsor(other);

	const auto rev = revisions.record(admin::entity_kind::sponsor, s.id,
	                                  admin::to_json(*content.find_sponsor_by_id(s.id)), 7, "Before");
	// The list then puts Acme second, and its name changes.
	REQUIRE(content.reorder_sponsors("Business", {beacon, s.id}));
	auto renamed = *content.find_sponsor_by_id(s.id);
	renamed.name = "Acme Tooling";
	REQUIRE(content.update_sponsor(renamed));
	REQUIRE(admin::revert_to(rev, content, revisions, 7));
	CHECK(content.find_sponsor_by_id(s.id)->name == "Acme");
	CHECK(content.find_sponsor_by_id(s.id)->sort_order == 2);

	// A revert that puts back another tier: last in it.
	const auto foundations = revisions.record(admin::entity_kind::sponsor, beacon,
	                                          R"({"entity_kind":"sponsor","name":"Beacon","tier":"Foundations",)"
	                                          R"("url":"","logo_asset_key":"","sort_order":1,"published":true})",
	                                          7, "Was a foundation");
	REQUIRE(admin::revert_to(foundations, content, revisions, 7));
	CHECK(content.find_sponsor_by_id(beacon)->tier == "Foundations");
	CHECK(content.find_sponsor_by_id(beacon)->sort_order == 4);
}

TEST_CASE("restoring a deleted robot, sponsor or event brings it back Not on site")
{
	// No current value to keep: it comes back as a new item starts, and the
	// restore's own revision says so.
	content_db         content{":memory:"};
	admin::revision_db revisions{":memory:"};

	robot_entry r;
	r.name = "Hydra";
	r.slug = "hydra";
	r.id   = content.add_robot(r);
	const auto robot_rev =
	  revisions.record(admin::entity_kind::robot, r.id, admin::to_json(*content.find_robot_by_id(r.id)), 7, "Live");
	REQUIRE(content.delete_robot(r.id));

	sponsor_entry s;
	s.name                 = "Acme";
	s.id                   = content.add_sponsor(s);
	const auto sponsor_rev = revisions.record(admin::entity_kind::sponsor, s.id,
	                                          admin::to_json(*content.find_sponsor_by_id(s.id)), 7, "Live");
	REQUIRE(content.delete_sponsor(s.id));

	event_entry e;
	e.title = "Kickoff";
	e.id    = content.add_event(e);
	const auto event_rev =
	  revisions.record(admin::entity_kind::event, e.id, admin::to_json(*content.find_event_by_id(e.id)), 7, "Live");
	REQUIRE(content.delete_event(e.id));

	REQUIRE(admin::revert_to(robot_rev, content, revisions, 7));
	REQUIRE(admin::revert_to(sponsor_rev, content, revisions, 7));
	REQUIRE(admin::revert_to(event_rev, content, revisions, 7));

	REQUIRE(content.find_robot_by_id(r.id).has_value());
	CHECK_FALSE(content.find_robot_by_id(r.id)->published);
	CHECK_FALSE(content.find_sponsor_by_id(s.id)->published);
	CHECK_FALSE(content.find_event_by_id(e.id)->published);

	const auto recorded =
	  admin::robot_from_json(revisions.history_for(admin::entity_kind::robot, r.id)[0].snapshot_json);
	REQUIRE(recorded.has_value());
	CHECK_FALSE(recorded->published);
}
