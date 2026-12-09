#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WTime.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "content/content_db.hpp"
#include "db/migrator.hpp"
#include "temp_path.hpp"

namespace
{
	page_entry make_page(const std::string& slug, int order, bool published)
	{
		page_entry p;
		p.slug      = slug;
		p.title     = "Title " + slug;
		p.nav_label = "Nav " + slug;
		p.nav_order = order;
		p.published = published;
		return p;
	}
} // namespace

TEST_CASE("pages round-trip through the database")
{
	content_db db{":memory:"};
	const auto id = db.add_page(make_page("frc", 2, true));
	REQUIRE(id > 0);

	const auto found = db.find_page("frc");
	REQUIRE(found.has_value());
	REQUIRE(found->slug == "frc");
	REQUIRE(found->title == "Title frc");
	REQUIRE(found->nav_order == 2);
	REQUIRE(found->published);
}

TEST_CASE("find_page returns nothing for an unknown slug")
{
	content_db db{":memory:"};
	REQUIRE_FALSE(db.find_page("does-not-exist").has_value());
}

TEST_CASE("load_pages orders by nav_order and honors the published filter")
{
	content_db db{":memory:"};
	db.add_page(make_page("sponsors", 3, true));
	db.add_page(make_page("home", 1, true));
	db.add_page(make_page("alumni", 2, false));

	const auto all = db.load_pages(false);
	REQUIRE(all.size() == 3);
	REQUIRE(all[0].slug == "home");
	REQUIRE(all[1].slug == "alumni");
	REQUIRE(all[2].slug == "sponsors");

	const auto published = db.load_pages(true);
	REQUIRE(published.size() == 2);
	REQUIRE(published[0].slug == "home");
	REQUIRE(published[1].slug == "sponsors");
}

TEST_CASE("sections load for their page in ordinal order")
{
	content_db db{":memory:"};
	const auto page_id = db.add_page(make_page("home", 1, true));
	const auto other   = db.add_page(make_page("frc", 2, true));

	section_entry second;
	second.page_id = page_id;
	second.ordinal = 2;
	second.type    = "text";
	second.heading = "Welcome";
	db.add_section(second);

	section_entry first;
	first.page_id = page_id;
	first.ordinal = 1;
	first.type    = "hero";
	db.add_section(first);

	section_entry elsewhere;
	elsewhere.page_id = other;
	elsewhere.ordinal = 1;
	elsewhere.type    = "text";
	db.add_section(elsewhere);

	const auto sections = db.load_sections(page_id);
	REQUIRE(sections.size() == 2);
	REQUIRE(sections[0].type == "hero");
	REQUIRE(sections[1].type == "text");
	REQUIRE(sections[1].heading == "Welcome");
}

TEST_CASE("page_count reports how many pages exist")
{
	content_db db{":memory:"};
	REQUIRE(db.page_count() == 0);
	db.add_page(make_page("home", 1, true));
	REQUIRE(db.page_count() == 1);
}

// ── Restoring a deleted entity under its original id ──────────────────────

TEST_CASE("restore_page recreates a deleted page under its ORIGINAL id")
{
	// The id is the whole point. Every revision of this page is keyed on it,
	// so a restore that issued a new id would leave that history pointing at
	// nothing and silently fork it — which is exactly why revert_to used to
	// refuse rather than call add_page.
	content_db db{":memory:"};
	const auto original_id = db.add_page(make_page("frc", 2, true));
	REQUIRE(original_id > 0);
	REQUIRE(db.delete_page(original_id));
	REQUIRE_FALSE(db.find_page_by_id(original_id).has_value());

	auto restored = make_page("frc", 2, true);
	CHECK(db.restore_page(restored, original_id));

	const auto found = db.find_page_by_id(original_id);
	REQUIRE(found.has_value());
	CHECK(found->id == original_id);
	CHECK(found->slug == "frc");
	CHECK(found->title == "Title frc");
}

