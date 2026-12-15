#include <Wt/WAnchor.h>
#include <Wt/WComboBox.h>
#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <iostream>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "admin/admin_routes.hpp"
#include "admin/admin_shell.hpp"
#include "attendance/attendance_db.hpp"
#include "admin/dashboard_view.hpp"
#include "admin_test_fixture.hpp"
#include "png_fixtures.hpp"
#include "content/page.hpp"
#include "content/needs_input.hpp"
#include "pages/content_page.hpp"
#include "temp_path.hpp"
#include "toast_capture.hpp"

TEST_CASE("every admin screen has a distinct path under the admin prefix")
{
	std::set<std::string> paths;
	for(const auto& screen: admin::admin_screens)
	{
		INFO("screen: " << screen.label);
		CHECK_FALSE(screen.label.empty());
		// Terminals is the one tab outside /admin: /attendance/terminals,
		// routed by northtown_app's attendance branch.
		CHECK((screen.path.starts_with(paths::admin_path) || screen.id == admin::screen::terminals));
		CHECK(paths.insert(std::string{screen.path}).second);
	}
}

TEST_CASE("the dashboard is reachable at the bare admin path")
{
	const auto* const found = admin::find_screen(paths::admin_path);
	REQUIRE(found != nullptr);
	CHECK(found->id == admin::screen::dashboard);
}

TEST_CASE("an unknown admin path resolves to nothing")
{
	// Routing turns this into the site's 404, so a typo does not silently
	// render an empty admin frame that looks like a working screen.
	CHECK(admin::find_screen("/admin/nope") == nullptr);
	CHECK(admin::find_screen("/admin/pages/frc/../../etc") == nullptr);
	CHECK(admin::find_screen("/members") == nullptr);
}

TEST_CASE("the shell renders exactly one h1 and a nav landmark")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	auto shell      = std::make_unique<admin::admin_shell>(admin::screen::pages, "Pages", admin::admin_access::full);
	const auto html = render(*shell);

	// One h1 per page is a site-wide rule and an axe rule; the admin frame
	// owns it so no individual editor can forget or duplicate it.
	CHECK(html.find("<h1") != std::string::npos);
	CHECK(html.find("<h1") == html.rfind("<h1"));

	// Asserted as containment, not as "Pages appears somewhere". The bare
	// substring is also the sub-nav's label for this screen, so it matched
	// whatever the heading held — including an empty one, which is precisely
	// the failure the shell owning the <h1> is supposed to make impossible.
	CHECK(html.find(">Pages</h1>") != std::string::npos);

	// The sub-nav is a real landmark with an accessible name, so a screen
	// reader can distinguish it from the site nav in the same document.
	CHECK(html.find("<nav") != std::string::npos);
	// The value, not just the attribute: aria-label="" is a present attribute
	// with no accessible name, and it is what axe's aria-valid-attr-value
	// rule flags.
	CHECK(html.find("aria-label=\"Admin sections\"") != std::string::npos);
}

TEST_CASE("the active screen is marked with aria-current")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	auto shell = std::make_unique<admin::admin_shell>(admin::screen::events, "Events", admin::admin_access::full);
	const auto html = render(*shell);

	// Colour alone must never carry meaning. aria-current is what tells a
	// non-visual user which screen they are on.
	CHECK(html.find("aria-current=\"page\"") != std::string::npos);
}

TEST_CASE("every declared screen appears in the sub-nav")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	// A content screen, so the second row (Media among it) is drawn too.
	auto shell      = std::make_unique<admin::admin_shell>(admin::screen::pages, "Admin", admin::admin_access::full);
	const auto html = render(*shell);

	// The media screen shipped in this task, so `implemented` no longer
	// hides anything at the top level — every row in admin_screens is now
	// true. The `implemented` flag itself stays (people_editor's task will
	// need it again for /admin/media/people), and the mechanism it gates is
	// still what test_media_editor.cpp exercises for that still-unbuilt path
	// via render_admin_screen below.
	//
	// Matched without the leading slash on purpose. Wt renders an
	// InternalPath link relative to the deployment path, so the emitted href
	// is "admin/pages", not "/admin/pages" — and with ugly internal paths it
	// would be "?_=/admin/pages". The slashless form is the substring common
	// to every mode.
	CHECK(html.find("admin/pages") != std::string::npos);
	CHECK(html.find("admin/history") != std::string::npos);
	CHECK(html.find("admin/inbox") != std::string::npos);
	CHECK(html.find("admin/media") != std::string::npos);
}

TEST_CASE("render_admin_screen answers the bare admin path with the dashboard")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	auto           ctx    = fixture.context();
	const auto     screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);

	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(html.find(">Site administration</h1>") != std::string::npos);
	CHECK(html.find("aria-label=\"Admin sections\"") != std::string::npos);
}

TEST_CASE("render_admin_screen refuses a path no screen claims")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	auto           ctx = fixture.context();

	// nullptr is what routing turns into the site's 404. Pinned here rather
	// than left to the browser check, because the alternative — an admin
	// frame rendered for any path under /admin — is invisible to every other
	// test in the suite and would reach a coach as an empty screen that looks
	// like it is still loading.
	CHECK(admin::render_admin_screen("/admin/nope", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/pages/frc/../../etc", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/members", ctx) == nullptr);
}

TEST_CASE("the people screen answers on its exact path and nowhere else")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	auto           ctx = fixture.context();

	// The media list itself shipped before this one — /admin/media is
	// covered by tests/test_media_editor.cpp instead, the same way
	// /admin/inbox moved to tests/test_inbox_view.cpp once it shipped. The
	// people screen (/admin/media/people) is Task 9's: it is matched by an
	// exact string compare ahead of find_screen, not one of the
	// `starts_with` editor-path prefixes above and not an entry in
	// admin_screens, so a coach can reach it and nothing under it exists but
	// its two Add pages.
	const auto people_screen = admin::render_admin_screen("/admin/media/people", ctx);
	REQUIRE(people_screen != nullptr);
	CHECK(render(*people_screen).find("Staff") != std::string::npos);

	// Exact match only, the same rule /admin/pages/<slug> follows in the
	// other direction: a further path segment names no screen, and must
	// resolve to nullptr — which routing turns into the site's 404 — rather
	// than quietly falling through to the people screen for any suffix.
	CHECK(admin::render_admin_screen("/admin/media/people/anything", ctx) == nullptr);
	// Its two Add pages, without JavaScript, and nothing beside them.
	CHECK(admin::render_admin_screen("/admin/media/people/staff/new", ctx) != nullptr);
	CHECK(admin::render_admin_screen("/admin/media/people/alumni/new", ctx) != nullptr);
	CHECK(admin::render_admin_screen("/admin/media/people/staff", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/media/people/staff/new/x", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/media/people/coaches/new", ctx) == nullptr);
	// A person's page, by canonical index only; the fixture has nobody, so
	// even /staff/0 is the 404 here (people_editor's own tests draw one).
	for(const auto* path:
	    {"/admin/media/people/staff/0", "/admin/media/people/staff/01", "/admin/media/people/staff/x",
	     "/admin/media/people/staff/0/extra", "/admin/media/people/alumni/-1", "/admin/media/people/alumni/+1"})
	{
		INFO(path);
		CHECK(admin::render_admin_screen(path, ctx) == nullptr);
	}
	{
		media::manifest_document document;
		staff_entry              coach;
		coach.name    = "A Coach";
		coach.ordinal = 1;
		document.staff.push_back(coach);
		REQUIRE(fixture.seed_manifest(document).ok);
		CHECK(admin::render_admin_screen("/admin/media/people/staff/0", ctx) != nullptr);
		CHECK(admin::render_admin_screen("/admin/media/people/staff/1", ctx) == nullptr);
		CHECK(admin::render_admin_screen("/admin/media/people/staff/01", ctx) == nullptr);
	}

	// The attachment review screen sits beside it under the same rules: an
	// exact compare ahead of find_screen, and nothing under it.
	const auto attachments_screen = admin::render_admin_screen("/admin/media/tasks", ctx);
	REQUIRE(attachments_screen != nullptr);
	CHECK(render(*attachments_screen).find("Attachments") != std::string::npos);
	CHECK(admin::render_admin_screen("/admin/media/tasks/anything", ctx) == nullptr);
}

TEST_CASE("/admin/accounts is the account table, in the admin frame, and render_admin_screen does not answer it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach, "coach", "Coach");
	auto ctx = fixture.context();

	const auto screen = admin::render_accounts_screen(std::string{paths::accounts_path}, ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(html.find("accounts-table") != std::string::npos);
	CHECK(html.find("accounts-create") != std::string::npos);
	// One h1, the frame's, and no h2 repeating it.
	CHECK(html.find("<h1") == html.rfind("<h1"));
	CHECK(html.find(">Accounts</h1>") != std::string::npos);
	CHECK(html.find(">Accounts</h2>") == std::string::npos);

	// Routing gates it on manage_users before render_admin_screen, which
	// never answers it (so administer_site alone cannot reach it).
	CHECK(admin::render_admin_screen(std::string{paths::accounts_path}, ctx) == nullptr);
	CHECK(admin::render_accounts_screen("/admin/accounts/nope", ctx) == nullptr);
}

TEST_CASE("the inbox answers on its own paths and nowhere else")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture           fixture;
	contact_submission_entry submission;
	submission.name        = "A Parent";
	submission.email       = "parent@example.com";
	submission.subject     = "Question";
	submission.body        = "text";
	submission.received_at = Wt::WDateTime{Wt::WDate{2026, 5, 1}, Wt::WTime{12, 0}};
	submission.source_ip   = "203.0.113.7";
	const auto id          = fixture.contact_store.record(submission);

	auto ctx = fixture.context();

	// admin_shell.cpp's /admin/inbox/ prefix match and its switch case are
	// the actual production dispatch path — test_inbox_view.cpp calls
	// make_inbox_list/make_inbox_detail directly and would not notice a
	// typo'd prefix match or a swapped switch arm. render() distinguishes
	// the two screens rather than just checking non-null, since a swap of
	// list and detail would still return a non-null widget from both.
	const auto list_screen = admin::render_admin_screen("/admin/inbox", ctx);
	REQUIRE(list_screen != nullptr);
	CHECK(render(*list_screen).find("Contact submissions") != std::string::npos);

	const auto detail_screen = admin::render_admin_screen("/admin/inbox/" + std::to_string(id), ctx);
	REQUIRE(detail_screen != nullptr);
	CHECK(render(*detail_screen).find("inbox-mark-handled") != std::string::npos);

	// Everything that is not exactly an existing id resolves to nothing,
	// which routing turns into the site's 404 — the same cases
	// test_entity_editors.cpp pins for the three entity editors.
	CHECK(admin::render_admin_screen("/admin/inbox/9999999", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/inbox/abc", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/inbox/" + std::to_string(id) + "x", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/inbox/", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/inbox/" + std::to_string(id) + "/edit", ctx) == nullptr);
}

TEST_CASE("an unpublished page previewed by an administrator says so")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	auto           ctx = fixture.context();

	page_entry page;
	page.slug      = "alumni";
	page.title     = "Alumni";
	page.published = false;
	page.id        = fixture.content.add_page(page);

	std::stringstream banner_out;
	content_page      with_banner{page, ctx, content::why_hidden_from_visitors(page)};
	with_banner.htmlText(banner_out);

	// The banner is text, not a colour or a border. A previewing coach who
	// cannot tell a draft from the live page will publish the wrong thing.
	CHECK(banner_out.str().find("Not published") != std::string::npos);

	std::stringstream plain_out;
	content_page      without_banner{page, ctx};
	without_banner.htmlText(plain_out);
	CHECK(plain_out.str().find("Not published") == std::string::npos);

	// One h1 either way: the banner must not introduce a second heading, and
	// it must not be one itself.
	const auto html = banner_out.str();
	CHECK(html.find("<h1") == html.rfind("<h1"));

	// The text checks above pass whether this is a <p>, a <div>, or a <span> —
	// none of them pin the element. WText defaults to <div> once setInline(false)
	// is called, so "a p, not a heading" is a claim the tag has to be checked
	// against, not just the text. Task 14 also styles .draft-banner with a
	// tag-qualified selector; a silently-renamed <div> would leave it unstyled.
	const auto class_pos = html.find("draft-banner");
	REQUIRE(class_pos != std::string::npos);
	const auto tag_start = html.rfind('<', class_pos);
	REQUIRE(tag_start != std::string::npos);
	CHECK(html.substr(tag_start, 2) == "<p");
}

namespace
{
	// The class attribute of the first <section> whose class list holds
	// `type_class` ("section-text"), or "" when there is none.
	std::string section_classes(const std::string& html, const std::string& type_class)
	{
		for(auto at = html.find("<section"); at != std::string::npos; at = html.find("<section", at + 1))
		{
			const auto open_end = html.find('>', at);
			const auto tag      = html.substr(at, open_end - at);
			const auto cls      = tag.find("class=\"");
			if(cls == std::string::npos)
			{
				continue;
			}
			const auto value = tag.substr(cls + 7, tag.find('"', cls + 7) - (cls + 7));
			if((" " + value + " ").find(" " + type_class + " ") != std::string::npos)
			{
				return value;
			}
		}
		return {};
	}

