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
