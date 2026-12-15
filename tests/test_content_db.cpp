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

TEST_CASE("load_pages breaks a tie in nav_order by id")
{
	content_db db{":memory:"};
	const auto first  = db.add_page(make_page("first", 1, true));
	const auto second = db.add_page(make_page("second", 1, true));
	const auto pages  = db.load_pages(false);
	REQUIRE(pages.size() == 2);
	CHECK(pages[0].id == first);
	CHECK(pages[1].id == second);
}

TEST_CASE("reorder_pages writes 1..N in the order given, and refuses a list that is not every page once")
{
	content_db db{":memory:"};
	const auto home     = db.add_page(make_page("home", 1, true));
	const auto alumni   = db.add_page(make_page("alumni", 2, false));
	const auto sponsors = db.add_page(make_page("sponsors", 7, true));

	REQUIRE(db.reorder_pages({sponsors, home, alumni}));
	CHECK(db.find_page_by_id(sponsors)->nav_order == 1);
	CHECK(db.find_page_by_id(home)->nav_order == 2);
	CHECK(db.find_page_by_id(alumni)->nav_order == 3);
	// Nothing else about a page changes.
	CHECK_FALSE(db.find_page_by_id(alumni)->published);
	CHECK(db.find_page_by_id(home)->title == "Title home");

	// A page left out, one named twice, one that does not exist: nothing is
	// written.
	CHECK_FALSE(db.reorder_pages({home, alumni}));
	CHECK_FALSE(db.reorder_pages({home, home, alumni}));
	CHECK_FALSE(db.reorder_pages({home, alumni, sponsors, sponsors + 100}));
	CHECK_FALSE(db.reorder_pages({home, alumni, sponsors + 100}));
	CHECK(db.find_page_by_id(sponsors)->nav_order == 1);
	CHECK(db.find_page_by_id(home)->nav_order == 2);
	CHECK(db.find_page_by_id(alumni)->nav_order == 3);
}

namespace
{
	sponsor_entry make_sponsor(const std::string& name, const std::string& tier, int order)
	{
		sponsor_entry s;
		s.name       = name;
		s.tier       = tier;
		s.sort_order = order;
		s.published  = true;
		return s;
	}

	std::vector<long long> sponsor_ids_in(content_db& db, const std::string& tier)
	{
		std::vector<long long> ids;
		for(const auto& sponsor: db.load_sponsors_by_tier(tier, false))
		{
			ids.push_back(sponsor.id);
		}
		return ids;
	}
} // namespace

TEST_CASE("reorder_sponsors writes 1..N within one tier, and refuses a list that is not that tier's sponsors once")
{
	content_db db{":memory:"};
	const auto atlas  = db.add_sponsor(make_sponsor("Atlas", "Business", 1));
	const auto beacon = db.add_sponsor(make_sponsor("Beacon", "Business", 2));
	const auto cobalt = db.add_sponsor(make_sponsor("Cobalt", "Business", 9));
	const auto nasa   = db.add_sponsor(make_sponsor("NASA", "Foundations", 4));

	REQUIRE(db.reorder_sponsors("Business", {cobalt, atlas, beacon}));
	CHECK(sponsor_ids_in(db, "Business") == std::vector<long long>{cobalt, atlas, beacon});
	CHECK(db.find_sponsor_by_id(cobalt)->sort_order == 1);
	CHECK(db.find_sponsor_by_id(beacon)->sort_order == 3);
	// Another tier is left alone.
	CHECK(db.find_sponsor_by_id(nasa)->sort_order == 4);

	// One left out, one twice, one from another tier, one that does not
	// exist, an empty tier: nothing is written.
	CHECK_FALSE(db.reorder_sponsors("Business", {atlas, beacon}));
	CHECK_FALSE(db.reorder_sponsors("Business", {atlas, atlas, beacon, cobalt}));
	CHECK_FALSE(db.reorder_sponsors("Business", {atlas, beacon, cobalt, nasa}));
	CHECK_FALSE(db.reorder_sponsors("Business", {atlas, beacon, cobalt + 100}));
	CHECK_FALSE(db.reorder_sponsors("Education", {}));
	CHECK(sponsor_ids_in(db, "Business") == std::vector<long long>{cobalt, atlas, beacon});
}