TEST_CASE("restore_page refuses when a live page already holds that id")
{
	// Not because ids get reused: these tables declare AUTOINCREMENT, so
	// SQLite never hands a deleted row's id back out — checked directly
	// rather than assumed, and it means delete_page's comment about sections
	// "reappearing under whatever page next takes that id" overstates its own
	// hazard.
	//
	// The guard matters anyway, and this is the case that shows why: restore
	// is the only insert in content_db that chooses its own id, so the id
	// comes from a caller — a stale history screen, a replayed request — and
	// a caller-chosen id must never be able to overwrite a live row.
	content_db db{":memory:"};
	const auto taken_id = db.add_page(make_page("live", 1, true));
	REQUIRE(taken_id > 0);

	auto intruder = make_page("restored", 5, true);
	CHECK_FALSE(db.restore_page(intruder, taken_id));

	// The live page is untouched: same slug, same order.
	const auto live = db.find_page_by_id(taken_id);
	REQUIRE(live.has_value());
	CHECK(live->slug == "live");
	CHECK(live->nav_order == 1);
	// And nothing was written under a different id instead.
	CHECK(db.page_count() == 1);
}

TEST_CASE("restore_robot, restore_sponsor and restore_event preserve their ids too")
{
	content_db db{":memory:"};

	robot_entry r;
	r.slug        = "tim-2016";
	r.name        = "Tim";
	r.year        = 2016;
	const auto rid = db.add_robot(r);
	REQUIRE(rid > 0);
	REQUIRE(db.delete_robot(rid));
	CHECK(db.restore_robot(r, rid));
	REQUIRE(db.find_robot_by_id(rid).has_value());
	CHECK(db.find_robot_by_id(rid)->slug == "tim-2016");

	sponsor_entry s;
	s.name         = "NKC Iron and Metal";
	const auto sid = db.add_sponsor(s);
	REQUIRE(sid > 0);
	REQUIRE(db.delete_sponsor(sid));
	CHECK(db.restore_sponsor(s, sid));
	REQUIRE(db.find_sponsor_by_id(sid).has_value());
	CHECK(db.find_sponsor_by_id(sid)->name == "NKC Iron and Metal");

	event_entry e;
	e.title        = "Kickoff";
	const auto eid = db.add_event(e);
	REQUIRE(eid > 0);
	REQUIRE(db.delete_event(eid));
	CHECK(db.restore_event(e, eid));
	REQUIRE(db.find_event_by_id(eid).has_value());
	CHECK(db.find_event_by_id(eid)->title == "Kickoff");
}

// ── Live / Not on site (content migration version 2) ─────────────────────────