	bool has_class(const std::string& classes, const std::string& name)
	{
		return (" " + classes + " ").find(" " + name + " ") != std::string::npos;
	}

	// One page holding one section, rendered.
	void add_live_robot(editor_fixture& fixture, const std::string& slug, const std::string& name)
	{
		robot_entry robot;
		robot.slug = slug;
		robot.name = name;
		fixture.content.add_robot(robot);
	}

	std::string render_one_section(editor_fixture& fixture, const section_entry& section)
	{
		page_entry page;
		page.slug      = "layout-" + std::to_string(fixture.content.load_pages(false).size());
		page.title     = "Layout";
		page.published = true;
		page.id        = fixture.content.add_page(page);

		auto placed    = section;
		placed.page_id = page.id;
		placed.ordinal = 1;
		const auto id  = fixture.content.add_section(placed);
		// Its image described where it is shown, so what these tests decide
		// is the layout, not whether the place has words.
		if(!section.asset_key.empty())
		{
			fixture.media.upsert_place({.key       = {.kind = media::place_kind::section, .id = id},
			                            .image_key = section.asset_key,
			                            .words     = {.alt_text = "Described here"}});
		}

		auto         ctx = fixture.context();
		content_page view{page, ctx};
		return render(view);
	}
} // namespace

TEST_CASE("a content page's title sits in the page's centered column", "[content_page]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	section_entry  text;
	text.type       = "text";
	text.body       = "Some words.";
	const auto html = render_one_section(fixture, text);

	// The page itself carries the class the stylesheet centers its title by.
	CHECK(html.find("content-page") != std::string::npos);
	CHECK(html.find("page-title") != std::string::npos);
}

TEST_CASE("a section with body text and exactly one image is laid out side by side", "[content_page]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// A split needs an image that resolves: a key naming nothing renders no
	// image, so there would be nothing to set beside the words.
	fixture.media.upsert_asset({.key = "frc.about.photo", .path = "img/about.jpg"});

	section_entry split;
	split.type            = "text";
	split.heading         = "Sting-R";
	split.body            = "Our team builds robots.";
	split.asset_key       = "frc.about.photo";
	const auto with_image = section_classes(render_one_section(fixture, split), "section-text");
	INFO(with_image);
	CHECK(has_class(with_image, "section-split"));

	// An image key that names nothing: one column.
	auto missing      = split;
	missing.asset_key = "frc.about.gone";
	CHECK_FALSE(has_class(section_classes(render_one_section(fixture, missing), "section-text"), "section-split"));

	// No image: one column.
	auto text_only      = split;
	text_only.asset_key = "";
	CHECK_FALSE(has_class(section_classes(render_one_section(fixture, text_only), "section-text"), "section-split"));

	// An image and no body text: nothing to set beside it.
	auto image_only = split;
	image_only.body = "";
	CHECK_FALSE(
	  has_class(section_classes(render_one_section(fixture, image_only), "section-text"), "section-split"));

	// A second image, in the body: not exactly one.
	auto two_images = split;
	two_images.body = "Our team.\n\n![A robot](/asset/img/robot.png)";
	CHECK_FALSE(
	  has_class(section_classes(render_one_section(fixture, two_images), "section-text"), "section-split"));

	// The hero follows the same rule.
	auto hero = split;
	hero.type = "hero";
	CHECK(has_class(section_classes(render_one_section(fixture, hero), "section-hero"), "section-split"));

	// A gallery never does, whatever its album holds.
	section_entry gallery;
	gallery.type      = "gallery";
	gallery.heading   = "2025";
	gallery.body      = "A season in photos.";
	gallery.asset_key = "2025";
	CHECK_FALSE(
	  has_class(section_classes(render_one_section(fixture, gallery), "section-gallery"), "section-split"));

	// Nor do cards with an image.
	section_entry cards;
	cards.type      = "cards";
	cards.body      = "- **One**\n\n  Words.\n";
	cards.asset_key = "resources.hero";
	CHECK_FALSE(has_class(section_classes(render_one_section(fixture, cards), "section-cards"), "section-split"));
}

TEST_CASE("a cards section that is only a list of links is a compact link list", "[content_page]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	add_live_robot(fixture, "unnamed-robot-2025", "Unnamed Robot");
	add_live_robot(fixture, "tim-v2-2019", "Tim V2");

	section_entry robots;
	robots.type    = "cards";
	robots.heading = "Our Robots";
	robots.body = "- [Unnamed Robot (2025)](/robots/unnamed-robot-2025)\n- [Tim V2 (2019)](/robots/tim-v2-2019)\n";
	const auto html = render_one_section(fixture, robots);
	CHECK(has_class(section_classes(html, "section-cards"), "section-links"));
	// Still links, each with its name and year.
	CHECK(html.find(R"(href="/robots/unnamed-robot-2025")") != std::string::npos);
	CHECK(html.find("Unnamed Robot (2025)") != std::string::npos);

	section_entry resources;
	resources.type = "cards";
	resources.body = "- **FIRST Robotics**\n\n  [https://www.firstinspires.org/](https://www.firstinspires.org/)\n";
	CHECK_FALSE(
	  has_class(section_classes(render_one_section(fixture, resources), "section-cards"), "section-links"));
}

namespace
{
	// "Our robots" with three lines: a Live robot, a Not-on-site one, and a
	// link to a robot that does not exist.
	section_entry robots_link_list()
	{
		section_entry robots;
		robots.type    = "cards";
		robots.heading = "Our Robots";
		robots.body    = "- [Live Robot (2025)](/robots/live-robot)\n"
		                 "- [Hidden Robot (2024)](/robots/hidden-robot)\n"
		                 "- [Ghost Robot (2023)](/robots/ghost-robot)\n";
		return robots;
	}

	// A page holding `section`, rendered as an editor's preview draws it.
	std::string render_one_section_preview(editor_fixture& fixture, const section_entry& section)
	{
		page_entry page;
		page.slug      = "preview-" + std::to_string(fixture.content.load_pages(false).size());
		page.title     = "Preview";
		page.published = true;
		page.id        = fixture.content.add_page(page);

		auto placed    = section;
		placed.page_id = page.id;
		placed.ordinal = 1;

		auto         ctx = fixture.context();
		live_images  images{fixture.media};
		content_page view{page, {placed}, ctx, images, {}, render_mode::preview};
		return render(view);
	}
} // namespace

TEST_CASE("link list drops a link to a Not-on-site robot for a visitor", "[content_page]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	add_live_robot(fixture, "live-robot", "Live Robot");
	auto hidden      = robot_entry{};
	hidden.slug      = "hidden-robot";
	hidden.name      = "Hidden Robot";
	hidden.published = false;
	fixture.content.add_robot(hidden);

	const auto html = render_one_section(fixture, robots_link_list());
	// The line goes, never the list: the Live robot is still linked, in the
	// same compact list.
	CHECK(has_class(section_classes(html, "section-cards"), "section-links"));
	CHECK(html.find(R"(href="/robots/live-robot")") != std::string::npos);
	CHECK(html.find("Hidden Robot") == std::string::npos);
	CHECK(html.find("/robots/hidden-robot") == std::string::npos);
	// A link to no robot at all is the 404 too.
	CHECK(html.find("Ghost Robot") == std::string::npos);
}

TEST_CASE("link list keeps a link to a Not-on-site robot in an administrator's preview", "[content_page]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	add_live_robot(fixture, "live-robot", "Live Robot");
	auto hidden      = robot_entry{};
	hidden.slug      = "hidden-robot";
	hidden.name      = "Hidden Robot";
	hidden.published = false;
	fixture.content.add_robot(hidden);

	const auto html = render_one_section_preview(fixture, robots_link_list());
	CHECK(html.find(R"(href="/robots/live-robot")") != std::string::npos);
	CHECK(html.find(R"(href="/robots/hidden-robot")") != std::string::npos);
	CHECK(html.find("Ghost Robot") != std::string::npos);
}

// ── Public sections show only what is there ─────────────────────────────────

TEST_CASE("a section with nothing under its heading is not rendered", "[content_page]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.media.upsert_asset({.key = "gap.photo", .path = "img/gap.jpg"});

	section_entry marker;
	marker.type            = "text";
	marker.heading         = "About";
	marker.body            = "NEEDS-INPUT: no text on the live page";
	const auto marker_html = render_one_section(fixture, marker);
	CHECK(section_classes(marker_html, "section-text").empty());
	CHECK(marker_html.find("NEEDS-INPUT") == std::string::npos);

	// A marker body beside a real image: the image alone, one column.
	auto with_image       = marker;
	with_image.asset_key  = "gap.photo";
	const auto image_html = render_one_section(fixture, with_image);
	const auto classes    = section_classes(image_html, "section-text");
	CHECK_FALSE(classes.empty());
	CHECK_FALSE(has_class(classes, "section-split"));
	CHECK(image_html.find("NEEDS-INPUT") == std::string::npos);
	CHECK(image_html.find("img/gap.jpg") != std::string::npos);

	// A marker heading over a real body: the body, no h2.
	section_entry heading_marker;
	heading_marker.type     = "text";
	heading_marker.heading  = "NEEDS-INPUT: no heading";
	heading_marker.body     = "Real words.";
	const auto heading_html = render_one_section(fixture, heading_marker);
	CHECK(heading_html.find("Real words.") != std::string::npos);
	CHECK(heading_html.find("NEEDS-INPUT") == std::string::npos);

	// A heading and a missing image: nothing.
	section_entry hero;
	hero.type      = "hero";
	hero.heading   = "Welcome";
	hero.asset_key = "gap.gone";
	CHECK(section_classes(render_one_section(fixture, hero), "section-hero").empty());

	// Cards whose body is a marker: no cards, and with no image no section.
	section_entry cards;
	cards.type    = "cards";
	cards.heading = "Resources";
	cards.body    = "NEEDS-INPUT: no list";
	CHECK(section_classes(render_one_section(fixture, cards), "section-cards").empty());
}

TEST_CASE("a section's missing image is looked up and logged once per render", "[content_page]")
{
	// One lookup, so the split decision and the image drawn can never disagree
	// (two reads of the media store, with an admin's delete between them,
	// handed Wt a null widget), and one stderr line per missing key.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	for(const auto* type: {"text", "hero"})
	{
		section_entry section;
		section.type      = type;
		section.heading   = "About";
		section.body      = "Real words.";
		section.asset_key = "once.gone";

		std::stringstream captured;
		auto* const       old  = std::cerr.rdbuf(captured.rdbuf());
		const auto        html = render_one_section(fixture, section);
		std::cerr.rdbuf(old);

		INFO(type);
		CHECK(html.find("Real words.") != std::string::npos);
		const auto  log   = captured.str();
		std::size_t lines = 0;
		for(auto at = log.find("unresolved asset key 'once.gone'"); at != std::string::npos;
		    at      = log.find("unresolved asset key 'once.gone'", at + 1))
		{
			++lines;
		}
		CHECK(lines == 1);
	}
}

TEST_CASE("a gallery is rendered only when one of its photos resolves", "[content_page]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.media.upsert_asset({.key = "album.shown", .path = "img/shown.jpg"});
	fixture.media.upsert_media_item(
	  {.year = 2024, .album = "only-missing", .caption = "Gone", .asset_key = "album.gone"});
	fixture.media.upsert_media_item({.year      = 2024,
	                                 .album     = "one-shown",
	                                 .caption   = "NEEDS-INPUT: caption",
	                                 .asset_key = "album.shown",
	                                 .words     = {.alt_text = "A robot"}});
	fixture.media.upsert_media_item(
	  {.year = 2024, .album = "one-shown", .caption = "Gone too", .asset_key = "album.gone"});

	section_entry empty;
	empty.type      = "gallery";
	empty.heading   = "2023";
	empty.asset_key = "no-such-album";
	CHECK(section_classes(render_one_section(fixture, empty), "section-gallery").empty());

	auto missing      = empty;
	missing.heading   = "2024";
	missing.asset_key = "only-missing";
	CHECK(section_classes(render_one_section(fixture, missing), "section-gallery").empty());

	auto shown      = empty;
	shown.heading   = "2025";
	shown.asset_key = "one-shown";
	const auto html = render_one_section(fixture, shown);
	CHECK_FALSE(section_classes(html, "section-gallery").empty());
	// One figure: the photo that resolves, its marker caption dropped, and the
	// missing photo's figure and caption gone with it.
	std::size_t figures = 0;
	for(auto at = html.find("<figure"); at != std::string::npos; at = html.find("<figure", at + 1))
	{
		++figures;
	}
	CHECK(figures == 1);
	CHECK(html.find("figcaption") == std::string::npos);
	CHECK(html.find("Gone too") == std::string::npos);
}