TEST_CASE("update_sponsor keeps the stored order, and a new tier puts the sponsor at its end")
{
	content_db db{":memory:"};
	const auto atlas  = db.add_sponsor(make_sponsor("Atlas", "Business", 1));
	const auto beacon = db.add_sponsor(make_sponsor("Beacon", "Business", 2));
	const auto nasa   = db.add_sponsor(make_sponsor("NASA", "Foundations", 1));
	const auto navy   = db.add_sponsor(make_sponsor("Navy", "Foundations", 6));

	// An order in what is written is ignored: only the list sets it.
	auto edited       = *db.find_sponsor_by_id(atlas);
	edited.name       = "Atlas Tube";
	edited.sort_order = 99;
	REQUIRE(db.update_sponsor(edited));
	CHECK(db.find_sponsor_by_id(atlas)->name == "Atlas Tube");
	CHECK(db.find_sponsor_by_id(atlas)->sort_order == 1);
	CHECK(db.sponsor_order_for(atlas, "Business") == 1);

	// A tier changed: after the last of the new tier.
	CHECK(db.sponsor_order_for(beacon, "Foundations") == 7);
	auto moved = *db.find_sponsor_by_id(beacon);
	moved.tier = "Foundations";
	REQUIRE(db.update_sponsor(moved));
	CHECK(sponsor_ids_in(db, "Foundations") == std::vector<long long>{nasa, navy, beacon});
	// Into a tier with no sponsor: first.
	CHECK(db.sponsor_order_for(nasa, "Education") == 1);
	CHECK(db.sponsor_order_for(atlas + 100, "Business") == 0);
}

TEST_CASE("a tier's sponsors are read in one order: sort_order, then name, then id")
{
	content_db db{":memory:"};
	const auto second = db.add_sponsor(make_sponsor("Same", "Business", 1));
	const auto first  = db.add_sponsor(make_sponsor("Apex", "Business", 1));
	const auto third  = db.add_sponsor(make_sponsor("Same", "Business", 1));
	CHECK(sponsor_ids_in(db, "Business") == std::vector<long long>{first, second, third});
	std::vector<long long> all;
	for(const auto& sponsor: db.load_sponsors_all())
	{
		all.push_back(sponsor.id);
	}
	CHECK(all == std::vector<long long>{first, second, third});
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
	r.slug         = "tim-2016";
	r.name         = "Tim";
	r.year         = 2016;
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

// ── Live / Not on site ───────────────────────────────────────────────────────

namespace
{
	Wt::WDateTime far_future(int month)
	{
		return Wt::WDateTime{Wt::WDate{2099, month, 10}, Wt::WTime{9, 0}};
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
} // namespace

TEST_CASE("content_db: a fresh database is created at the baseline with every column", "[content_db]")
{
	const auto path = test_support::unique_temp_path("content-fresh").string();
	{
		content_db db{path};
	}
	CHECK(content_version(path) == db::migrator::baseline_version);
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
	r.slug        = "new-robot";
	r.name        = "Untitled robot";
	r.published   = false;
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
	r.slug         = "hidden-robot";
	r.name         = "Hidden";
	r.published    = false;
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
	live.slug      = "live-robot";
	live.name      = "Live";
	const auto lid = db.add_robot(live);
	REQUIRE(db.delete_robot(lid));
	REQUIRE(db.restore_robot(live, lid));
	CHECK(db.find_robot("live-robot").has_value());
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

TEST_CASE("two content_db objects on one file share one connection", "[shared_connection]")
{
	const auto path = test_support::unique_temp_path("content-shared").string() + ".sqlite3";
	content_db a{path};
	content_db b{path};
	const auto id = a.add_page(make_page("frc", 1, true));
	REQUIRE(b.find_page("frc").has_value());
	CHECK(b.find_page("frc")->id == id);
	CHECK(&a.session_for_test() == &b.session_for_test());
}

TEST_CASE("a content_db scope is refused through a second object", "[shared_connection]")
{
	// The scope belongs to the connection the two objects share: a second
	// scope through the other object would nest in the first, and its
	// rollback would take the first scope's work with it.
	const auto                    path = test_support::unique_temp_path("content-scope").string() + ".sqlite3";
	content_db                    a{path};
	content_db                    b{path};
	content_db::transaction_scope scope{a};
	CHECK(b.in_transaction());
	CHECK_THROWS_AS(content_db::transaction_scope{b}, std::logic_error);
}