namespace
{
	// The three records exactly as main left them before Part B: no
	// published column. Pages are unchanged, so they map as they are; a
	// section as it was before its gallery display (version 4).
	struct section_record_v1
	{
		long long   page_id{0};
		int         ordinal{0};
		std::string type;
		std::string heading;
		std::string body;
		std::string asset_key;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, page_id, "page_id");
			Wt::Dbo::field(a, ordinal, "ordinal");
			Wt::Dbo::field(a, type, "type");
			Wt::Dbo::field(a, heading, "heading");
			Wt::Dbo::field(a, body, "body");
			Wt::Dbo::field(a, asset_key, "asset_key");
		}
	};

	struct robot_record_v1
	{
		int         year{0};
		std::string name;
		std::string slug;
		std::string season;
		std::string description;
		std::string specs;
		std::string awards;
		std::string hero_asset_key;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, year, "year");
			Wt::Dbo::field(a, name, "name");
			Wt::Dbo::field(a, slug, "slug");
			Wt::Dbo::field(a, season, "season");
			Wt::Dbo::field(a, description, "description");
			Wt::Dbo::field(a, specs, "specs");
			Wt::Dbo::field(a, awards, "awards");
			Wt::Dbo::field(a, hero_asset_key, "hero_asset_key");
		}
	};

	struct sponsor_record_v1
	{
		std::string name;
		std::string tier;
		std::string url;
		std::string logo_asset_key;
		int         sort_order{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, name, "name");
			Wt::Dbo::field(a, tier, "tier");
			Wt::Dbo::field(a, url, "url");
			Wt::Dbo::field(a, logo_asset_key, "logo_asset_key");
			Wt::Dbo::field(a, sort_order, "sort_order");
		}
	};

	struct event_record_v1
	{
		std::string   title;
		Wt::WDateTime starts_at;
		Wt::WDateTime ends_at;
		std::string   location;
		std::string   description;
		int           season{0};
		std::string   kind;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, title, "title");
			Wt::Dbo::field(a, starts_at, "starts_at");
			Wt::Dbo::field(a, ends_at, "ends_at");
			Wt::Dbo::field(a, location, "location");
			Wt::Dbo::field(a, description, "description");
			Wt::Dbo::field(a, season, "season");
			Wt::Dbo::field(a, kind, "kind");
		}
	};

	Wt::WDateTime far_future(int month)
	{
		return Wt::WDateTime{Wt::WDate{2099, month, 10}, Wt::WTime{9, 0}};
	}

	// The content domain as every deployed northtown.db holds it: five
	// tables created by an empty migration list, stamped at the baseline,
	// with one robot, sponsor and event in it.
	void build_version_1_database(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<page_record>("page");
		s.mapClass<section_record_v1>("section");
		s.mapClass<robot_record_v1>("robot");
		s.mapClass<sponsor_record_v1>("sponsor");
		s.mapClass<event_record_v1>("event");
		db::migrator::run(s, "content", {});

		Wt::Dbo::Transaction t{s};
		auto                 robot = std::make_unique<robot_record_v1>();
		robot->name                = "Tim";
		robot->slug                = "tim-2016";
		robot->year                = 2016;
		s.add(std::move(robot));
		auto sponsor  = std::make_unique<sponsor_record_v1>();
		sponsor->name = "Alpha Inc";
		sponsor->tier = "Business";
		s.add(std::move(sponsor));
		auto event       = std::make_unique<event_record_v1>();
		event->title     = "Kickoff";
		event->starts_at = far_future(1);
		event->season    = 2099;
		s.add(std::move(event));
		// One ending the same day, and one ending two days on: what content
		// migration version 3 works the end flags out from.
		auto same_day       = std::make_unique<event_record_v1>();
		same_day->title     = "Build day";
		same_day->starts_at = far_future(2);
		same_day->ends_at   = Wt::WDateTime{far_future(2).date(), Wt::WTime{17, 0}};
		same_day->season    = 2099;
		s.add(std::move(same_day));
		auto later_day       = std::make_unique<event_record_v1>();
		later_day->title     = "Regional";
		later_day->starts_at = far_future(3);
		later_day->ends_at   = Wt::WDateTime{far_future(3).date().addDays(2), Wt::WTime{14, 0}};
		later_day->season    = 2099;
		s.add(std::move(later_day));
		// A gallery section, from before a gallery had a display (version 4).
		auto gallery     = std::make_unique<section_record_v1>();
		gallery->page_id = 1;
		gallery->ordinal = 1;
		gallery->type    = "gallery";
		gallery->heading = "2024";
		gallery->asset_key = "2024";
		s.add(std::move(gallery));
		t.commit();
	}

	int raw_int(const std::string& path, const std::string& sql)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           n = s.query<int>(sql).resultValue();
		t.commit();
		return n;
	}

	int content_version(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           v = db::migrator::current_version(s, "content");
		t.commit();
		return v;
	}

	int published_columns(const std::string& path)
	{
		return raw_int(path, "select (select count(*) from pragma_table_info('robot') where name = 'published')"
		                     " + (select count(*) from pragma_table_info('sponsor') where name = 'published')"
		                     " + (select count(*) from pragma_table_info('event') where name = 'published')");
	}

	int gallery_display_columns(const std::string& path)
	{
		return raw_int(path, "select count(*) from pragma_table_info('section') where name = 'gallery_display'");
	}

	int event_flag_columns(const std::string& path)
	{
		return raw_int(path, "select count(*) from pragma_table_info('event') where name in "
		                     "('all_day', 'has_end_time', 'has_end_date')");
	}

	const event_entry& event_titled(const std::vector<event_entry>& events, const std::string& title)
	{
		const auto found = std::ranges::find(events, title, &event_entry::title);
		REQUIRE(found != events.end());
		return *found;
	}
} // namespace