TEST_CASE("two galleries with cleared headings name their strips apart, and one with a heading by it",
          "[content_page]")
{
	// Each strip is a region; two named by the page's title alone would be
	// two regions of one name. A cleared heading names it by the title and a
	// hidden "Photos", numbered among the page's other such strips.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.media.upsert_asset({.key = "strip.one", .path = "img/strip-one.jpg"});
	fixture.media.upsert_media_item(
	  {.year = 2024, .album = "strips", .asset_key = "strip.one", .ordinal = 1, .words = {.alt_text = "A robot"}});

	page_entry page;
	page.slug      = "two-strips";
	page.title     = "Two strips";
	page.published = true;
	page.id        = fixture.content.add_page(page);
	std::vector<section_entry> sections;
	for(const auto& [id, heading]: {std::pair{1, ""}, std::pair{2, "Our year"}, std::pair{3, ""}})
	{
		section_entry gallery;
		gallery.id              = id;
		gallery.page_id         = page.id;
		gallery.ordinal         = id;
		gallery.type            = "gallery";
		gallery.heading         = heading;
		gallery.asset_key       = "strips";
		gallery.gallery_display = "strip";
		sections.push_back(gallery);
	}

	auto         ctx = fixture.context();
	live_images  images{fixture.media};
	content_page view{page, sections, ctx, images, {}, render_mode::live};
	const auto   html = render(view);

	CHECK(html.find("aria-labelledby=\"content-page-title gallery-1-name\"") != std::string::npos);
	CHECK(html.find("aria-labelledby=\"gallery-2-heading\"") != std::string::npos);
	CHECK(html.find("aria-labelledby=\"content-page-title gallery-3-name\"") != std::string::npos);
	const auto first  = html.find("id=\"gallery-1-name\"");
	const auto second = html.find("id=\"gallery-3-name\"");
	REQUIRE(first != std::string::npos);
	REQUIRE(second != std::string::npos);
	CHECK(html.substr(first, 80).find(">Photos<") != std::string::npos);
	CHECK(html.substr(second, 80).find(">Photos 2<") != std::string::npos);
	// The heading names its own strip; nothing hidden is added for it.
	CHECK(html.find("gallery-2-name") == std::string::npos);
}

// ── The dashboard ────────────────────────────────────────────────────────────

namespace
{
	// The worklist pages (admin_routes.hpp): each image list on its own page,
	// the overview's tiles across the top.
	std::string page_of(admin::worklist list)
	{
		return std::string{admin::worklist_path(list)};
	}
	const std::string missing_page  = page_of(admin::worklist::missing);
	const std::string unlisted_page = page_of(admin::worklist::unlisted);
	const std::string unused_page   = page_of(admin::worklist::unused);

	// The rendered markup of the element with this id, or "" when there is
	// none: the worklists are containers of rows, not a single WText.
	std::string section_html(Wt::WWidget& root, const std::string& id)
	{
		auto* const found = find_by_id<Wt::WWidget>(root, id);
		return found == nullptr ? std::string{} : render(*found);
	}

	int count_of(const std::string& haystack, const std::string& needle)
	{
		int         found = 0;
		std::size_t at    = haystack.find(needle);
		while(at != std::string::npos)
		{
			++found;
			at = haystack.find(needle, at + needle.size());
		}
		return found;
	}
} // namespace

TEST_CASE("the dashboard counts what the site holds and what it is still missing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	auto           ctx = fixture.context();

	const auto page_id = fixture.add_page("frc", true);
	fixture.add_section(page_id, 1, "text");
	fixture.add_page("ftc-1", false);

	robot_entry robot;
	robot.year           = 2020;
	robot.name           = "Tim";
	robot.slug           = "tim-2020";
	robot.specs          = "NEEDS-INPUT: robot specifications are not published";
	robot.awards         = "NEEDS-INPUT: awards are not published";
	robot.hero_asset_key = "robot.tim-2020.hero";
	fixture.content.add_robot(robot);

	sponsor_entry sponsor;
	sponsor.name = "Example Foundation";
	sponsor.tier = "Foundations";
	fixture.content.add_sponsor(sponsor);

	const auto screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);
	REQUIRE(screen != nullptr);

	// What the site holds is not counted any more: only what needs work
	// (sub-project 11). The "[glance]" cases below pin the rows.

	// Two markers on one robot. The README's inventory is a grep, and a
	// dashboard that undercounted would let that inventory shrink without
	// anybody resolving anything.
	CHECK(text_of(*screen, "count-needs-input") == "2");

	// The media store is empty, so the robot's hero image is referenced and
	// missing. Assets are absent at build time by design, which is exactly why
	// this is invisible everywhere except startup's stderr.
	CHECK(text_of(*screen, "count-unresolved") == "1");
	// The list itself is on its own page, under the same tiles.
	const auto page = admin::render_admin_screen(missing_page, ctx);
	REQUIRE(page != nullptr);
	CHECK(text_of(*page, "count-unresolved") == "1");
	CHECK(section_html(*page, "dashboard-missing").find("robot.tim-2020.hero") != std::string::npos);
}

// The dashboard's own wiring of media::find_unlisted_files — the report's caller,
// not find_unlisted_files itself (test_media_worklist.cpp already covers the
// function directly). Pins the count row and the paragraph naming the
// orphan, and that a file a manifest entry DOES name is not listed as one.
TEST_CASE("the dashboard reports image files that no manifest entry names")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.write_media_file("img/logo.png");
	fixture.write_media_file("img/stray.png");

	media::manifest_document document;
	asset_entry              asset;
	asset.key  = "logo.site";
	asset.path = "img/logo.png";
	document.assets.push_back(asset);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);

	CHECK(text_of(*screen, "count-orphans") == "1");
	const auto orphan_text = section_html(*screen, "dashboard-unlisted");
	CHECK(orphan_text.find("img/stray.png") != std::string::npos);
	// The named asset's own file must not appear as an orphan.
	CHECK(orphan_text.find("img/logo.png") == std::string::npos);
	// And the false claim this list used to make is gone.
	CHECK(render(*screen).find("They are not served") == std::string::npos);
}

// The three worklists are lists: one <li> per problem, never a comma-joined
// paragraph. Two missing keys, one of them used twice, so the row count and
// the link count differ and a list built per USE rather than per KEY fails.
TEST_CASE("the dashboard lists each missing key as a list item with a View link")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	auto           ctx = fixture.context();

	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Unnamed Robot";
	robot.slug           = "unnamed-robot-2025";
	robot.hero_asset_key = "shared.missing";
	fixture.content.add_robot(robot);

	sponsor_entry sponsor;
	sponsor.name           = "Alpha Inc";
	sponsor.tier           = "Business";
	sponsor.logo_asset_key = "shared.missing";
	fixture.content.add_sponsor(sponsor);

	const auto    page_id = fixture.add_page("frc", true);
	section_entry hero;
	hero.page_id   = page_id;
	hero.ordinal   = 1;
	hero.type      = "hero";
	hero.asset_key = "frc.missing";
	fixture.content.add_section(hero);

	// A gallery section's album name, which must NOT be reported.
	section_entry gallery;
	gallery.page_id   = page_id;
	gallery.ordinal   = 2;
	gallery.type      = "gallery";
	gallery.asset_key = "2025";
	fixture.content.add_section(gallery);

	const auto screen = admin::render_admin_screen(missing_page, ctx);
	REQUIRE(screen != nullptr);

	CHECK(text_of(*screen, "count-unresolved") == "2");

	const auto missing = section_html(*screen, "dashboard-missing");
	CHECK(count_of(missing, "<li") == 2);
	// One View link per USE: three uses across the two keys.
	CHECK(count_of(missing, "<a ") == 3);
	CHECK(count_of(missing, ">View<") == 3);
	// Slashless, for the reason the sub-nav test above gives: Wt renders an
	// InternalPath link relative to the deployment path.
	CHECK(missing.find("robots/unnamed-robot-2025\"") != std::string::npos);
	CHECK(missing.find("frc\"") != std::string::npos);
	CHECK(missing.find("Robot: Unnamed Robot (2025)") != std::string::npos);
	CHECK(missing.find("2025<") == std::string::npos);

	// The comma paragraph is gone, and the empty lists say so in a sentence,
	// each on its own page.
	const auto html = render(*screen);
	CHECK(html.find("dashboard-unresolved") == std::string::npos);
	CHECK(html.find("id=\"dashboard-missing-empty\"") == std::string::npos);
	// One list per page: the others are not drawn here.
	CHECK(html.find("id=\"dashboard-unlisted\"") == std::string::npos);
	CHECK(html.find("id=\"dashboard-unused\"") == std::string::npos);
	CHECK(render(*admin::render_admin_screen(unlisted_page, ctx)).find("id=\"dashboard-unlisted-empty\"") !=
	      std::string::npos);
	CHECK(render(*admin::render_admin_screen(unused_page, ctx)).find("id=\"dashboard-unused-empty\"") !=
	      std::string::npos);
}

// The other two lists' rows: an unused image's thumbnail is decorative (its
// key and alt text are beside it), and an unlisted file shows its size. A
// pending/ file nothing names is unlisted; one an unfinished upload's entry
// names is not — and the dashboard finishes that upload before listing.
TEST_CASE("the dashboard lists unused images with a thumbnail and unlisted files with their size")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	std::filesystem::create_directories(fixture.media_root / "pending");
	fixture.write_media_file("img/unused.png");
	fixture.write_media_file("pending/leftover.png");

	media::manifest_document document;
	asset_entry              asset;
	asset.key  = "nobody.uses.this";
	asset.path = "img/unused.png";
	document.assets.push_back(asset);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unused_page, ctx);
	REQUIRE(screen != nullptr);

	CHECK(text_of(*screen, "count-unused") == "1");
	const auto unused = section_html(*screen, "dashboard-unused");
	CHECK(count_of(unused, "<li") == 1);
	CHECK(unused.find("nobody.uses.this") != std::string::npos);
	// Its key and file name, and never words of its own: an image has none
	// (alt text per use), so the words an old manifest gave it are not shown.
	CHECK(unused.find(">img/unused.png<") != std::string::npos);
	CHECK(unused.find("An image nothing refers to") == std::string::npos);
	CHECK(unused.find("src=\"/asset/img/unused.png\"") != std::string::npos);
	CHECK(unused.find("alt=\"\"") != std::string::npos);

	const auto unlisted_screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(unlisted_screen != nullptr);
	CHECK(text_of(*unlisted_screen, "count-orphans") == "1");
	const auto unlisted = section_html(*unlisted_screen, "dashboard-unlisted");
	CHECK(count_of(unlisted, "<li") == 1);
	CHECK(unlisted.find("pending/leftover.png") != std::string::npos);
	// write_media_file writes "a real file": eleven bytes.
	CHECK(unlisted.find("11 bytes") != std::string::npos);
	CHECK(unlisted.find("reachable by anyone who knows") != std::string::npos);

	const auto missing_screen = admin::render_admin_screen(missing_page, ctx);
	REQUIRE(missing_screen != nullptr);
	CHECK(render(*missing_screen).find("id=\"dashboard-missing-empty\"") != std::string::npos);
}

// An unlisted image's thumbnail comes from the admin-only preview, never from
// /asset/ (which would make a picture nobody published load from the public
// route on a pending/ file it cannot serve anyway). A file whose bytes are not
// a JPEG or PNG gets a text badge instead: the preview answers it 404, so an
// <img> there would be a broken image.
TEST_CASE("the dashboard's unlisted rows show a preview thumbnail, or say a file is not an image")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	std::filesystem::create_directories(fixture.media_root / "pending");
	{
		std::ofstream out{fixture.media_root / "img" / "stray photo.png", std::ios::binary};
		out << std::string{"\x89PNG\r\n\x1a\n", 8} << "rest";
	}
	{
		std::ofstream out{fixture.media_root / "pending" / "half.jpg", std::ios::binary};
		out << std::string{"\xFF\xD8\xFF\xE0", 4} << "rest";
	}
	fixture.write_media_file("img/.DS_Store");
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);

	const auto unlisted = section_html(*screen, "dashboard-unlisted");
	CHECK(count_of(unlisted, "<li") == 3);
	CHECK(count_of(unlisted, "<img") == 2);
	CHECK(unlisted.find("src=\"/unlisted/img/stray%20photo.png\"") != std::string::npos);
	CHECK(unlisted.find("src=\"/unlisted/pending/half.jpg\"") != std::string::npos);
	CHECK(unlisted.find("/asset/") == std::string::npos);
	CHECK(unlisted.find("width=\"44\"") != std::string::npos);
	CHECK(unlisted.find("alt=\"\"") != std::string::npos);
	CHECK(count_of(unlisted, "Not an image") == 1);
	CHECK(unlisted.find("img/.DS_Store") != std::string::npos);
}

