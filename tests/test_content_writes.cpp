#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <thread>

#include <stdexcept>
#include <string>

#include "content/content_db.hpp"
#include "temp_path.hpp"

namespace
{
	long long seed_page(content_db& db, const std::string& slug, bool published)
	{
		page_entry p;
		p.slug      = slug;
		p.title     = "Title " + slug;
		p.nav_label = "Nav " + slug;
		p.nav_order = 1;
		p.published = published;
		return db.add_page(p);
	}

	long long seed_section(content_db& db, long long page_id, int ordinal, const std::string& type)
	{
		section_entry s;
		s.page_id = page_id;
		s.ordinal = ordinal;
		s.type    = type;
		s.heading = "Heading " + std::to_string(ordinal);
		return db.add_section(s);
	}
} // namespace

TEST_CASE("a page's editable fields round-trip through update_page")
{
	content_db db{":memory:"};
	const auto id = seed_page(db, "frc", false);

	auto page = db.find_page_by_id(id);
	REQUIRE(page.has_value());

	page->title            = "FRC Team 5098";
	page->nav_label        = "FRC";
	page->meta_description = "Our FIRST Robotics Competition team.";
	page->nav_order        = 4;
	page->published        = true;
	CHECK(db.update_page(*page));

	const auto reloaded = db.find_page_by_id(id);
	REQUIRE(reloaded.has_value());
	CHECK(reloaded->title == "FRC Team 5098");
	CHECK(reloaded->nav_label == "FRC");
	CHECK(reloaded->meta_description == "Our FIRST Robotics Competition team.");
	CHECK(reloaded->nav_order == 4);
	CHECK(reloaded->published);
}

TEST_CASE("updating an absent page reports failure rather than inserting one")
{
	content_db db{":memory:"};

	page_entry ghost;
	ghost.id    = 9999;
	ghost.slug  = "ghost";
	ghost.title = "Ghost";
	CHECK_FALSE(db.update_page(ghost));
	CHECK(db.page_count() == 0);
}

TEST_CASE("deleting a page deletes its sections too")
{
	content_db db{":memory:"};
	const auto id = seed_page(db, "frc", true);
	seed_section(db, id, 1, "hero");
	seed_section(db, id, 2, "text");

	REQUIRE(db.load_sections(id).size() == 2);
	CHECK(db.delete_page(id));

	// Orphaned sections would be invisible — nothing loads a section except
	// through its page — but they would come back if the id were reused.
	CHECK(db.load_sections(id).empty());
	CHECK_FALSE(db.find_page_by_id(id).has_value());
}

TEST_CASE("renumbering sections closes gaps left by a delete")
{
	content_db db{":memory:"};
	const auto page = seed_page(db, "frc", true);
	seed_section(db, page, 1, "hero");
	const auto middle = seed_section(db, page, 2, "text");
	seed_section(db, page, 3, "cards");

	CHECK(db.delete_section(middle));
	db.renumber_sections(page);

	const auto sections = db.load_sections(page);
	REQUIRE(sections.size() == 2);
	// Contiguous from 1: the editor's reorder field asks a coach to type an
	// ordinal, and gaps make that arithmetic wrong in a way that shows up as
	// sections jumping when saved.
	CHECK(sections[0].ordinal == 1);
	CHECK(sections[1].ordinal == 2);
	CHECK(sections[0].type == "hero");
	CHECK(sections[1].type == "cards");
}

TEST_CASE("renumbering breaks a tied ordinal by insertion order")
{
	content_db db{":memory:"};
	const auto page = seed_page(db, "frc", true);

	// Two sections sharing ordinal 2 — a coach can produce this by typing the
	// same number into the no-JS reorder field for both. "first" is inserted
	// (and therefore gets the lower id) ahead of "second".
	seed_section(db, page, 2, "first");
	seed_section(db, page, 2, "second");
	seed_section(db, page, 1, "third");

	db.renumber_sections(page);

	const auto sections = db.load_sections(page);
	REQUIRE(sections.size() == 3);
	// Deterministic order: ordinal 1 first, then the tied pair broken by id
	// (insertion order) rather than left to whatever SQLite happens to
	// return — without the "ordinal, id" tie-break this could shuffle
	// between queries.
	CHECK(sections[0].type == "third");
	CHECK(sections[1].type == "first");
	CHECK(sections[2].type == "second");
	CHECK(sections[0].ordinal == 1);
	CHECK(sections[1].ordinal == 2);
	CHECK(sections[2].ordinal == 3);
}

