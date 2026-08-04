#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <set>
#include <sstream>
#include <string>

#include "admin/admin_routes.hpp"
#include "admin/admin_shell.hpp"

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
	CHECK(html.find("Pages") != std::string::npos);

	// The sub-nav is a real landmark with an accessible name, so a screen
	// reader can distinguish it from the site nav in the same document.
	CHECK(html.find("<nav") != std::string::npos);
	CHECK(html.find("aria-label") != std::string::npos);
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