// An entry still naming pending/ is an unfinished upload, and the dashboard
// finishes it before computing anything — so its file is neither unlisted nor
// left unreachable.
TEST_CASE("the dashboard finishes an unfinished upload before listing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	std::filesystem::create_directories(fixture.media_root / "pending");
	fixture.write_media_file("pending/upload.png");

	media::manifest_document document;
	asset_entry              asset;
	asset.key  = "half.done";
	asset.path = "pending/upload.png";
	document.assets.push_back(asset);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unused_page, ctx);
	REQUIRE(screen != nullptr);

	CHECK(std::filesystem::exists(fixture.media_root / "img/upload.png"));
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "pending/upload.png"));
	CHECK(text_of(*screen, "count-orphans").empty());
	CHECK(section_html(*screen, "dashboard-unused").find("src=\"/asset/img/upload.png\"") != std::string::npos);
}

// A manifest that does not parse: the three lists are not worked out from
// whatever part of it did, which would report every dropped entry's file as
// unlisted. The rest of the dashboard still renders.
TEST_CASE("the dashboard says so when the image list cannot be read, rather than listing from half of it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.write_media_file("img/named-by-the-broken-manifest.png");
	{
		std::ofstream out{fixture.media_root / "manifest.json", std::ios::binary};
		out << "{ this is not json";
	}

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);

	CHECK_FALSE(text_of(*screen, "dashboard-images-unreadable").empty());
	// Unfinished uploads could not even be CHECKED, which is what the summary
	// says; it must not claim that one is unfinished.
	const auto summary = text_of(*screen, "dashboard-summary");
	CHECK(summary.find("could not be checked") != std::string::npos);
	CHECK(summary.find("upload is unfinished") == std::string::npos);
	const auto html = render(*screen);
	CHECK(html.find("id=\"count-orphans\"") == std::string::npos);
	CHECK(html.find("id=\"dashboard-unlisted\"") == std::string::npos);
	CHECK(html.find("named-by-the-broken-manifest") == std::string::npos);
	// The glance says so too, rather than having nothing to count.
	CHECK(find_by_id<Wt::WWidget>(*screen, "glance-images-unreadable") != nullptr);
}

// A manifest that PARSES but fails validation — here, one entry whose file was
// removed by hand, which is itself a missing image. manifest_writer::load()
// reports that among its errors and still returns the whole parsed document,
// so the lists are worked out from it: hiding all three over one bad entry,
// and calling the file "could not be read", would both be false. And no
// upload is pending, so nothing may claim one is unfinished.
TEST_CASE("the dashboard still lists images when the image list only fails validation")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.write_media_file("img/present.png");
	fixture.write_media_file("img/removed-by-hand.png");

	media::manifest_document document;
	asset_entry              present;
	present.key  = "present.unused";
	present.path = "img/present.png";
	document.assets.push_back(present);
	asset_entry removed = present;
	removed.key         = "removed.by.hand";
	removed.path        = "img/removed-by-hand.png";
	document.assets.push_back(removed);
	REQUIRE(fixture.seed_manifest(document).ok);
	std::filesystem::remove(fixture.media_root / "img/removed-by-hand.png");

	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Unnamed Robot";
	robot.slug           = "unnamed-robot-2025";
	robot.hero_asset_key = "never.uploaded";
	fixture.content.add_robot(robot);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(missing_page, ctx);
	REQUIRE(screen != nullptr);

	CHECK(text_of(*screen, "dashboard-images-unreadable").empty());
	// Said, and pointed at the screen that fixes it.
	CHECK(text_of(*screen, "dashboard-images-invalid").find("Media") != std::string::npos);

	CHECK(text_of(*screen, "count-unresolved") == "1");
	CHECK(section_html(*screen, "dashboard-missing").find("never.uploaded") != std::string::npos);
	const auto unused_screen = admin::render_admin_screen(unused_page, ctx);
	REQUIRE(unused_screen != nullptr);
	CHECK(section_html(*unused_screen, "dashboard-unused").find("present.unused") != std::string::npos);
	CHECK(text_of(*screen, "count-orphans").empty());

	CHECK(text_of(*screen, "dashboard-summary").find("unfinished") == std::string::npos);
}

// The same validation-only failure with nothing else to count: the one image
// is referenced and on disk, and only a place with no words is wrong. Zero rows
// must not read as "Nothing needs attention right now." above the sentence
// saying the image list has errors.
TEST_CASE("an image list that only fails validation has its own glance row, never the empty sentence", "[glance]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.write_media_file("img/present.png");
	{
		std::ofstream out{fixture.media_root / "manifest.json", std::ios::binary};
		out
		  << R"({ "assets": [ { "key": "robot.hero", "file": "img/present.png" } ], "places": [ { "place": "robot:1", "image": "robot.hero", "alt": "" } ] })";
	}

	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Unnamed Robot";
	robot.slug           = "unnamed-robot-2025";
	robot.hero_asset_key = "robot.hero";
	fixture.content.add_robot(robot);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);
	REQUIRE(screen != nullptr);

	const auto page = admin::render_admin_screen(missing_page, ctx);
	REQUIRE(page != nullptr);
	REQUIRE_FALSE(text_of(*page, "dashboard-images-invalid").empty());
	CHECK(text_of(*screen, "count-unresolved").empty());
	CHECK(text_of(*screen, "count-unused").empty());
	CHECK(text_of(*screen, "count-orphans").empty());

	CHECK(find_by_id<Wt::WWidget>(*screen, "dashboard-glance-empty") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "glance-images-unreadable") == nullptr);
	const auto glance = section_html(*screen, "dashboard-glance");
	CHECK(glance.find("Needs attention") != std::string::npos);
	auto* const link = find_by_id<Wt::WAnchor>(*screen, "glance-images-invalid");
	REQUIRE(link != nullptr);
	CHECK(link->link().url().ends_with("admin/worklists/problems"));
	const auto tile = render(*link);
	CHECK(tile.find("Image list has problems") != std::string::npos);
	CHECK(tile.find("The image list has errors") != std::string::npos);
	// Two tiles: the problems, and the robot's place, whose malformed entry
	// the gate dropped, so its image shows with no words (Missing
	// descriptions). Nothing else has a count to give.
	CHECK(count_of(glance, "class=\"admin-tile-count\"") == 2);
	CHECK(find_by_id<Wt::WAnchor>(*screen, "tile-descriptions") != nullptr);
}

TEST_CASE("the dashboard's export button writes fixtures under the app root")
{
	Wt::Test::WTestEnvironment env;

	const auto approot = test_support::unique_temp_path("ntr-dashboard-export");
	std::filesystem::remove_all(approot);
	std::filesystem::create_directories(approot);
	env.setAppRoot(approot.string());

	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	auto ctx = fixture.context();
	fixture.add_page("frc", true);

	auto screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);
	REQUIRE(screen != nullptr);

	// Pressing the button a coach presses, not calling export_content
	// directly. A render-only check here would leave the connection between
	// the two deletable with ctest green — the same reason test_history_view
	// drives its Revert button rather than asserting on markup.
	click(*screen, "export-content");

	CHECK(std::filesystem::exists(approot / "content" / "pages.json"));
	CHECK(std::filesystem::exists(approot / "content" / "robots.json"));
	CHECK(std::filesystem::exists(approot / "content" / "sponsors.json"));
	CHECK(std::filesystem::exists(approot / "content" / "events.json"));

	// The confirmation names the destination. An export that says only "done"
	// leaves a coach with no way to find the files it wrote, and the
	// destination is derived from --approot, which is the thing most likely to
	// be wrong.
	const auto html = render(*screen) + test_support::toast_said();
	CHECK(html.find("Exported 1 pages") != std::string::npos);
	CHECK(html.find((approot / "content").string()) != std::string::npos);

	std::filesystem::remove_all(approot);
}

TEST_CASE("the dashboard says so when an export fails, rather than claiming one happened")
{
	Wt::Test::WTestEnvironment env;
	// A file where the content directory should be, so create_directories and
	// every write under it fail. Reachable in earnest: --approot pointed at a
	// path that is not a directory.
	const auto approot = test_support::unique_temp_path("ntr-dashboard-export-blocked");
	std::filesystem::remove_all(approot);
	std::filesystem::create_directories(approot);
	{
		std::ofstream out{approot / "content"};
		out << "not a directory";
	}
	env.setAppRoot(approot.string());

	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	auto ctx = fixture.context();
	fixture.add_page("frc", true);

	auto screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);
	REQUIRE(screen != nullptr);
	click(*screen, "export-content");

	const auto message = text_of(*screen, "dashboard-summary");
	CHECK(message.find("Nothing was exported") != std::string::npos);
	// The path is in the sentence, not just in a server log nobody reads.
	CHECK(message.find((approot / "content").string()) != std::string::npos);

	std::filesystem::remove_all(approot);
}

TEST_CASE("a refused export names every offending collection, not just the first")
{
	Wt::Test::WTestEnvironment env;

	const auto approot = test_support::unique_temp_path("ntr-dashboard-export-multi");
	std::filesystem::remove_all(approot);
	std::filesystem::create_directories(approot / "content");

	// Two populated fixtures against a database holding neither, which is what
	// the no-clobber guard exists to refuse. It pushes one error PER
	// COLLECTION, so this produces exactly two — and content_export.cpp's own
	// comment says why both have to reach the operator: "An operator who fixed
	// one refusal only to hit the next would reasonably conclude the command
	// was broken rather than that their --approot was."
	//
	// The realistic shape of this is not exotic: --approot one directory off,
	// or a staging database, gives a source with some collections populated and
	// others empty.
	std::ofstream{approot / "content" / "robots.json"} << R"({"robots":[{"slug":"tim","name":"Tim"}]})";
	std::ofstream{approot / "content" / "sponsors.json"} << R"({"sponsors":[{"name":"A"},{"name":"B"}]})";

	env.setAppRoot(approot.string());
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	auto ctx = fixture.context();
	// One page, so pages.json is NOT a third refusal — the point of this test
	// is two errors reported where the code used to report one, and a third
	// would pass just as well against a bug that reported only the last.
	fixture.add_page("frc", true);

	auto screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);
	REQUIRE(screen != nullptr);
	click(*screen, "export-content");

	const auto message = text_of(*screen, "dashboard-summary");
	CHECK(message.find("Nothing was exported") != std::string::npos);

	// Both named, by collection and by path. Reporting errors.front() alone
	// satisfies the robots half and drops the sponsors half entirely, which is
	// what this pins.
	CHECK(message.find("0 robots") != std::string::npos);
	CHECK(message.find("0 sponsors") != std::string::npos);
	CHECK(message.find((approot / "content" / "robots.json").string()) != std::string::npos);
	CHECK(message.find((approot / "content" / "sponsors.json").string()) != std::string::npos);

	// And the counts each refusal is protecting, so a coach can tell the two
	// apart rather than reading one number twice.
	CHECK(message.find("currently describes 1") != std::string::npos);
	CHECK(message.find("currently describes 2") != std::string::npos);

	// Nothing was written, which is the other half of "Nothing was exported":
	// the guard returns before the write loop, so the fixtures are untouched
	// and events.json was never created.
	CHECK_FALSE(std::filesystem::exists(approot / "content" / "events.json"));

	std::filesystem::remove_all(approot);
}

TEST_CASE("the dashboard carries one h1, unskipped headings and a scope on every th")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::admin);
	auto       ctx     = fixture.context();
	const auto page_id = fixture.add_page("frc", true);
	fixture.revisions.record(admin::entity_kind::page, 1, "{}", 0, "Changed the title");
	// One missing image, so the glance has a table to check.
	section_entry hero;
	hero.page_id   = page_id;
	hero.ordinal   = 1;
	hero.type      = "hero";
	hero.asset_key = "frc.missing";
	fixture.content.add_section(hero);

	const auto screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);

	// The same properties test_entity_editors pins for the four editor
	// screens, checked here because this screen is built by a different file
	// and nothing else would notice it growing a second <h1> or opening at
	// <h3>. Both are silent for anyone reading the screen with their eyes.
	const auto count_of = [](const std::string& haystack, const std::string& needle) {
		int         found = 0;
		std::size_t at    = haystack.find(needle);
		while(at != std::string::npos)
		{
			++found;
			at = haystack.find(needle, at + needle.size());
		}
		return found;
	};

	CHECK(count_of(html, "<h1") == 1);
	// Needs attention, Recent changes and Export: the image lists are on
	// pages of their own now, and so is the review dialog that serves them.
	CHECK(count_of(html, "<h2") == 3);
	CHECK(html.find("review-dialog") == std::string::npos);
	// No <h3> anywhere, so no skip is possible; and no heading below <h2>
	// jumping past one. The dashboard's sections are all peers.
	CHECK(count_of(html, "<h4") == 0);

	// The tiles are a list of links, not a table, and Recent changes a list:
	// no table is left on the overview to need a caption.
	CHECK(count_of(html, "<table") == 0);
	// Only the tiles with something to do: here the one missing image.
	CHECK(count_of(html, "class=\"admin-tile-count\"") == 1);

	// A worklist page: still one h1 (the list's name), then Needs attention,
	// the list, the review dialog's own heading and its close question's,
	// and the same two for the question asked over it (all closed, but in
	// the markup).
	const auto page = admin::render_admin_screen(missing_page, ctx);
	REQUIRE(page != nullptr);
	const auto page_html = render(*page);
	CHECK(count_of(page_html, "<h1") == 1);
	CHECK(page_html.find(">Missing images</h1>") != std::string::npos);
	CHECK(count_of(page_html, "<h2") == 6);
	CHECK(page_html.find("id=\"review-dialog-confirm-q\"") != std::string::npos);
	CHECK(page_html.find("id=\"repoint-confirmation-title\"") != std::string::npos);
	CHECK(count_of(page_html, "<h4") == 0);
}