TEST_CASE("content_db: a database without published columns migrates through version 2 with every row published",
          "[content_db][migration]")
{
	const auto path = test_support::unique_temp_path("content-migrate-1-2").string();
	build_version_1_database(path);
	REQUIRE(content_version(path) == 1);
	REQUIRE(published_columns(path) == 0);

	{
		content_db db{path};
		const auto robot = db.find_robot("tim-2016");
		REQUIRE(robot.has_value());
		CHECK(robot->published);
		const auto sponsors = db.load_sponsors_by_tier("Business");
		REQUIRE(sponsors.size() == 1);
		CHECK(sponsors[0].published);
		const auto events = db.load_events_all();
		REQUIRE(events.size() == 3);
		CHECK(events[0].published);
	}
	CHECK(content_version(path) == 4);
	CHECK(published_columns(path) == 3);

	// A second open alters nothing and throws nothing.
	{
		content_db db{path};
		CHECK(db.find_robot("tim-2016").has_value());
	}
	CHECK(content_version(path) == 4);
	CHECK(published_columns(path) == 3);
	CHECK(raw_int(path, "select count(*) from robot") == 1);
}

TEST_CASE("content_db: version 3 adds the three event columns and derives flags for existing rows",
          "[content_db][migration]")
{
	const auto path = test_support::unique_temp_path("content-migrate-event-flags").string();
	build_version_1_database(path);
	REQUIRE(event_flag_columns(path) == 0);

	{
		content_db db{path};
		const auto events = db.load_events_all();
		REQUIRE(events.size() == 3);

		// Worked out from what is stored, never defaulted to false: an end on
		// a later day keeps its date AND its time.
		const auto& none = event_titled(events, "Kickoff");
		CHECK_FALSE(none.all_day);
		CHECK_FALSE(none.has_end_time);
		CHECK_FALSE(none.has_end_date);

		const auto& same_day = event_titled(events, "Build day");
		CHECK_FALSE(same_day.all_day);
		CHECK(same_day.has_end_time);
		CHECK_FALSE(same_day.has_end_date);

		const auto& later_day = event_titled(events, "Regional");
		CHECK_FALSE(later_day.all_day);
		CHECK(later_day.has_end_time);
		CHECK(later_day.has_end_date);
		CHECK(later_day.ends_at == Wt::WDateTime{far_future(3).date().addDays(2), Wt::WTime{14, 0}});
	}
	CHECK(content_version(path) == 4);
	CHECK(event_flag_columns(path) == 3);
}

TEST_CASE("content_db: a re-run of versions 2 and 3 is a no-op on tables that already have their columns",
          "[content_db][migration]")
{
	// Stamped at version 1 with today's records: the migration must find
	// each column and leave it, not fail on a second ADD COLUMN.
	const auto path = test_support::unique_temp_path("content-migrate-has-column").string();
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<page_record>("page");
		s.mapClass<section_record>("section");
		s.mapClass<robot_record>("robot");
		s.mapClass<sponsor_record>("sponsor");
		s.mapClass<event_record>("event");
		db::migrator::run(s, "content", {});
	}
	REQUIRE(content_version(path) == 1);
	REQUIRE(published_columns(path) == 3);
	REQUIRE(event_flag_columns(path) == 3);
	// A row whose flags are already set: version 3 finds its columns and
	// leaves them, rather than working the flags out again over a choice.
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<event_record>("event");
		Wt::Dbo::Transaction t{s};
		auto                 event = std::make_unique<event_record>();
		event->title               = "Open house";
		event->starts_at           = Wt::WDateTime{far_future(4).date(), Wt::WTime{0, 0}};
		event->all_day             = true;
		event->season              = 2099;
		s.add(std::move(event));
		t.commit();
	}
	{
		content_db db{path};
		const auto events = db.load_events_all();
		REQUIRE(events.size() == 1);
		CHECK(events[0].all_day);
	}
	CHECK(content_version(path) == 4);
	CHECK(published_columns(path) == 3);
	CHECK(event_flag_columns(path) == 3);
	CHECK(gallery_display_columns(path) == 1);
}