TEST_CASE("a section's type and body round-trip through update_section")
{
	content_db db{":memory:"};
	const auto page = seed_page(db, "frc", true);
	const auto id   = seed_section(db, page, 1, "text");

	auto sections = db.load_sections(page);
	REQUIRE(sections.size() == 1);

	sections[0].type      = "gallery";
	sections[0].heading   = "Season photos";
	sections[0].body      = "Pictures from **2025**.";
	sections[0].asset_key = "2025";
	CHECK(db.update_section(sections[0]));

	const auto reloaded = db.load_sections(page);
	REQUIRE(reloaded.size() == 1);
	CHECK(reloaded[0].type == "gallery");
	CHECK(reloaded[0].heading == "Season photos");
	CHECK(reloaded[0].body == "Pictures from **2025**.");
	CHECK(reloaded[0].asset_key == "2025");
	CHECK(reloaded[0].id == id);
}

TEST_CASE("robots, sponsors and events round-trip through their updates")
{
	content_db db{":memory:"};

	robot_entry r;
	r.year              = 2025;
	r.name              = "Unnamed Robot";
	r.slug              = "unnamed-robot-2025";
	r.season            = "2025";
	r.description       = "NEEDS-INPUT";
	const auto robot_id = db.add_robot(r);

	auto robot = db.find_robot_by_id(robot_id);
	REQUIRE(robot.has_value());
	robot->name  = "Stinger";
	robot->specs = "Swerve drive.";
	CHECK(db.update_robot(*robot));
	CHECK(db.find_robot_by_id(robot_id)->name == "Stinger");
	CHECK(db.find_robot_by_id(robot_id)->specs == "Swerve drive.");

	sponsor_entry s;
	s.name                = "Example Foundation";
	s.tier                = "Foundations";
	s.url                 = "https://example.org";
	const auto sponsor_id = db.add_sponsor(s);

	auto sponsor = db.find_sponsor_by_id(sponsor_id);
	REQUIRE(sponsor.has_value());
	sponsor->tier = "Business";
	CHECK(db.update_sponsor(*sponsor));
	CHECK(db.find_sponsor_by_id(sponsor_id)->tier == "Business");

	event_entry e;
	e.title             = "Kickoff";
	e.starts_at         = Wt::WDateTime{Wt::WDate{2026, 1, 10}, Wt::WTime{9, 0}};
	e.season            = 2026;
	e.kind              = "competition";
	const auto event_id = db.add_event(e);

	auto event = db.find_event_by_id(event_id);
	REQUIRE(event.has_value());
	event->location = "North Kansas City High School";
	CHECK(db.update_event(*event));
	CHECK(db.find_event_by_id(event_id)->location == "North Kansas City High School");

	CHECK(db.delete_robot(robot_id));
	CHECK(db.delete_sponsor(sponsor_id));
	CHECK(db.delete_event(event_id));
	CHECK_FALSE(db.find_robot_by_id(robot_id).has_value());
	CHECK_FALSE(db.find_sponsor_by_id(sponsor_id).has_value());
	CHECK_FALSE(db.find_event_by_id(event_id).has_value());
}

TEST_CASE("load_sponsors_all returns every tier, not one")
{
	content_db db{":memory:"};

	for(const auto* const tier: {"Business", "Foundations", "Education"})
	{
		sponsor_entry s;
		s.name = std::string{"Sponsor "} + tier;
		s.tier = tier;
		db.add_sponsor(s);
	}

	// The editor lists every sponsor on one screen; load_sponsors_by_tier
	// would need three calls and would silently omit a sponsor whose tier is
	// a typo — which is exactly the row a coach opened the editor to fix.
	CHECK(db.load_sponsors_all().size() == 3);

	sponsor_entry typo;
	typo.name = "Typo Inc";
	typo.tier = "Busines";
	db.add_sponsor(typo);
	CHECK(db.load_sponsors_all().size() == 4);
	CHECK(db.load_sponsors_by_tier("Business").size() == 1);
}