TEST_CASE("the dashboard renders rather than 500s when the database cannot be read")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::admin);
	auto ctx = fixture.context();
	fixture.add_page("frc", true);

	// Corrupt the file the five stores share. Wt::Dbo then throws
	// "file is not a database" — a std::exception subclass — out of the first
	// query the screen makes.
	//
	// This is what makes the guard's reachability a fact rather than a claim.
	// An earlier comment on it said the throw was unreachable because to_json
	// only ever serialises strings and ints. True of the serialiser, wrong
	// about serialise_content, which reads the database first. And the
	// original guard did not even help: referenced_asset_keys() and
	// revisions.recent() sat outside it on the same broken connection.
	{
		std::ofstream out{fixture.db_path, std::ios::binary | std::ios::trunc};
		out << "this is not a database";
	}

	// Constructing the screen must not throw. This is the state in which a
	// coach opens /admin to find out what is wrong, and a 500 here tells them
	// nothing at all.
	std::unique_ptr<Wt::WWidget> screen;
	REQUIRE_NOTHROW(screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx));
	REQUIRE(screen != nullptr);

	const auto message = text_of(*screen, "dashboard-read-error");
	CHECK(message.find("could not be read") != std::string::npos);

	// No counts table at all, rather than one full of zeroes: "0 pages" on a
	// site that has some is a number a coach would act on.
	CHECK(find_by_id<Wt::WWidget>(*screen, "dashboard-glance") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "dashboard-glance-empty") == nullptr);

	// The export button still renders for an Admin. It is the one control here
	// that might help, and export_content catches its own failures.
	REQUIRE(find_by_id<Wt::WPushButton>(*screen, "export-content") != nullptr);

	// Pressing it is not driven here: the press re-reads the account first
	// (every admin write does), and the corrupted file is the account store too.
}

TEST_CASE("an export pressed after the admin became a coach writes nothing", "[admin_shell]")
{
	Wt::Test::WTestEnvironment env;
	const auto                 approot = test_support::unique_temp_path("ntr-dashboard-export-demoted");
	std::filesystem::create_directories(approot);
	env.setAppRoot(approot.string());
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	const auto     user = fixture.sign_in_as(auth::role::admin);
	auto           ctx  = fixture.context();
	fixture.add_page("frc", true);

	auto screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);
	REQUIRE(screen != nullptr);
	REQUIRE(find_by_id<Wt::WPushButton>(*screen, "export-content") != nullptr);

	fixture.demote(user, auth::role::coach);
	click(*screen, "export-content");

	CHECK(text_of(*screen, "dashboard-summary")
	        .starts_with("Nothing was exported: you are no longer permitted to export the site's text"));
	CHECK_FALSE(std::filesystem::exists(approot / "content" / "pages.json"));

	std::filesystem::remove_all(approot);
}

TEST_CASE("the render context carries the media store's location and its writer", "[admin_shell]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"context-media"};
	auto           ctx = fixture.context();

	// The tier-2 editors write media/manifest.json, and a widget cannot be
	// handed a path through a global. Both come through the context for the
	// reason the struct exists: a renderer that needs nothing new is untouched
	// when a dependency is added.
	CHECK(ctx.media_dir == fixture.media_root);
	CHECK(ctx.manifest.manifest_path() == fixture.media_root / "manifest.json");
	CHECK(ctx.manifest.backups_dir() == fixture.media_root / "backups");
}

TEST_CASE("path_for and find_screen agree for every admin screen", "[admin_routes]")
{
	// The four editor_path helpers build their URLs from path_for now, instead
	// of spelling "/admin/robots/" a second time beside the table that already
	// declares it. That is only safe while the two directions agree, so this
	// asserts the round trip rather than trusting it: a screen whose path_for
	// answer does not resolve back through find_screen would send every Save
	// on that editor to a URL the router turns into a 404.
	for(const auto& info: admin::admin_screens)
	{
		const auto path = admin::path_for(info.id);
		CHECK_FALSE(path.empty());
		CHECK(path == info.path);

		const auto* const resolved = admin::find_screen(path);
		REQUIRE(resolved != nullptr);
		CHECK(resolved->id == info.id);
	}
}

// The review popups, driven through the dashboard's own controls: a Review
// button per unlisted and unused row, one shared dialog, a confirmation inside
// it, and the row leaving its list with the counts following.
TEST_CASE("reviewing an unlisted file and deleting it removes its row and updates the count", "[review]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// The review actions re-read the actor before they write.
	fixture.sign_in_as(auth::role::coach);
	fixture.write_media_file("img/first.png");
	fixture.write_media_file("img/second.png");

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);
	REQUIRE(text_of(*screen, "count-orphans") == "2");

	// One Review button per row, named for what it reviews.
	const auto unlisted = section_html(*screen, "dashboard-unlisted");
	CHECK(count_of(unlisted, ">Review</button>") == 2);
	CHECK(unlisted.find("aria-label=\"Review img/first.png\"") != std::string::npos);

	click(*screen, "dashboard-unlisted-review-1");
	auto* const dialog = find_by_id<Wt::WWidget>(*screen, "review-dialog");
	REQUIRE(dialog != nullptr);
	CHECK(render(*dialog).find("img/first.png") != std::string::npos);

	// Delete asks first, over the review, which stays open underneath;
	// Cancel deletes nothing and closes only the question.
	click(*screen, "review-delete");
	auto* const question = find_by_id<ui::modal_dialog>(*screen, "review-confirmation");
	REQUIRE(question != nullptr);
	CHECK(question->is_open());
	CHECK(question->title() == "Delete img/first.png from the server?");
	CHECK(render(*question).find("There is no undo.") != std::string::npos);
	CHECK(find_by_id<Wt::WPushButton>(*screen, "review-confirm-action")->text().toUTF8() == "Delete permanently");
	CHECK(find_by_id<ui::modal_dialog>(*screen, "review-dialog")->is_open());
	click(*screen, "review-confirm-safe");
	CHECK_FALSE(question->is_open());
	CHECK(find_by_id<ui::modal_dialog>(*screen, "review-dialog")->is_open());
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "first.png"));

	click(*screen, "review-delete");
	click(*screen, "review-confirm-action");
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / "first.png"));
	CHECK(text_of(*screen, "count-orphans") == "1");
	const auto after = section_html(*screen, "dashboard-unlisted");
	CHECK(after.find("img/first.png") == std::string::npos);
	CHECK(after.find("img/second.png") != std::string::npos);

	// The last one: the list gives way to its empty-state sentence.
	click(*screen, "dashboard-unlisted-review-2");
	click(*screen, "review-delete");
	click(*screen, "review-confirm-action");
	CHECK(text_of(*screen, "count-orphans").empty());
	CHECK(find_by_id<Wt::WWidget>(*screen, "dashboard-unlisted-empty") != nullptr);
	CHECK(section_html(*screen, "dashboard-unlisted").find("<ul") == std::string::npos);
}

TEST_CASE("adopting an unlisted file moves it to the unused list", "[review]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// The review actions re-read the actor before they write.
	fixture.sign_in_as(auth::role::coach);
	{
		// A PNG the upload rules accept: chunk CRCs and all.
		png_builder builder;
		builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		builder.chunk("IDAT", "compressed image data");
		builder.chunk("IEND", "");
		std::ofstream out{fixture.media_root / "img" / "found.png", std::ios::binary};
		out << builder.bytes;
	}

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);
	REQUIRE(text_of(*screen, "count-unused").empty());

	click(*screen, "dashboard-unlisted-review-1");
	click(*screen, "review-adopt");
	type_into(*screen, "review-adopt-key-select", "Another key…");
	type_into(*screen, "review-adopt-key-other", "found.photo");
	// Two ways back, each saying what it gives up: the form's ends the
	// adding, the question's goes back to the form.
	CHECK(find_by_id<Wt::WPushButton>(*screen, "review-cancel")->text().toUTF8() == "Cancel adding");
	click(*screen, "review-adopt-continue");
	CHECK(find_by_id<Wt::WPushButton>(*screen, "review-confirm-safe")->text().toUTF8() == "Back to the details");
	click(*screen, "review-confirm-action");

	CHECK(text_of(*screen, "review-summary").empty());
	CHECK(text_of(*screen, "count-orphans").empty());
	// The tile follows without a reload, and the unused page lists it.
	CHECK(text_of(*screen, "count-unused") == "1");
	const auto unused = admin::render_admin_screen(unused_page, ctx);
	REQUIRE(unused != nullptr);
	CHECK(section_html(*unused, "dashboard-unused").find("found.photo") != std::string::npos);
}

TEST_CASE("adopting an unlisted SVG says what the cleaner removed", "[review][svg]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// The review actions re-read the actor before they write.
	fixture.sign_in_as(auth::role::coach);
	{
		std::ofstream out{fixture.media_root / "img" / "drawing.svg", std::ios::binary};
		out << "<svg xmlns=\"http://www.w3.org/2000/svg\"><a href=\"https://example.org/\"><rect width=\"1\" "
		       "height=\"1\"/></a></svg>";
	}

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);

	click(*screen, "dashboard-unlisted-review-1");
	click(*screen, "review-adopt");
	type_into(*screen, "review-adopt-key-select", "Another key…");
	type_into(*screen, "review-adopt-key-other", "drawing");
	click(*screen, "review-adopt-continue");
	click(*screen, "review-confirm-action");

	CHECK(text_of(*screen, "review-summary").empty());
	// The confirmation is a toast; what the SVG lost is a note that stays.
	CHECK(test_support::toast_said() == "Added img/drawing.svg to the image list as \"drawing\".");
	CHECK(render(*screen).find("Removed from the SVG: a link.") != std::string::npos);
}

TEST_CASE("a refusal stays in the review popup", "[review]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// The review actions re-read the actor before they write.
	fixture.sign_in_as(auth::role::coach);
	fixture.write_media_file("img/stray.png");
	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);

	click(*screen, "dashboard-unlisted-review-1");
	// The bytes are no image, so it can only be deleted, and the popup says why.
	CHECK(find_by_id<Wt::WWidget>(*screen, "review-adopt") == nullptr);
	CHECK(text_of(*screen, "review-only-delete").find("not a JPEG, PNG, WebP or SVG") != std::string::npos);

	// Someone else deletes it first.
	std::filesystem::remove(fixture.media_root / "img" / "stray.png");
	click(*screen, "review-delete");
	click(*screen, "review-confirm-action");
	CHECK(text_of(*screen, "review-summary").find("no longer there") != std::string::npos);
	// Still listed until the popup closes; then it leaves.
	CHECK(text_of(*screen, "count-orphans") == "1");
	close_dialog_in_browser(*screen, "review-dialog");
	CHECK(text_of(*screen, "count-orphans").empty());
}

// F6: a file already gone when its popup opens is not one that "can only be
// deleted"; the popup says it is gone, offers nothing, and the row leaves on
// close.
TEST_CASE("a review opened on a file that is already gone says so, and only so", "[review]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// The review actions re-read the actor before they write.
	fixture.sign_in_as(auth::role::coach);
	fixture.write_media_file("img/stray.png");
	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);
	REQUIRE(text_of(*screen, "count-orphans") == "1");

	std::filesystem::remove(fixture.media_root / "img" / "stray.png");
	click(*screen, "dashboard-unlisted-review-1");

	CHECK(find_by_id<Wt::WWidget>(*screen, "review-only-delete") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "review-delete") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "review-adopt") == nullptr);
	const auto summary = text_of(*screen, "review-summary");
	CHECK(summary.find("no longer there") != std::string::npos);
	CHECK(summary.find("can only be deleted") == std::string::npos);
	CHECK(summary.find("Close this") != std::string::npos);

	close_dialog_in_browser(*screen, "review-dialog");
	CHECK(text_of(*screen, "count-orphans").empty());
}

TEST_CASE("without JavaScript a Review button is a sentence naming the file", "[review]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// The review actions re-read the actor before they write.
	fixture.sign_in_as(auth::role::coach);
	fixture.write_media_file("img/stray.png");
	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);

	const auto unlisted = section_html(*screen, "dashboard-unlisted");
	CHECK(unlisted.find(">Review</button>") == std::string::npos);
	CHECK(unlisted.find("Reviewing img/stray.png needs JavaScript") != std::string::npos);
}