TEST_CASE("content_db: a fresh database is created at version 4", "[content_db][migration]")
{
	const auto path = test_support::unique_temp_path("content-fresh-v3").string();
	{
		content_db db{path};
	}
	CHECK(content_version(path) == 4);
	CHECK(published_columns(path) == 3);
	CHECK(event_flag_columns(path) == 3);
	CHECK(gallery_display_columns(path) == 1);
}

TEST_CASE("content_db: an event's three flags are stored and read back", "[content_db]")
{
	content_db  db{":memory:"};
	event_entry e;
	e.title        = "Regional";
	e.starts_at    = Wt::WDateTime{Wt::WDate{2026, 4, 3}, Wt::WTime{0, 0}};
	e.ends_at      = Wt::WDateTime{Wt::WDate{2026, 4, 5}, Wt::WTime{0, 0}};
	e.all_day      = true;
	e.has_end_date = true;
	e.season       = 2026;
	e.id           = db.add_event(e);

	auto stored = db.find_event_by_id(e.id);
	REQUIRE(stored.has_value());
	CHECK(stored->all_day);
	CHECK_FALSE(stored->has_end_time);
	CHECK(stored->has_end_date);

	stored->all_day      = false;
	stored->has_end_time = true;
	REQUIRE(db.update_event(*stored));
	const auto updated = db.find_event_by_id(e.id);
	CHECK_FALSE(updated->all_day);
	CHECK(updated->has_end_time);
	CHECK(updated->has_end_date);

	REQUIRE(db.delete_event(e.id));
	REQUIRE(db.restore_event(*updated, e.id));
	const auto restored = db.find_event_by_id(e.id);
	REQUIRE(restored.has_value());
	CHECK(restored->has_end_time);
	CHECK(restored->has_end_date);
}

// ── An event's flags and when it ends ─────────────────────────────────────────

namespace
{
	Wt::WDateTime at(int day, int hour, int minute = 0)
	{
		return Wt::WDateTime{Wt::WDate{2026, 3, day}, Wt::WTime{hour, minute}};
	}
} // namespace

TEST_CASE("derive_event_flags: no end", "[event_flags]")
{
	event_entry e;
	e.starts_at    = at(14, 18);
	e.all_day      = true;
	e.has_end_time = true;
	e.has_end_date = true;
	content::derive_event_flags(e);
	CHECK_FALSE(e.all_day);
	CHECK_FALSE(e.has_end_time);
	CHECK_FALSE(e.has_end_date);
}

TEST_CASE("derive_event_flags: an end on the same day", "[event_flags]")
{
	event_entry e;
	e.starts_at = at(14, 9);
	e.ends_at   = at(14, 15);
	content::derive_event_flags(e);
	CHECK_FALSE(e.all_day);
	CHECK(e.has_end_time);
	CHECK_FALSE(e.has_end_date);
}

TEST_CASE("derive_event_flags: an end on a later day", "[event_flags]")
{
	event_entry e;
	e.starts_at = at(3, 16);
	e.ends_at   = at(5, 14);
	content::derive_event_flags(e);
	CHECK_FALSE(e.all_day);
	CHECK(e.has_end_time);
	CHECK(e.has_end_date);
}