TEST_CASE("load_events_all retains past events")
{
	content_db db{":memory:"};

	event_entry past;
	past.title     = "2024 Regional";
	past.starts_at = Wt::WDateTime{Wt::WDate{2024, 3, 1}, Wt::WTime{9, 0}};
	past.season    = 2024;
	db.add_event(past);

	event_entry future;
	future.title     = "2030 Kickoff";
	future.starts_at = Wt::WDateTime{Wt::WDate{2030, 1, 5}, Wt::WTime{9, 0}};
	future.season    = 2030;
	db.add_event(future);

	// load_upcoming_events filters to the future; the editor must not, or a
	// past event becomes uneditable the moment it passes.
	const auto all = db.load_events_all();
	REQUIRE(all.size() == 2);
	CHECK(all[0].title == "2030 Kickoff");
	CHECK(all[1].title == "2024 Regional");
}

// ── transaction_scope ─────────────────────────────────────────────────────────
//
// admin::revert_to is the reason it exists: restoring a page's section SET
// means deleting every section before re-adding them, and between those loops
// the page has zero sections. These pin the scope's own contract.

TEST_CASE("a transaction_scope that commits keeps every write in it")
{
	content_db db{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "FRC";
	p.id    = db.add_page(p);

	section_entry s;
	s.page_id             = p.id;
	s.ordinal             = 1;
	s.type                = "text";
	const auto section_id = db.add_section(s);

	{
		content_db::transaction_scope scope{db};
		db.delete_section(section_id);

		section_entry replacement;
		replacement.page_id = p.id;
		replacement.ordinal = 1;
		replacement.type    = "gallery";
		db.add_section(replacement);

		scope.commit();
	}

	const auto sections = db.load_sections(p.id);
	REQUIRE(sections.size() == 1);
	CHECK(sections[0].type == "gallery");
}

TEST_CASE("a transaction_scope destroyed without commit rolls every write back")
{
	// This is the half that inverts Wt::Dbo::Transaction, whose destructor
	// COMMITS unless an exception is in flight. Without the rollback in the
	// destructor, a revert that bailed out half-way would persist exactly the
	// blanked page it bailed out to avoid.
	content_db db{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "FRC";
	p.id    = db.add_page(p);

	section_entry first;
	first.page_id = p.id;
	first.ordinal = 1;
	first.type    = "text";
	db.add_section(first);

	section_entry second;
	second.page_id = p.id;
	second.ordinal = 2;
	second.type    = "text";
	db.add_section(second);

	{
		content_db::transaction_scope scope{db};
		for(const auto& existing: db.load_sections(p.id))
		{
			db.delete_section(existing.id);
		}
		// Mid-revert, the page is empty — the window the scope exists to keep
		// invisible to everyone else.
		REQUIRE(db.load_sections(p.id).empty());

		// Left without commit(), as an early return or a throw would.
	}

	// Both sections back. The empty state was never committed.
	CHECK(db.load_sections(p.id).size() == 2);
}

TEST_CASE("a transaction_scope rolls back when an exception unwinds it")
{
	content_db db{":memory:"};

	page_entry p;
	p.slug  = "frc";
	p.title = "FRC";
	p.id    = db.add_page(p);

	section_entry s;
	s.page_id = p.id;
	s.ordinal = 1;
	s.type    = "text";
	db.add_section(s);

	try
	{
		content_db::transaction_scope scope{db};
		for(const auto& existing: db.load_sections(p.id))
		{
			db.delete_section(existing.id);
		}
		throw std::runtime_error{"mid-revert failure"};
	}
	catch(const std::runtime_error&)
	{
	}

	CHECK(db.load_sections(p.id).size() == 1);
}

TEST_CASE("transaction_scopes do not nest")
{
	// Wt's Transaction::commit() is a no-op for an inner transaction and
	// leaves it active, so an inner scope's destructor would roll the OUTER
	// scope's work back after its own commit() had already reported success.
	// Refusing is what keeps the destructor's unconditional rollback safe.
	content_db db{":memory:"};

	CHECK_FALSE(db.in_transaction());
	{
		content_db::transaction_scope scope{db};
		CHECK(db.in_transaction());
		CHECK_THROWS_AS(content_db::transaction_scope{db}, std::logic_error);
	}
	// And the flag comes back down, so the next scope is not mistaken for a
	// nested one.
	CHECK_FALSE(db.in_transaction());
	CHECK_NOTHROW(content_db::transaction_scope{db});
}

TEST_CASE("an ordinary content_db call does not read as an open scope")
{
	// Every method opens and closes its own transaction within the call. If
	// those counted, the first scope after any write at all would throw.
	content_db db{":memory:"};

	page_entry p;
	p.slug = "frc";
	p.id   = db.add_page(p);
	db.load_pages(false);

	CHECK_FALSE(db.in_transaction());
	CHECK_NOTHROW(content_db::transaction_scope{db});
}

// A scope reads, then writes (an editor's save: find, compare, delete and
// re-add sections). Under a deferred BEGIN its first read takes a SHARED
// lock, and its first write must promote it while another session may hold
// the write lock: SQLite then answers SQLITE_BUSY ("database is locked") at
// once rather than wait, since waiting could deadlock, and Wt ended the
// session (a full e2e run: "delete from section ... database is locked"
// under the re-point test). The scope takes the write lock at its start
// instead, so it waits for the other writer like any other.
TEST_CASE("a transaction_scope opened while another session holds the write lock waits for it")
{
	const auto path = test_support::unique_temp_path("ntr-test-content-scope-lock");
	std::filesystem::remove(path);

	long long section_id = 0;
	long long page_id    = 0;
	{
		content_db seed{path.string()};
		page_entry p;
		p.slug  = "frc";
		p.title = "FRC";
		page_id = seed.add_page(p);
		section_entry s;
		s.page_id  = page_id;
		s.ordinal  = 1;
		s.type     = "text";
		section_id = seed.add_section(s);
	}

	// Another session mid-write: the write lock held, not yet committed.
	Wt::Dbo::Session other;
	other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
	Wt::Dbo::Transaction t_other{other};
	other.execute("update page set title = 'Elsewhere' where id = ?").bind(page_id);

	content_db        db{path.string()};
	std::atomic<bool> started{false};
	bool              threw = false;
	std::size_t       seen  = 0;
	std::string       what;
	// Records only; every assertion is made after join() (Catch2's
	// assertions are not thread-safe).
	std::thread editor{[&] {
		started.store(true, std::memory_order_release);
		try
		{
			content_db::transaction_scope scope{db};
			seen = db.load_sections(page_id).size();
			db.delete_section(section_id);
			scope.commit();
		}
		catch(const std::exception& e)
		{
			threw = true;
			what  = e.what();
		}
	}};
	while(!started.load(std::memory_order_acquire))
	{
		std::this_thread::yield();
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	t_other.commit();
	editor.join();

	INFO("threw=" << threw << " what=\"" << what << "\"");
	CHECK_FALSE(threw);
	CHECK(seen == 1);
	CHECK(db.load_sections(page_id).empty());
	std::filesystem::remove(path);
}

// The same, for a single update outside any scope (review #17): update_page
// finds the row (SHARED), then writes it at commit. Deferred, the write could
// not promote its lock while another session held the write lock, and SQLite
// answered "database is locked" at once; every content_db write that reads
// first now takes the write lock first, and waits.
TEST_CASE("a content update outside a scope waits for another session's write lock")
{
	const auto path = test_support::unique_temp_path("ntr-test-content-update-lock");
	std::filesystem::remove(path);

	long long page_id = 0;
	{
		content_db seed{path.string()};
		page_id = seed_page(seed, "frc", true);
	}

	content_db db{path.string()};
	auto       page = db.find_page_by_id(page_id);
	REQUIRE(page.has_value());
	page->title = "Saved here";

	Wt::Dbo::Session other;
	other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
	Wt::Dbo::Transaction t_other{other};
	other.execute("update page set nav_label = 'Elsewhere' where id = ?").bind(page_id);

	std::atomic<bool> started{false};
	bool              threw   = false;
	bool              updated = false;
	std::string       what;
	std::thread       editor{[&] {
    started.store(true, std::memory_order_release);
    try
    {
      updated = db.update_page(*page);
    }
    catch(const std::exception& e)
    {
      threw = true;
      what  = e.what();
    }
  }};
	while(!started.load(std::memory_order_acquire))
	{
		std::this_thread::yield();
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	t_other.commit();
	editor.join();

	INFO("threw=" << threw << " what=\"" << what << "\"");
	CHECK_FALSE(threw);
	CHECK(updated);
	CHECK(db.find_page_by_id(page_id)->title == "Saved here");
	std::filesystem::remove(path);
}