TEST_CASE("adopting a file under a missing key takes that row off the missing list", "[review]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// The review actions re-read the actor before they write.
	fixture.sign_in_as(auth::role::coach);
	section_entry section;
	section.page_id   = fixture.add_page("wants-photo", true);
	section.ordinal   = 1;
	section.type      = "hero";
	section.asset_key = "found.photo";
	fixture.content.add_section(section);
	{
		png_builder builder;
		builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		builder.chunk("IDAT", "compressed image data");
		builder.chunk("IEND", "");
		std::ofstream out{fixture.media_root / "img" / "found.png", std::ios::binary};
		out << builder.bytes;
	}

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);
	REQUIRE(text_of(*screen, "count-unresolved") == "1");

	click(*screen, "dashboard-unlisted-review-1");
	click(*screen, "review-adopt");
	// The key the page is waiting for is in the select, labelled with where it is used.
	auto* const chooser = find_by_id<Wt::WComboBox>(*screen, "review-adopt-key-select");
	REQUIRE(chooser != nullptr);
	REQUIRE(chooser->count() == 3);
	CHECK(chooser->itemText(1).toUTF8().starts_with("found.photo — "));
	chooser->setCurrentIndex(1);
	click(*screen, "review-adopt-continue");
	click(*screen, "review-confirm-action");

	CHECK(text_of(*screen, "count-orphans").empty());
	CHECK(text_of(*screen, "count-unresolved").empty());
	const auto missing = admin::render_admin_screen(missing_page, ctx);
	REQUIRE(missing != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*missing, "dashboard-missing-empty") != nullptr);
	// Used now, so not unused either.
	CHECK(text_of(*screen, "count-unused").empty());
}

TEST_CASE("a refusal that resolves nothing keeps the row when the popup closes", "[review]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// The review actions re-read the actor before they write.
	fixture.sign_in_as(auth::role::coach);
	{
		std::ofstream out{fixture.media_root / "outside.png", std::ios::binary};
		out << "outside";
	}
	std::filesystem::create_symlink(fixture.media_root / "outside.png", fixture.media_root / "img" / "link.png");
	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);
	REQUIRE(text_of(*screen, "count-orphans") == "1");

	// Every action would be refused, so the popup opens onto the refusal
	// with none offered — not a "can only be deleted" above a Delete that
	// is refused too.
	click(*screen, "dashboard-unlisted-review-1");
	CHECK(find_by_id<Wt::WWidget>(*screen, "review-delete") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "review-only-delete") == nullptr);
	const auto summary = text_of(*screen, "review-summary");
	CHECK(summary.find("leads outside") != std::string::npos);
	CHECK(summary.find("Close this") == std::string::npos);
	close_dialog_in_browser(*screen, "review-dialog");
	CHECK(text_of(*screen, "count-orphans") == "1");
	CHECK(section_html(*screen, "dashboard-unlisted").find("img/link.png") != std::string::npos);
}

TEST_CASE("continuing without choosing a key refuses against the select", "[review]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	// The review actions re-read the actor before they write.
	fixture.sign_in_as(auth::role::coach);
	{
		png_builder builder;
		builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		builder.chunk("IDAT", "compressed image data");
		builder.chunk("IEND", "");
		std::ofstream out{fixture.media_root / "img" / "found.png", std::ios::binary};
		out << builder.bytes;
	}

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);

	click(*screen, "dashboard-unlisted-review-1");
	click(*screen, "review-adopt");
	click(*screen, "review-adopt-continue");

	CHECK_FALSE(find_by_id<ui::modal_dialog>(*screen, "review-confirmation")->is_open());
	CHECK(render(*screen).find("Choose a key, or pick Another key… and type one.") != std::string::npos);
	CHECK(text_of(*screen, "review-adopt-key-select-error") == "Choose a key.");
}

namespace
{
	// The first Review button whose id starts with `prefix`: the dashboard's
	// three lists share one serial, so a row's number depends on the others.
	std::string first_review(Wt::WWidget& root, const std::string& prefix)
	{
		for(int i = 1; i < 20; ++i)
		{
			if(find_by_id<Wt::WWidget>(root, prefix + std::to_string(i)) != nullptr)
			{
				return prefix + std::to_string(i);
			}
		}
		FAIL("no review button " << prefix);
		return {};
	}
} // namespace

TEST_CASE("a review action by a session demoted since the popup opened is refused and changes nothing", "[review]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	const auto     user = fixture.sign_in_as(auth::role::coach);
	{
		png_builder builder;
		builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		builder.chunk("IDAT", "compressed image data");
		builder.chunk("IEND", "");
		std::ofstream out{fixture.media_root / "img" / "found.png", std::ios::binary};
		out << builder.bytes;
	}
	fixture.write_media_file("img/unused.png");
	media::manifest_document document;
	asset_entry              unused;
	unused.key  = "nobody.uses";
	unused.path = "img/unused.png";
	document.assets.push_back(unused);
	REQUIRE(fixture.seed_manifest(document).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto                         ctx = fixture.context();
	std::unique_ptr<Wt::WWidget> screen;

	std::string verb;
	SECTION("deleting an unlisted file")
	{
		verb   = "deleted";
		screen = admin::render_admin_screen(unlisted_page, ctx);
		REQUIRE(screen != nullptr);
		click(*screen, first_review(*screen, "dashboard-unlisted-review-"));
		click(*screen, "review-delete");
	}
	SECTION("adding an unlisted file to the image list")
	{
		verb   = "added";
		screen = admin::render_admin_screen(unlisted_page, ctx);
		REQUIRE(screen != nullptr);
		click(*screen, first_review(*screen, "dashboard-unlisted-review-"));
		click(*screen, "review-adopt");
		type_into(*screen, "review-adopt-key-select", "Another key…");
		type_into(*screen, "review-adopt-key-other", "found.photo");
		click(*screen, "review-adopt-continue");
	}
	SECTION("removing an unused image")
	{
		verb   = "removed";
		screen = admin::render_admin_screen(unused_page, ctx);
		REQUIRE(screen != nullptr);
		click(*screen, first_review(*screen, "dashboard-unused-review-"));
		click(*screen, "review-remove");
	}

	fixture.demote(user, auth::role::mentor);
	click(*screen, "review-confirm-action");

	CHECK(text_of(*screen, "review-summary").starts_with("Nothing was " + verb + ": you are no longer permitted"));
	// No action left to press: each would be refused the same way.
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*screen, "review-confirmation")->is_open());
	CHECK(find_by_id<Wt::WWidget>(*screen, "review-delete") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "review-adopt") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*screen, "review-remove") == nullptr);
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "found.png"));
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "unused.png"));
	CHECK(fixture.manifest.load().on_disk_text == before);
}

TEST_CASE("the unused review names the image's key and file and where it is used, never words of its own",
          "[review][alt_per_use]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	fixture.write_media_file("img/unused.png");
	media::manifest_document document;
	asset_entry              unused;
	unused.key  = "nobody.uses";
	unused.path = "img/unused.png";
	document.assets.push_back(unused);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unused_page, ctx);
	REQUIRE(screen != nullptr);

	SECTION("nothing uses it")
	{
		click(*screen, first_review(*screen, "dashboard-unused-review-"));
		const auto html = render(*find_by_id<ui::modal_dialog>(*screen, "review-dialog"));
		CHECK(html.find(">Used in<") != std::string::npos);
		CHECK(render(*find_by_id<Wt::WWidget>(*screen, "review-used-in")).find(">Nowhere<") != std::string::npos);
		CHECK(html.find(">img/unused.png<") != std::string::npos);
		CHECK(html.find("Old words of the image itself") == std::string::npos);
		CHECK(html.find(">Alt text<") == std::string::npos);
	}

	SECTION("used since the list was drawn: each place with its own words")
	{
		auto now = fixture.manifest.load();
		for(const auto& [album, words]:
		    {std::pair{std::string{"2025"}, media::place_words{.alt_text = "Our team at the "
		                                                                   "regional"}},
		     std::pair{std::string{"2024"}, media::place_words{.decorative = true}}})
		{
			media_item_entry item;
			item.asset_key = "nobody.uses";
			item.album     = album;
			item.year      = 2025;
			item.ordinal   = 1;
			item.words     = words;
			now.document.media_items.push_back(item);
		}
		alumni_entry grad;
		grad.name      = "A Graduate";
		grad.grad_year = 2020;
		grad.asset_key = "nobody.uses";
		now.document.alumni.push_back(grad);
		REQUIRE(fixture.manifest.save(now.document, now.on_disk_text).ok);

		click(*screen, first_review(*screen, "dashboard-unused-review-"));
		const auto used = render(*find_by_id<Wt::WWidget>(*screen, "review-used-in"));
		CHECK(used.find("Album 2025 (not on any page): Our team at the regional") != std::string::npos);
		CHECK(used.find("Album 2024 (not on any page): Decorative") != std::string::npos);
		CHECK(used.find("Alumni photo: No description") != std::string::npos);
	}
}

// ── The Inbox tab (sub-project 11, §2) ───────────────────────────────────────

namespace
{
	long long add_inbox_message(contact_db& store, const std::string& name, bool handled)
	{
		contact_submission_entry entry;
		entry.name        = name;
		entry.email       = "sender@example.com";
		entry.subject     = "Subject for " + name;
		entry.body        = "Body for " + name;
		entry.received_at = Wt::WDateTime{Wt::WDate{2026, 5, 1}, Wt::WTime{12, 0}};
		entry.source_ip   = "203.0.113.7";
		const auto id     = store.record(entry);
		if(handled)
		{
			REQUIRE(store.set_handled(id, true));
		}
		return id;
	}

	// The <tr> holding `needle`, or empty. Scopes an assertion to one row,
	// so a "New" tag on a neighbouring row cannot satisfy it.
	std::string row_containing(const std::string& html, const std::string& needle)
	{
		const auto at = html.find(needle);
		if(at == std::string::npos)
		{
			return {};
		}
		const auto start = html.rfind("<tr", at);
		const auto end   = html.find("</tr>", at);
		if(start == std::string::npos || end == std::string::npos)
		{
			return {};
		}
		return html.substr(start, end - start);
	}

	std::size_t occurrences(const std::string& haystack, const std::string& needle)
	{
		std::size_t count = 0;
		for(auto at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + needle.size()))
		{
			++count;
		}
		return count;
	}
} // namespace

