#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WDate.h>
#include <Wt/WDateTime.h>
#include <Wt/WTime.h>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>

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
	// published column. Pages and sections are unchanged, so they map as
	// they are.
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
		s.mapClass<section_record>("section");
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
} // namespace

TEST_CASE("content_db: a database without published columns migrates to version 2 with every row published",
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
		REQUIRE(events.size() == 1);
		CHECK(events[0].published);
	}
	CHECK(content_version(path) == 2);
	CHECK(published_columns(path) == 3);

	// A second open alters nothing and throws nothing.
	{
		content_db db{path};
		CHECK(db.find_robot("tim-2016").has_value());
	}
	CHECK(content_version(path) == 2);
	CHECK(published_columns(path) == 3);
	CHECK(raw_int(path, "select count(*) from robot") == 1);
}

TEST_CASE("content_db: the version 2 migration is a no-op on tables that already have published",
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
	{
		content_db db{path};
	}
	CHECK(content_version(path) == 2);
	CHECK(published_columns(path) == 3);
}

TEST_CASE("content_db: a fresh database is created at version 2", "[content_db][migration]")
{
	const auto path = test_support::unique_temp_path("content-fresh-v2").string();
	{
		content_db db{path};
	}
	CHECK(content_version(path) == 2);
	CHECK(published_columns(path) == 3);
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
