#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <unistd.h>

#include <filesystem>
#include <set>
#include <sstream>
#include <string>

#include "admin/admin_routes.hpp"
#include "admin/admin_shell.hpp"
#include "content/page.hpp"
#include "pages/content_page.hpp"

namespace
{
	// Widgets need an application context to construct; without one the
	// process segfaults rather than failing a check. Same pattern as
	// tests/test_staff_section.cpp.
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// A real render_context, which means the five databases it holds
	// references to.
	//
	// This is a lot of scaffolding for a function that currently reads none of
	// it, and the temptation is to skip it and let the browser check cover
	// render_admin_screen instead. That was the state this test file shipped
	// in first, and it meant the one function deciding which /admin/* paths
	// answer and which become the site's 404 had no test at all: turning its
	// default arm into "render a dashboard" left ctest entirely green.
	// Tasks 10-13 need this fixture anyway.
	struct context_fixture
	{
		std::filesystem::path  db_path;
		content_db             content;
		media_db               media;
		contact_db             contact_store;
		auth::user_db          users;
		admin::revision_db     revisions;
		contact::rate_limiter  contact_limiter{10};
		contact::rate_limiter  login_ip_limiter{100};
		contact::rate_limiter  login_username_limiter{10};
		auth::session_data     session;

		// One file for all five, exactly as the running application does it:
		// separate files would not exercise the migrator's shared baseline.
		explicit context_fixture(const std::string& stem):
		  db_path{std::filesystem::temp_directory_path()
		          / (stem + "-" + std::to_string(::getpid()) + ".sqlite3")},
		  content{db_path.string()},
		  media{db_path.string()},
		  contact_store{db_path.string()},
		  users{db_path.string()},
		  revisions{db_path.string()}
		{
		}

		~context_fixture()
		{
			std::error_code ec;
			std::filesystem::remove(db_path, ec);
		}

		context_fixture(const context_fixture&)            = delete;
		context_fixture& operator=(const context_fixture&) = delete;

		render_context make()
		{
			return render_context{content,
			                      media,
			                      contact_store,
			                      contact_limiter,
			                      users,
			                      session,
			                      revisions,
			                      login_ip_limiter,
			                      login_username_limiter,
			                      "127.0.0.1",
			                      [](const std::string&) {},
			                      [] {}};
		}
	};
} // namespace

TEST_CASE("every admin screen has a distinct path under the admin prefix")
{
	std::set<std::string> paths;
	for(const auto& screen: admin::admin_screens)
	{
		INFO("screen: " << screen.label);
		CHECK_FALSE(screen.label.empty());
		CHECK(screen.path.starts_with(paths::admin_path));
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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auto       shell = std::make_unique<admin::admin_shell>(admin::screen::pages, "Pages");
	const auto html  = render(*shell);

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
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auto       shell = std::make_unique<admin::admin_shell>(admin::screen::events, "Events");
	const auto html  = render(*shell);

	// Colour alone must never carry meaning. aria-current is what tells a
	// non-visual user which screen they are on.
	CHECK(html.find("aria-current=\"page\"") != std::string::npos);
}

TEST_CASE("unimplemented screens are absent from the sub-nav")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auto       shell = std::make_unique<admin::admin_shell>(admin::screen::dashboard, "Admin");
	const auto html  = render(*shell);

	// Part B builds the media and inbox screens. Linking to them now would
	// give a coach two links that 404, which is worse than not offering
	// them: the table declares them so routing and Part B agree, and
	// `implemented` is what keeps them out of the UI until they exist.
	//
	// Matched without the leading slash on purpose. Wt renders an
	// InternalPath link relative to the deployment path, so the emitted href
	// is "admin/pages", not "/admin/pages" — and with ugly internal paths it
	// would be "?_=/admin/pages". The slashless form is the substring common
	// to every mode; asserting on "/admin/media" would have made the two
	// absence checks below pass no matter what the shell rendered.
	CHECK(html.find("admin/pages") != std::string::npos);
	CHECK(html.find("admin/history") != std::string::npos);
	CHECK(html.find("admin/inbox") == std::string::npos);
	CHECK(html.find("admin/media") == std::string::npos);
}

TEST_CASE("render_admin_screen answers the bare admin path with the dashboard")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	context_fixture fixture{"admin-shell-dashboard"};
	auto            ctx    = fixture.make();
	const auto      screen = admin::render_admin_screen(std::string{paths::admin_path}, ctx);

	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(html.find(">Site administration</h1>") != std::string::npos);
	CHECK(html.find("aria-label=\"Admin sections\"") != std::string::npos);
}

TEST_CASE("render_admin_screen refuses a path no screen claims")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	context_fixture fixture{"admin-shell-unknown"};
	auto            ctx = fixture.make();

	// nullptr is what routing turns into the site's 404. Pinned here rather
	// than left to the browser check, because the alternative — an admin
	// frame rendered for any path under /admin — is invisible to every other
	// test in the suite and would reach a coach as an empty screen that looks
	// like it is still loading.
	CHECK(admin::render_admin_screen("/admin/nope", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/pages/frc/../../etc", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/members", ctx) == nullptr);
}

TEST_CASE("render_admin_screen refuses a screen Part B has not built")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	context_fixture fixture{"admin-shell-unbuilt"};
	auto            ctx = fixture.make();

	// media and inbox are declared so routing and Part B agree on their paths,
	// and the shell already omits them from the sub-nav. This is the other
	// half: reaching one by typing its URL must give the site's 404 too, or
	// `implemented` would be a cosmetic flag over a live route.
	CHECK(admin::render_admin_screen("/admin/media", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/inbox", ctx) == nullptr);
}

TEST_CASE("an unpublished page previewed by an administrator says so")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	context_fixture fixture{"admin-shell-preview"};
	auto             ctx = fixture.make();

	page_entry page;
	page.slug      = "alumni";
	page.title     = "Alumni";
	page.published = false;
	page.id        = fixture.content.add_page(page);

	std::stringstream banner_out;
	content_page      with_banner{page, ctx, true};
	with_banner.htmlText(banner_out);

	// The banner is text, not a colour or a border. A previewing coach who
	// cannot tell a draft from the live page will publish the wrong thing.
	CHECK(banner_out.str().find("Not published") != std::string::npos);

	std::stringstream plain_out;
	content_page      without_banner{page, ctx, false};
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