TEST_CASE("the Inbox tab label counts unhandled messages", "[inbox]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"inbox-tab-label"};
	fixture.sign_in_as(auth::role::admin);
	const auto first  = add_inbox_message(fixture.contact_store, "First", false);
	const auto second = add_inbox_message(fixture.contact_store, "Second", false);
	add_inbox_message(fixture.contact_store, "Already done", true);

	{
		auto       ctx    = fixture.context();
		const auto screen = admin::render_admin_screen("/admin/pages", ctx);
		REQUIRE(screen != nullptr);
		const auto html = render(*screen);
		// On every admin screen, not only the inbox's own: the tab is the
		// same nav everywhere.
		// "Inbox" and a badge with the count, and the word saying what it
		// counts for a screen reader only: the tab is named "Inbox 2
		// unhandled".
		CHECK(html.find(">Inbox</span>") != std::string::npos);
		CHECK(html.find("class=\"admin-nav-count\">2<") != std::string::npos);
		CHECK(html.find("class=\"visually-hidden\"> unhandled<") != std::string::npos);
		// The hover fix's reserved width is the label's own text.
		CHECK(html.find("data-label=\"Inbox\"") != std::string::npos);
		CHECK(html.find("data-label=\"Pages\"") != std::string::npos);
	}

	REQUIRE(fixture.contact_store.set_handled(first, true));
	REQUIRE(fixture.contact_store.set_handled(second, true));

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen("/admin/pages", ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(html.find(">Inbox</span>") != std::string::npos);
	CHECK(html.find("admin-nav-count") == std::string::npos);
	CHECK(html.find(" unhandled<") == std::string::npos);
	CHECK(html.find("data-label=\"Inbox\"") != std::string::npos);
}

TEST_CASE("the Inbox list shows only unhandled messages by default, with a New tag on ones the viewer hasn't read",
          "[inbox]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"inbox-default-view"};
	const auto     viewer = fixture.sign_in_as(auth::role::admin);
	add_inbox_message(fixture.contact_store, "Unread Sender", false);
	const auto read_id = add_inbox_message(fixture.contact_store, "Read Sender", false);
	add_inbox_message(fixture.contact_store, "Handled Sender", true);
	fixture.contact_store.mark_read(read_id, viewer);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen("/admin/inbox", ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);

	CHECK(html.find("Unread Sender") != std::string::npos);
	CHECK(html.find("Read Sender") != std::string::npos);
	CHECK(html.find("Handled Sender") == std::string::npos);

	// Exactly one New, and on the unread row.
	CHECK(occurrences(html, ">New<") == 1);
	CHECK(row_containing(html, "Subject for Unread Sender").find(">New<") != std::string::npos);
	CHECK(row_containing(html, "Subject for Read Sender").find(">New<") == std::string::npos);
	CHECK(row_containing(html, "Subject for Unread Sender").find(">Unhandled<") != std::string::npos);

	CHECK(html.find("Show handled messages too") != std::string::npos);
	CHECK(html.find("Show only unhandled messages") == std::string::npos);
}

TEST_CASE("/admin/inbox/all lists handled ones too, and links back", "[inbox]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"inbox-all-view"};
	fixture.sign_in_as(auth::role::admin);
	add_inbox_message(fixture.contact_store, "Waiting Sender", false);
	add_inbox_message(fixture.contact_store, "Handled Sender", true);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen("/admin/inbox/all", ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);

	CHECK(html.find("Waiting Sender") != std::string::npos);
	CHECK(row_containing(html, "Subject for Handled Sender").find(">Handled<") != std::string::npos);
	CHECK(row_containing(html, "Subject for Waiting Sender").find(">Unhandled<") != std::string::npos);
	// A handled message is new to nobody, read or not — nobody here has
	// opened either of them.
	CHECK(row_containing(html, "Subject for Waiting Sender").find(">New<") != std::string::npos);
	CHECK(row_containing(html, "Subject for Handled Sender").find(">New<") == std::string::npos);
	CHECK(html.find("Show only unhandled messages") != std::string::npos);
	CHECK(html.find("Show handled messages too") == std::string::npos);
	// Still the Inbox tab, marked current.
	CHECK(html.find("aria-current=\"page\"") != std::string::npos);

	// Exactly "all": nothing under it, and it never reaches the id parse.
	CHECK(admin::render_admin_screen("/admin/inbox/all/", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/inbox/allx", ctx) == nullptr);
}

TEST_CASE("the empty list says There are no unhandled messages.", "[inbox]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"inbox-empty-view"};
	fixture.sign_in_as(auth::role::admin);
	add_inbox_message(fixture.contact_store, "Handled Sender", true);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen("/admin/inbox", ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);

	CHECK(html.find("There are no unhandled messages.") != std::string::npos);
	CHECK(html.find("Show handled messages too") != std::string::npos);
	CHECK(html.find("Handled Sender") == std::string::npos);
	CHECK(html.find("<table") == std::string::npos);
}

TEST_CASE("the detail page says Unhandled / Handled, and toggles with Mark as handled / Mark as unhandled",
          "[inbox]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"inbox-detail-wording"};
	fixture.sign_in_as(auth::role::admin);
	const auto id = add_inbox_message(fixture.contact_store, "Someone", false);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen("/admin/inbox/" + std::to_string(id), ctx);
	REQUIRE(screen != nullptr);

	CHECK(text_of(*screen, "inbox-status") == "Unhandled");
	auto* button = find_by_id<Wt::WPushButton>(*screen, "inbox-mark-handled");
	REQUIRE(button != nullptr);
	CHECK(button->text().toUTF8() == "Mark as handled");
	CHECK(render(*screen).find("class=\"admin-nav-count\">1<") != std::string::npos);

	click(*screen, "inbox-mark-handled");
	CHECK(fixture.contact_store.find(id).value().handled);
	CHECK(text_of(*screen, "inbox-status") == "Handled");
	button = find_by_id<Wt::WPushButton>(*screen, "inbox-mark-handled");
	REQUIRE(button != nullptr);
	CHECK(button->text().toUTF8() == "Mark as unhandled");
	CHECK((render(*screen) + test_support::toast_said()).find("Marked as handled.") != std::string::npos);
	// The tab follows the press, not only the next navigation.
	CHECK(render(*screen).find(">Inbox</span>") != std::string::npos);
	CHECK(render(*screen).find("admin-nav-count") == std::string::npos);

	click(*screen, "inbox-mark-handled");
	CHECK_FALSE(fixture.contact_store.find(id).value().handled);
	CHECK(text_of(*screen, "inbox-status") == "Unhandled");
	CHECK((render(*screen) + test_support::toast_said()).find("Marked as unhandled.") != std::string::npos);
	CHECK(render(*screen).find("class=\"admin-nav-count\">1<") != std::string::npos);
	CHECK(render(*screen).find("Needs a reply") == std::string::npos);
}

TEST_CASE("opening a message marks it read for the viewer and calls refresh_notifications once", "[inbox]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"inbox-read-on-open"};
	const auto     viewer = fixture.sign_in_as(auth::role::admin);
	const auto     other =
	  fixture.users.create_user("other-coach", "Other Coach", auth::role::coach, auth::actor::system());
	REQUIRE(other.has_value());
	const auto id = add_inbox_message(fixture.contact_store, "Someone", false);
	REQUIRE(fixture.contact_store.new_count_for(viewer) == 1);

	// What the badge would see if it refreshed at the moment it was asked to.
	bool read_when_asked            = false;
	fixture.on_notification_refresh = [&] { read_when_asked = fixture.contact_store.is_read_by(id, viewer); };

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen("/admin/inbox/" + std::to_string(id), ctx);
	REQUIRE(screen != nullptr);

	CHECK(fixture.contact_store.is_read_by(id, viewer));
	CHECK(fixture.contact_store.new_count_for(viewer) == 0);
	// Only for the viewer.
	CHECK_FALSE(fixture.contact_store.is_read_by(id, other->user_id));
	CHECK(fixture.contact_store.new_count_for(other->user_id) == 1);

	CHECK(fixture.notification_refreshes == 1);
	CHECK(read_when_asked);

	// The list does neither.
	const auto list = admin::render_admin_screen("/admin/inbox", ctx);
	REQUIRE(list != nullptr);
	CHECK(fixture.notification_refreshes == 1);
}

// ── At a glance (sub-project 11, §4) ─────────────────────────────────────────

namespace
{
	// A PNG the upload rules accept, written where an unlisted file sits.
	void write_adoptable_png(const std::filesystem::path& where)
	{
		png_builder builder;
		builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		builder.chunk("IDAT", "compressed image data");
		builder.chunk("IEND", "");
		std::ofstream out{where, std::ios::binary};
		out << builder.bytes;
	}

	// The live region's text (add_live_region gives it only its class).
	std::string glance_live_text(Wt::WWidget& widget)
	{
		// A confirmation is a toast: what the page's toasts last said.
		(void)widget;
		return test_support::toast_said();
	}

	bool has_id(Wt::WWidget& root, const std::string& id)
	{
		return find_by_id<Wt::WWidget>(root, id) != nullptr;
	}
} // namespace

TEST_CASE("At a glance has no Pages, Robots, Sponsors, Events or contact rows", "[glance]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.add_page("frc", true);
	robot_entry robot;
	robot.year  = 2020;
	robot.name  = "Tim";
	robot.slug  = "tim-2020";
	robot.specs = "NEEDS-INPUT: robot specifications are not published";
	fixture.content.add_robot(robot);
	sponsor_entry sponsor;
	sponsor.name = "Example Foundation";
	sponsor.tier = "Foundations";
	fixture.content.add_sponsor(sponsor);
	add_inbox_message(fixture.contact_store, "Waiting", false);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);
	REQUIRE(screen != nullptr);

	for(const auto* id: {"count-pages", "count-robots", "count-sponsors", "count-events"})
	{
		CHECK_FALSE(has_id(*screen, id));
	}
	// The unhandled message IS work, and has its tile, leading to the inbox.
	CHECK(text_of(*screen, "count-unhandled") == "1");
	auto* const inbox = find_by_id<Wt::WAnchor>(*screen, "tile-unhandled");
	REQUIRE(inbox != nullptr);
	CHECK(inbox->link().url().ends_with("admin/inbox"));
	const auto glance = section_html(*screen, "dashboard-glance");
	REQUIRE_FALSE(glance.empty());
	CHECK(glance.find(">Pages<") == std::string::npos);
	CHECK(glance.find(">Robots<") == std::string::npos);
	CHECK(glance.find(">Sponsors<") == std::string::npos);
	CHECK(glance.find(">Events<") == std::string::npos);
	CHECK(render(*screen).find("Contact messages needing a reply") == std::string::npos);
	// The marker is what keeps the table here at all.
	CHECK(text_of(*screen, "count-needs-input") == "1");
}

TEST_CASE("a row appears only when its count is above zero, keeping its id", "[glance]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	robot_entry    robot;
	robot.year           = 2020;
	robot.name           = "Tim";
	robot.slug           = "tim-2020";
	robot.hero_asset_key = "robot.tim-2020.hero";
	fixture.content.add_robot(robot);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);
	REQUIRE(screen != nullptr);

	const auto glance = section_html(*screen, "dashboard-glance");
	CHECK(text_of(*screen, "count-unresolved") == "1");
	CHECK(glance.find("Missing images") != std::string::npos);
	for(const auto* id: {"count-orphans", "count-unused", "count-needs-input", "count-unhandled", "count-problems"})
	{
		CHECK_FALSE(has_id(*screen, id));
	}
	CHECK(glance.find("Unused images") == std::string::npos);
	CHECK(glance.find("Needs input") == std::string::npos);
	CHECK(count_of(glance, "class=\"admin-tile-count\"") == 1);
	CHECK_FALSE(has_id(*screen, "dashboard-glance-empty"));
}

TEST_CASE("the tiles are links under Needs attention, each with its count, label, help and action", "[glance]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.write_media_file("img/stray.png");

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);
	REQUIRE(screen != nullptr);

	const auto glance = section_html(*screen, "dashboard-glance");
	CHECK(glance.find(">Needs attention</h2>") != std::string::npos);
	CHECK(glance.find("<table") == std::string::npos);
	CHECK(text_of(*screen, "count-orphans") == "1");
	auto* const tile = find_by_id<Wt::WAnchor>(*screen, "tile-unlisted");
	REQUIRE(tile != nullptr);
	// A page link, so it carries no session id and opens in a new tab.
	CHECK(tile->link().type() == Wt::LinkType::Url);
	CHECK(tile->link().url().ends_with("admin/worklists/unlisted"));
	const auto tile_html = render(*tile);
	CHECK(tile_html.find(">Unlisted files<") != std::string::npos);
	CHECK(tile_html.find(">On the server but named by nothing<") != std::string::npos);
	CHECK(tile_html.find(">Review them<") != std::string::npos);
	// The overview is not any tile's page.
	CHECK(tile_html.find("aria-current") == std::string::npos);

	// On the list's own page its tile is marked as the current one.
	const auto page = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(page != nullptr);
	auto* const current = find_by_id<Wt::WAnchor>(*page, "tile-unlisted");
	REQUIRE(current != nullptr);
	CHECK(current->attributeValue("aria-current") == "page");
}

TEST_CASE("all zero shows Nothing needs attention right now. and no tiles", "[glance]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.add_page("frc", true);
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);
	REQUIRE(screen != nullptr);

	CHECK(text_of(*screen, "dashboard-glance-empty") == "Nothing needs attention right now.");
	const auto glance = section_html(*screen, "dashboard-glance");
	CHECK(glance.find("admin-tile") == std::string::npos);
	// Each worklist page still renders, saying the same above its own empty
	// list.
	for(const auto& [page, empty]:
	    {std::pair{missing_page, "dashboard-missing-empty"}, std::pair{unlisted_page, "dashboard-unlisted-empty"},
	     std::pair{unused_page, "dashboard-unused-empty"}})
	{
		const auto list = admin::render_admin_screen(page, ctx);
		REQUIRE(list != nullptr);
		CHECK(text_of(*list, "dashboard-glance-empty") == "Nothing needs attention right now.");
		CHECK(has_id(*list, empty));
	}
}

TEST_CASE("an unreadable image list shows The image list can't be read, never the empty sentence", "[glance]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	{
		std::ofstream out{fixture.media_root / "manifest.json", std::ios::binary};
		out << "{ this is not json";
	}

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);
	REQUIRE(screen != nullptr);

	CHECK_FALSE(has_id(*screen, "dashboard-glance-empty"));
	const auto  glance = section_html(*screen, "dashboard-glance");
	auto* const link   = find_by_id<Wt::WAnchor>(*screen, "glance-images-unreadable");
	REQUIRE(link != nullptr);
	CHECK(link->link().url().ends_with("admin/worklists/problems"));
	CHECK(render(*link).find("The image list can't be read") != std::string::npos);
	CHECK(count_of(glance, "class=\"admin-tile-count\"") == 1);
}

TEST_CASE("resolving the last item from a review removes its row, and the empty sentence appears",
          "[glance][review]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	fixture.write_media_file("img/stray.png");

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);
	REQUIRE(text_of(*screen, "count-orphans") == "1");
	REQUIRE_FALSE(has_id(*screen, "dashboard-glance-empty"));

	click(*screen, "dashboard-unlisted-review-1");
	click(*screen, "review-delete");
	click(*screen, "review-confirm-action");

	CHECK_FALSE(has_id(*screen, "count-orphans"));
	CHECK(text_of(*screen, "dashboard-glance-empty") == "Nothing needs attention right now.");
	CHECK(section_html(*screen, "dashboard-glance").find("admin-tile") == std::string::npos);
	// Said politely after what the review did, never as an alert.
	CHECK(text_of(*screen, "review-summary").empty());
	const auto said = glance_live_text(*screen);
	CHECK(said.starts_with("Deleted"));
	CHECK(said.ends_with(" Nothing needs attention right now."));
}

