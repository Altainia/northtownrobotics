#include <catch2/catch_test_macros.hpp>

#include <string>

#include "content/content_db.hpp"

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
