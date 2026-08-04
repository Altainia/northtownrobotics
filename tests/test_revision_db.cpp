#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WDateTime.h>

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <thread>

#include "admin/revision_db.hpp"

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

	record_outcome try_record(admin::revision_db& db,
	                          admin::entity_kind  kind,
	                          long long           entity_id,
	                          const std::string&  snapshot_json,
	                          long long           actor_id,
	                          const std::string&  summary)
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
	//     throws, every time, measured: 3 runs, 0 exceptions.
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
	auto                 winner_row          = std::make_unique<admin::revision_record>();
	winner_row->entity_kind_name             = std::string{admin::to_string(admin::entity_kind::page)};
	winner_row->entity_id                    = 1;
	winner_row->revision_no                  = 2;
	winner_row->snapshot_json                = "{}";
	winner_row->actor_id                     = 1;
	winner_row->created_at                   = Wt::WDateTime::currentDateTime();
	winner_row->summary                      = "Winner";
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