TEST_CASE("event_end: with an end time, that time", "[event_flags]")
{
	event_entry e;
	e.starts_at    = at(14, 9);
	e.ends_at      = at(14, 15);
	e.has_end_time = true;
	CHECK(content::event_end(e) == at(14, 15));

	// And on a later day, that day's time.
	e.ends_at      = at(16, 14);
	e.has_end_date = true;
	CHECK(content::event_end(e) == at(16, 14));
}

TEST_CASE("event_end: all day, the end of the last day", "[event_flags]")
{
	event_entry e;
	e.starts_at = at(14, 0);
	e.all_day   = true;
	CHECK(content::event_end(e) == at(15, 0));

	e.ends_at      = at(16, 0);
	e.has_end_date = true;
	CHECK(content::event_end(e) == at(17, 0));
}

TEST_CASE("event_end: an end date and no end time, the end of that day", "[event_flags]")
{
	event_entry e;
	e.starts_at    = at(3, 16);
	e.ends_at      = at(5, 0);
	e.has_end_date = true;
	CHECK(content::event_end(e) == at(6, 0));
}

TEST_CASE("event_end: only a start time, the end of the start day", "[event_flags]")
{
	event_entry e;
	e.starts_at = at(14, 18);
	CHECK(content::event_end(e) == at(15, 0));
	// Across a month's end, as WDate::addDays has it.
	e.starts_at = at(31, 18);
	CHECK(content::event_end(e) == Wt::WDateTime{Wt::WDate{2026, 4, 1}, Wt::WTime{0, 0}});
}

TEST_CASE("event_end: none for an event with no valid start", "[event_flags]")
{
	event_entry e;
	CHECK_FALSE(content::event_end(e).has_value());
}

TEST_CASE("find_robot does not return an unpublished robot")
{
	content_db  db{":memory:"};
	robot_entry r;
	r.slug      = "new-robot";
	r.name      = "Untitled robot";
	r.published = false;
	const auto id = db.add_robot(r);

	CHECK_FALSE(db.find_robot("new-robot").has_value());
	// The one unfiltered form, for an administrator's preview.
	const auto any = db.find_robot("new-robot", false);
	REQUIRE(any.has_value());
	CHECK_FALSE(any->published);
	// Admin reads are every row.
	CHECK(db.load_robots().size() == 1);
	REQUIRE(db.find_robot_by_id(id).has_value());

	auto live      = *any;
	live.published = true;
	REQUIRE(db.update_robot(live));
	CHECK(db.find_robot("new-robot").has_value());
}

TEST_CASE("load_sponsors_by_tier skips unpublished")
{
	content_db    db{":memory:"};
	sponsor_entry live;
	live.name = "Live Inc";
	live.tier = "Business";
	db.add_sponsor(live);
	sponsor_entry hidden = live;
	hidden.name          = "Hidden Inc";
	hidden.published     = false;
	db.add_sponsor(hidden);

	const auto shown = db.load_sponsors_by_tier("Business");
	REQUIRE(shown.size() == 1);
	CHECK(shown[0].name == "Live Inc");
	CHECK(db.load_sponsors_by_tier("Business", false).size() == 2);
	CHECK(db.load_sponsors_all().size() == 2);
}

TEST_CASE("load_upcoming_events and load_events_by_season skip unpublished")
{
	content_db  db{":memory:"};
	event_entry live;
	live.title     = "Kickoff";
	live.starts_at = far_future(1);
	live.season    = 2099;
	db.add_event(live);
	event_entry hidden = live;
	hidden.title       = "Hidden";
	hidden.starts_at   = far_future(2);
	hidden.published   = false;
	db.add_event(hidden);

	const auto now      = Wt::WDateTime{Wt::WDate{2026, 1, 1}, Wt::WTime{0, 0}};
	const auto upcoming = db.load_upcoming_events(now);
	REQUIRE(upcoming.size() == 1);
	CHECK(upcoming[0].title == "Kickoff");
	CHECK(db.load_upcoming_events(now, false).size() == 2);

	const auto seasons = db.load_events_by_season();
	REQUIRE(seasons.size() == 1);
	REQUIRE(seasons[0].second.size() == 1);
	CHECK(seasons[0].second[0].title == "Kickoff");
	CHECK(db.load_events_by_season(false)[0].second.size() == 2);
	CHECK(db.load_events_all().size() == 2);
}