TEST_CASE("an adopt that creates the first unused image brings the table back with Unused images",
          "[glance][review]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture;
	fixture.sign_in_as(auth::role::coach);
	write_adoptable_png(fixture.media_root / "img" / "found.png");

	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen(unlisted_page, ctx);
	REQUIRE(screen != nullptr);
	REQUIRE(text_of(*screen, "count-orphans") == "1");
	REQUIRE_FALSE(has_id(*screen, "count-unused"));

	// Taking the only unlisted row off its list leaves nothing for a moment;
	// the adoption's unused image must bring the table straight back.
	click(*screen, "dashboard-unlisted-review-1");
	click(*screen, "review-adopt");
	type_into(*screen, "review-adopt-key-select", "Another key…");
	type_into(*screen, "review-adopt-key-other", "found.photo");
	click(*screen, "review-adopt-continue");
	click(*screen, "review-confirm-action");

	CHECK_FALSE(has_id(*screen, "count-orphans"));
	CHECK(text_of(*screen, "count-unused") == "1");
	CHECK_FALSE(has_id(*screen, "dashboard-glance-empty"));
	const auto glance = section_html(*screen, "dashboard-glance");
	CHECK(glance.find("Unused images") != std::string::npos);
	CHECK(glance.find("admin-tiles") != std::string::npos);
}

// ── The admin bar: six tabs and a Content row (navigation spec) ────────────

namespace
{
	// The labels of one row of the admin bar, in order: the tabs inside the
	// element whose id is `row_id`, up to that row's </ul>. Empty when the
	// row is not drawn.
	std::vector<std::string> bar_row(const std::string& html, const std::string& row_id)
	{
		std::vector<std::string> labels;
		const auto               start = html.find("id=\"" + row_id + "\"");
		if(start == std::string::npos)
		{
			return labels;
		}
		const auto        end    = html.find("</ul>", start);
		const std::string marker = "class=\"admin-tab-label\"";
		for(auto at = html.find(marker, start); at != std::string::npos && at < end;
		    at      = html.find(marker, at + marker.size()))
		{
			const auto open  = html.find('>', at) + 1;
			const auto close = html.find('<', open);
			labels.push_back(html.substr(open, close - open));
		}
		return labels;
	}

	// The opening tag of the anchor whose id is `id`, or "" when absent.
	std::string anchor_tag(const std::string& html, const std::string& id)
	{
		const auto at = html.find("id=\"" + id + "\"");
		if(at == std::string::npos)
		{
			return {};
		}
		const auto open = html.rfind("<a", at);
		return html.substr(open, html.find('>', at) - open + 1);
	}

	const std::vector<std::string> content_row{"Pages",  "Robots", "Sponsors", "Events",
	                                           "Photos", "Media",  "People",   "Documents"};
} // namespace

TEST_CASE("the top row is Overview, Content, Accounts, Terminals, History, Inbox for an admin", "[admin_bar]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"admin-bar-top"};
	fixture.sign_in_as(auth::role::admin, "boss", "The Boss");
	auto ctx = fixture.context();

	const auto screen = admin::render_admin_screen("/admin", ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(bar_row(html, "admin-nav-top") ==
	      std::vector<std::string>{"Overview", "Content", "Accounts", "Terminals", "History", "Inbox"});
	// Outside Content, no second row at all.
	CHECK(html.find("id=\"admin-nav-content\"") == std::string::npos);
	// The top row scrolls inside its own region, named "Site admin".
	CHECK(html.find("aria-labelledby=\"admin-nav-top-name\"") != std::string::npos);
	CHECK(html.find("id=\"admin-nav-top-name\"") != std::string::npos);
	CHECK(html.find(">Site admin<") != std::string::npos);
	// Content leads to Pages, as a page link that moves the session in place.
	const auto content = anchor_tag(html, "admin-tab-content");
	CHECK(content.find("href=\"admin/pages\"") != std::string::npos);
	CHECK(content.find("data-in-session=\"/admin/pages\"") != std::string::npos);
	CHECK(content.find("aria-current") == std::string::npos);
}

TEST_CASE("on /admin/robots the Content tab is current and the second row shows Robots current", "[admin_bar]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"admin-bar-robots"};
	fixture.sign_in_as(auth::role::admin, "boss", "The Boss");
	auto ctx = fixture.context();

	const auto screen = admin::render_admin_screen("/admin/robots", ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(bar_row(html, "admin-nav-content") == content_row);
	// The second row scrolls in its own region, named by the Content tab.
	CHECK(html.find("aria-labelledby=\"admin-tab-content\"") != std::string::npos);
	// Content is the current section; Robots the current page.
	const auto content = anchor_tag(html, "admin-tab-content");
	CHECK(content.find("aria-current=\"true\"") != std::string::npos);
	CHECK(content.find("is-active") != std::string::npos);
	const auto robots = anchor_tag(html, "admin-tab-robots");
	CHECK(robots.find("aria-current=\"page\"") != std::string::npos);
	CHECK(robots.find("is-active") != std::string::npos);
	CHECK(robots.find("data-in-session=\"/admin/robots\"") != std::string::npos);
	CHECK(anchor_tag(html, "admin-tab-pages").find("aria-current") == std::string::npos);
	CHECK(anchor_tag(html, "admin-tab-overview").find("aria-current") == std::string::npos);
}

TEST_CASE("on a robot's editor Content and Robots are current", "[admin_bar]")
{
	// The spec names "each item's editor, its previews": a preview
	// (/admin/robots/<id>/preview) is the public renderer's own page and
	// carries no admin bar at all, so the editor is where this is asked.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"admin-bar-robot-editor"};
	fixture.sign_in_as(auth::role::admin, "boss", "The Boss");
	robot_entry robot;
	robot.year          = 2020;
	robot.name          = "Tim";
	robot.slug          = "tim-2020";
	const auto robot_id = fixture.content.add_robot(robot);
	auto       ctx      = fixture.context();

	const auto screen = admin::render_admin_screen("/admin/robots/" + std::to_string(robot_id), ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(anchor_tag(html, "admin-tab-content").find("aria-current=\"true\"") != std::string::npos);
	CHECK(anchor_tag(html, "admin-tab-robots").find("aria-current=\"page\"") != std::string::npos);

	const auto preview = admin::render_admin_screen("/admin/robots/" + std::to_string(robot_id) + "/preview", ctx);
	REQUIRE(preview != nullptr);
	CHECK(render(*preview).find("Admin sections") == std::string::npos);
}

TEST_CASE("on /admin/media/people People is current", "[admin_bar]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"admin-bar-people"};
	fixture.sign_in_as(auth::role::coach, "coach", "Coach");
	auto ctx = fixture.context();

	const auto screen = admin::render_admin_screen("/admin/media/people", ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(bar_row(html, "admin-nav-content") == content_row);
	CHECK(anchor_tag(html, "admin-tab-content").find("aria-current=\"true\"") != std::string::npos);
	CHECK(anchor_tag(html, "admin-tab-people").find("aria-current=\"page\"") != std::string::npos);
	CHECK(anchor_tag(html, "admin-tab-media").find("aria-current") == std::string::npos);

	// The Media sub-screen keeps Media current.
	const auto tasks = admin::render_admin_screen("/admin/media/tasks", ctx);
	REQUIRE(tasks != nullptr);
	const auto tasks_html = render(*tasks);
	CHECK(anchor_tag(tasks_html, "admin-tab-media").find("aria-current=\"page\"") != std::string::npos);
	CHECK(anchor_tag(tasks_html, "admin-tab-content").find("aria-current=\"true\"") != std::string::npos);
}

TEST_CASE("an uploader's top row is Content alone, and Content links to /admin/photos", "[admin_bar]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"admin-bar-uploader"};
	fixture.sign_in_as(auth::role::student, "uploader", "Uploader");
	fixture.session.capabilities = auth::to_set(auth::capability::upload_photos);
	auto ctx                     = fixture.context();

	CHECK(admin::content_landing(admin::admin_access::uploader) == std::optional<std::string_view>{"/admin/photos"});

	const auto screen = admin::render_admin_screen("/admin/photos", ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(bar_row(html, "admin-nav-top") == std::vector<std::string>{"Content"});
	CHECK(bar_row(html, "admin-nav-content") == std::vector<std::string>{"Photos"});
	const auto content = anchor_tag(html, "admin-tab-content");
	CHECK(content.find("href=\"admin/photos\"") != std::string::npos);
	CHECK(content.find("data-in-session=\"/admin/photos\"") != std::string::npos);
	CHECK(anchor_tag(html, "admin-tab-photos").find("aria-current=\"page\"") != std::string::npos);
}

TEST_CASE("a drafter's Content links to /admin/pages and its row has no Media or People", "[admin_bar]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"admin-bar-drafter"};
	fixture.sign_in_as(auth::role::student, "drafter", "Drafter");
	fixture.session.capabilities =
	  auth::to_set(auth::capability::draft_content) | auth::to_set(auth::capability::upload_photos);
	auto ctx = fixture.context();

	CHECK(admin::content_landing(admin::admin_access::drafter) == std::optional<std::string_view>{"/admin/pages"});
	CHECK(admin::content_landing(admin::admin_access::full) == std::optional<std::string_view>{"/admin/pages"});
	CHECK_FALSE(admin::content_landing(admin::admin_access::none).has_value());

	const auto overview = admin::render_admin_screen("/admin", ctx);
	REQUIRE(overview != nullptr);
	const auto overview_html = render(*overview);
	CHECK(bar_row(overview_html, "admin-nav-top") == std::vector<std::string>{"Overview", "Content"});
	CHECK(anchor_tag(overview_html, "admin-tab-content").find("href=\"admin/pages\"") != std::string::npos);

	const auto screen = admin::render_admin_screen("/admin/events", ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(bar_row(html, "admin-nav-top") == std::vector<std::string>{"Overview", "Content"});
	CHECK(bar_row(html, "admin-nav-content") ==
	      std::vector<std::string>{"Pages", "Robots", "Sponsors", "Events", "Photos"});
	CHECK(html.find("id=\"admin-tab-media\"") == std::string::npos);
	CHECK(html.find("id=\"admin-tab-people\"") == std::string::npos);
}

TEST_CASE("on /admin/accounts there is no second row", "[admin_bar]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"admin-bar-accounts"};
	fixture.sign_in_as(auth::role::admin, "boss", "The Boss");
	auto ctx = fixture.context();

	const auto screen = admin::render_accounts_screen(std::string{paths::accounts_path}, ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(html.find("id=\"admin-nav-content\"") == std::string::npos);
	CHECK(html.find("id=\"admin-tab-pages\"") == std::string::npos);
	CHECK(anchor_tag(html, "admin-tab-accounts").find("aria-current=\"page\"") != std::string::npos);
	CHECK(anchor_tag(html, "admin-tab-content").find("aria-current") == std::string::npos);
}

TEST_CASE("on /attendance/terminals there is no second row and Terminals is the current page", "[admin_bar]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"admin-bar-terminals"};
	fixture.sign_in_as(auth::role::admin, "boss", "The Boss");
	attendance::attendance_db store{fixture.db_path.string()};
	auto                      ctx = fixture.context();
	ctx.attendance                = &store;

	const auto screen = admin::render_terminals_screen(ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(bar_row(html, "admin-nav-top") ==
	      std::vector<std::string>{"Overview", "Content", "Accounts", "Terminals", "History", "Inbox"});
	CHECK(html.find("id=\"admin-nav-content\"") == std::string::npos);
	CHECK(html.find("id=\"admin-tab-pages\"") == std::string::npos);
	CHECK(anchor_tag(html, "admin-tab-terminals").find("aria-current=\"page\"") != std::string::npos);
	CHECK(anchor_tag(html, "admin-tab-content").find("aria-current") == std::string::npos);
	CHECK(anchor_tag(html, "admin-tab-overview").find("aria-current") == std::string::npos);
}

TEST_CASE("the Inbox tab keeps its badge and its accessible name", "[admin_bar]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	editor_fixture fixture{"admin-bar-inbox"};
	fixture.sign_in_as(auth::role::admin, "boss", "The Boss");
	add_inbox_message(fixture.contact_store, "One", false);
	add_inbox_message(fixture.contact_store, "Two", false);
	auto ctx = fixture.context();

	for(const auto* path: {"/admin", "/admin/robots"})
	{
		INFO(path);
		const auto screen = admin::render_admin_screen(path, ctx);
		REQUIRE(screen != nullptr);
		const auto html = render(*screen);
		// In the top row, last, set apart, and named "Inbox 2 unhandled".
		const auto top = bar_row(html, "admin-nav-top");
		REQUIRE_FALSE(top.empty());
		CHECK(top.back() == "Inbox");
		const auto at = html.find("id=\"admin-tab-inbox\"");
		REQUIRE(at != std::string::npos);
		const auto li = html.rfind("<li", at);
		CHECK(html.substr(li, at - li).find("admin-nav-inbox") != std::string::npos);
		const auto tab = html.substr(at, html.find("</a>", at) - at);
		CHECK(tab.find(">Inbox</span>") != std::string::npos);
		CHECK(tab.find("class=\"admin-nav-count\">2<") != std::string::npos);
		CHECK(tab.find("class=\"visually-hidden\"> unhandled<") != std::string::npos);
	}
}
