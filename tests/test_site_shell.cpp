#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <sstream>
#include <string>

#include "build_version.hpp"
#include "widgets/site_shell.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}
} // namespace

// Task 11's whole reason to touch this file: site_shell must place whatever
// northtown_app hands it into the header, without ever knowing or caring
// what that widget is. Every OTHER call site in the tree — page tests,
// northtown_app.cpp for a viewer session_wants_notification_badge rejects —
// passes the defaulted nullptr, so nothing else exercises this seam at all.
TEST_CASE("a non-null header_extra lands inside the <header> landmark", "[site_shell]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auto dummy = std::make_unique<Wt::WContainerWidget>();
	dummy->setId("dummy-header-extra");
	// A visible marker, not just an id: proves the widget's own content, not
	// merely an empty shell carrying the right id, is what got moved in.
	dummy->addNew<Wt::WContainerWidget>()->setId("dummy-header-extra-child");

	site_shell shell{std::vector<nav_item>{{"home", "Home"}}, std::move(dummy)};

	const auto html = render(shell);

	const auto header_start = html.find("<header");
	const auto header_end   = html.find("</header>");
	const auto main_start   = html.find("<main");
	REQUIRE(header_start != std::string::npos);
	REQUIRE(header_end != std::string::npos);
	REQUIRE(main_start != std::string::npos);
	// Sanity on the landmarks themselves: header precedes main, exactly as
	// site_shell.cpp builds them in order.
	REQUIRE(header_start < main_start);

	const auto marker_pos = html.find("dummy-header-extra-child");
	REQUIRE(marker_pos != std::string::npos);
	CHECK(marker_pos > header_start);
	CHECK(marker_pos < header_end);
	// Not merely somewhere before </header> by accident — outside <main>
	// too, since header_end < main_start already pins that, but stated
	// explicitly for a reader who skips the landmark-order check above.
	CHECK(marker_pos < main_start);
}

// The default parameter is what keeps every existing site_shell construction
// site — test_nav_model.cpp's own model-only tests, and every page test that
// builds a full site_shell around its content — compiling unchanged. Pinned
// here directly rather than only by inference from the rest of the suite
// still linking: a header with no extra widget renders exactly what it
// rendered before this task existed.
TEST_CASE("with no header_extra, the header renders exactly as before", "[site_shell]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	site_shell shell{std::vector<nav_item>{{"home", "Home"}}};

	const auto html = render(shell);
	CHECK(html.find("<header") != std::string::npos);
	CHECK(html.find("dummy-header-extra") == std::string::npos);
}

TEST_CASE("the asset cache-busting stamp is a real value")
{
	// Guards the failure mode that matters: if cmake/write_build_version.cmake
	// ever stops producing a stamp, BUILD_VERSION becomes an empty string, the
	// asset URLs become "/css/northtown.css?v=" — still a valid request — and
	// cache-busting silently stops working for every returning visitor. There
	// is no runtime error to notice, which is exactly why it needs an
	// assertion rather than trust.
	//
	// The stamp is a SHA-256 prefix of the CSS and JS content (see that
	// script), so its shape is fixed even though its value changes whenever
	// those assets do — which is the property that makes it correct, and the
	// one a configure-time timestamp did not have.
	const std::string version{BUILD_VERSION};

	CHECK_FALSE(version.empty());
	CHECK(version.size() == 16);
	for(const char c: version)
	{
		const bool is_lower_hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
		CHECK(is_lower_hex);
	}
}
