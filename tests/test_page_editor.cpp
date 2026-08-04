#include <catch2/catch_test_macros.hpp>
#include <string>

#include "admin_test_fixture.hpp"
#include "content/section_types.hpp"

TEST_CASE("the page list shows published state as text, not colour")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	fx.add_page("home", true);
	fx.add_page("alumni", false);

	auto       ctx  = fx.context();
	auto       list = admin::make_page_list(ctx);
	const auto html = render(*list);

	CHECK(html.find("home") != std::string::npos);
	CHECK(html.find("alumni") != std::string::npos);
	// "Published"/"Draft" in words. A green dot alone fails WCAG 1.4.1 and
	// is invisible to a screen reader.
	CHECK(html.find("Draft") != std::string::npos);
	CHECK(html.find("Published") != std::string::npos);
}

TEST_CASE("the editor shows a body field for authored types only")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page = fx.add_page("frc", true);
	fx.add_section(page, 1, "text");
	fx.add_section(page, 2, "staff");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The text section gets a body field; the staff section does not,
	// because staff renders from the media store and has nothing in
	// Section.body. Offering the field would invite a coach to type copy
	// that appears nowhere.
	CHECK(html.find("section-1-body") != std::string::npos);
	CHECK(html.find("section-2-body") == std::string::npos);
}

TEST_CASE("a gallery section labels its asset_key field as an album")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page = fx.add_page("media", true);
	fx.add_section(page, 1, "gallery");
	fx.add_section(page, 2, "hero");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("media", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The one column overload in the model: render_gallery hands
	// section.asset_key to media_db::load_album. Labelling it "Asset key"
	// would be actively misleading, and typing a real asset key into it
	// yields an empty gallery with no error at all.
	CHECK(html.find("Album") != std::string::npos);
	CHECK(html.find("Asset key") != std::string::npos);
}

TEST_CASE("the editor offers every registered section type")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page = fx.add_page("frc", true);
	fx.add_section(page, 1, "text");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// Driven from the registry, so a type added there appears here without
	// touching this file — which is the point of having a registry.
	for(const auto& info: content::section_types)
	{
		INFO("type label: " << info.label);
		CHECK(html.find(std::string{info.label}) != std::string::npos);
	}
}

TEST_CASE("an unknown slug yields no editor")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	auto           ctx = fx.context();

	// Routing turns null into the site's 404 rather than an empty frame.
	CHECK(admin::make_page_editor("no-such-page", ctx) == nullptr);
}

TEST_CASE("a page title containing markup is stored and rendered as text")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	page_entry     p;
	p.slug      = "frc";
	p.title     = "<script>alert(1)</script>Robotics";
	p.nav_label = "FRC";
	p.published = true;
	p.id        = fx.content.add_page(p);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// WText sanitises inside setText() against whatever format is current
	// at that instant, so setText()-then-setTextFormat(Plain) silently drops
	// flagged content from the STORED string. This branch's predecessor
	// shipped that ordering four times. The title survives intact and
	// escaped.
	CHECK(html.find("&lt;script&gt;") != std::string::npos);
	CHECK(html.find("<script>alert(1)</script>") == std::string::npos);

	const auto reloaded = fx.content.find_page_by_id(p.id);
	REQUIRE(reloaded.has_value());
	CHECK(reloaded->title == "<script>alert(1)</script>Robotics");
}

TEST_CASE("a change summary names what actually changed")
{
	admin::page_snapshot before;
	before.page.slug      = "frc";
	before.page.title     = "FRC";
	before.page.published = false;

	admin::page_snapshot after = before;
	after.page.title           = "FRC Team 5098";
	after.page.published       = true;

	// The history screen is only useful if a row says what happened. "Edited
	// page" on every row is a log, not a history.
	const auto summary = admin::describe_page_change(before, after);
	CHECK(summary.find("title") != std::string::npos);
	CHECK(summary.find("published") != std::string::npos);

	// An unchanged snapshot still produces a non-empty summary rather than
	// an empty cell — a save that changed nothing is worth seeing.
	CHECK_FALSE(admin::describe_page_change(before, before).empty());
}