TEST_CASE("restore_robot, restore_sponsor and restore_event keep published=false")
{
	content_db db{":memory:"};

	robot_entry r;
	r.slug        = "hidden-robot";
	r.name        = "Hidden";
	r.published   = false;
	const auto rid = db.add_robot(r);
	REQUIRE(db.delete_robot(rid));
	REQUIRE(db.restore_robot(r, rid));
	REQUIRE(db.find_robot_by_id(rid).has_value());
	CHECK_FALSE(db.find_robot_by_id(rid)->published);
	CHECK_FALSE(db.find_robot("hidden-robot").has_value());

	sponsor_entry s;
	s.name         = "Hidden Inc";
	s.tier         = "Business";
	s.published    = false;
	const auto sid = db.add_sponsor(s);
	REQUIRE(db.delete_sponsor(sid));
	REQUIRE(db.restore_sponsor(s, sid));
	REQUIRE(db.find_sponsor_by_id(sid).has_value());
	CHECK_FALSE(db.find_sponsor_by_id(sid)->published);

	event_entry e;
	e.title        = "Hidden";
	e.starts_at    = far_future(3);
	e.published    = false;
	const auto eid = db.add_event(e);
	REQUIRE(db.delete_event(eid));
	REQUIRE(db.restore_event(e, eid));
	REQUIRE(db.find_event_by_id(eid).has_value());
	CHECK_FALSE(db.find_event_by_id(eid)->published);

	// And a Live one comes back Live: the column is written, not defaulted.
	robot_entry live;
	live.slug        = "live-robot";
	live.name        = "Live";
	const auto lid   = db.add_robot(live);
	REQUIRE(db.delete_robot(lid));
	REQUIRE(db.restore_robot(live, lid));
	CHECK(db.find_robot("live-robot").has_value());
}

TEST_CASE("content_db: version 4 gives every section a gallery display, automatic, once",
          "[content_db][migration]")
{
	const auto path = test_support::unique_temp_path("content-migrate-gallery-display").string();
	build_version_1_database(path);
	REQUIRE(gallery_display_columns(path) == 0);

	{
		content_db db{path};
		const auto sections = db.load_sections(1);
		REQUIRE(sections.size() == 1);
		CHECK(sections[0].gallery_display == "automatic");
	}
	CHECK(content_version(path) == 4);
	CHECK(gallery_display_columns(path) == 1);

	// A second open finds the column and adds nothing.
	{
		content_db db{path};
		CHECK(db.load_sections(1).size() == 1);
	}
	CHECK(gallery_display_columns(path) == 1);
}

TEST_CASE("content_db: a section's gallery display is stored and read back", "[content_db]")
{
	content_db db{":memory:"};
	const auto page_id = db.add_page(make_page("media", 1, true));

	section_entry gallery;
	gallery.page_id         = page_id;
	gallery.ordinal         = 1;
	gallery.type            = "gallery";
	gallery.asset_key       = "2024";
	gallery.gallery_display = "strip";
	const auto id           = db.add_section(gallery);

	auto sections = db.load_sections(page_id);
	REQUIRE(sections.size() == 1);
	CHECK(sections[0].gallery_display == "strip");

	sections[0].gallery_display = "grid";
	REQUIRE(db.update_section(sections[0]));
	CHECK(db.load_sections(page_id)[0].gallery_display == "grid");
	CHECK(id == sections[0].id);

	// A section made without saying is automatic.
	section_entry plain;
	plain.page_id = page_id;
	plain.ordinal = 2;
	plain.type    = "gallery";
	db.add_section(plain);
	CHECK(db.load_sections(page_id)[1].gallery_display == "automatic");
}
