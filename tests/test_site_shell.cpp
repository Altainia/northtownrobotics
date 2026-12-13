#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WLink.h>
#include <Wt/WContainerWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <sstream>
#include <string>

#include "build_version.hpp"
#include "widgets/site_shell.hpp"
#include "widgets/toast.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}
} // namespace

// The member area is the header's second landmark: where signed-in-only
// controls go. It is a seam for northtown_app, which knows the session; the
// shell only provides the place.
//
// Wt renders a hidden empty container in place with style="display:none",
// which removes it from the accessibility tree: a signed-out visitor's screen
// reader announces no empty landmark.
TEST_CASE("the member area is a labelled nav, hidden while empty", "[site_shell]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	site_shell shell{std::vector<nav_item>{{"home", "Home"}}, theme::choice::auto_};
	REQUIRE(shell.member_area() != nullptr);

	const auto html   = render(shell);
	const auto member = html.find("class=\"member-area");
	REQUIRE(member != std::string::npos);
	const auto tag_start = html.rfind('<', member);
	CHECK(html.compare(tag_start, 4, "<nav") == 0);
	const auto tag = html.substr(tag_start, html.find('>', member) - tag_start);
	CHECK(tag.find("aria-label=\"Member\"") != std::string::npos);
	CHECK(tag.find("display:none") != std::string::npos);

	// Outside the public menu, which is untouched.
	const auto site_nav_end = html.find("</nav>", html.find("id=\"site-nav\""));
	CHECK(tag_start > site_nav_end);
}

TEST_CASE("shown, the member area is a labelled nav after #site-nav, inside the header", "[site_shell]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	site_shell shell{std::vector<nav_item>{{"home", "Home"}}, theme::choice::auto_};
	shell.member_area()->addNew<Wt::WContainerWidget>()->setId("member-marker");
	shell.show_member_area(true);

	const auto html   = render(shell);
	const auto member = html.find("class=\"member-area");
	REQUIRE(member != std::string::npos);
	const auto tag_start = html.rfind('<', member);
	CHECK(html.compare(tag_start, 4, "<nav") == 0);
	const auto tag = html.substr(tag_start, html.find('>', member) - tag_start);
	CHECK(tag.find("aria-label=\"Member\"") != std::string::npos);
	CHECK(tag.find("display:none") == std::string::npos);

	const auto site_nav = html.find("id=\"site-nav\"");
	REQUIRE(site_nav != std::string::npos);
	const auto site_nav_end = html.find("</nav>", site_nav);
	REQUIRE(site_nav_end != std::string::npos);
	CHECK(tag_start > site_nav_end);
	CHECK(tag_start < html.find("</header>"));
	CHECK(html.find("member-marker", tag_start) < html.find("</header>"));

	shell.show_member_area(false);
	CHECK(render(shell).find("display:none") != std::string::npos);
}

// The member links' aria-current, which site_shell::set_active gives the main
// nav and which the member area went without: a screen reader on /tasks had
// no way to hear that "Tasks" was where it already was.
TEST_CASE("set_member_active marks the member link for the current path", "[site_shell]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	site_shell  shell{std::vector<nav_item>{{"home", "Home"}}, theme::choice::auto_};
	auto* const tasks =
	  shell.member_area()->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, "/tasks"}, "Tasks");
	auto* const admin =
	  shell.member_area()->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, "/admin"}, "Admin");
	// A non-link child (the notification badge, in the real header) is skipped.
	shell.member_area()->addNew<Wt::WContainerWidget>();

	shell.set_member_active("/tasks");
	CHECK(tasks->attributeValue("aria-current") == "page");
	CHECK(admin->attributeValue("aria-current") == "false");

	shell.set_member_active("/admin/media");
	CHECK(tasks->attributeValue("aria-current") == "false");
	CHECK(admin->attributeValue("aria-current") == "true");

	// Navigating away clears it -- and a path merely sharing the prefix
	// ("/tasksx") is not beneath "/tasks".
	shell.set_member_active("/tasksx");
	CHECK(tasks->attributeValue("aria-current") == "false");
	CHECK(admin->attributeValue("aria-current") == "false");

	shell.set_member_active("/frc");
	CHECK(tasks->attributeValue("aria-current") == "false");
	CHECK(render(shell).find("aria-current=\"page\"", render(shell).find("member-area")) == std::string::npos);
}

TEST_CASE("a member link whose target ends in a slash marks the paths beneath it", "[site_shell]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	site_shell  shell{std::vector<nav_item>{{"home", "Home"}}, theme::choice::auto_};
	auto* const attendance =
	  shell.member_area()->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, "/attendance/"}, "Attendance");

	shell.set_member_active("/attendance/");
	CHECK(attendance->attributeValue("aria-current") == "page");
	shell.set_member_active("/attendance/student/5");
	CHECK(attendance->attributeValue("aria-current") == "true");
	shell.set_member_active("/attendancex");
	CHECK(attendance->attributeValue("aria-current") == "false");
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

// The members page's nav link reads "My account" while signed in, whatever
// its admin-edited label, and its own label again signed out: relabelled in
// place, so a sign-in on the page needs no reload.
TEST_CASE("set_nav_label relabels one nav link in place, and restores the page's own label", "[site_shell]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	site_shell shell{std::vector<nav_item>{{"home", "Home"}, {"members", "Team <b>login</b>"}},
	                 theme::choice::auto_};

	shell.set_nav_label("members", std::string{"My account"});
	auto html = render(shell);
	CHECK(html.find(">My account<") != std::string::npos);
	CHECK(html.find("login") == std::string::npos);
	CHECK(html.find(">Home<") != std::string::npos);

	shell.set_nav_label("members", std::nullopt);
	html = render(shell);
	CHECK(html.find("My account") == std::string::npos);
	// Plain text: the label an editor typed is never markup.
	CHECK(html.find("Team &lt;b&gt;login&lt;/b&gt;") != std::string::npos);

	// No such link, no change, no throw.
	CHECK_NOTHROW(shell.set_nav_label("nowhere", std::string{"X"}));
}

// Drafts spec §8: a Publish, Unpublish or Delete of a page rebuilds the
// public nav in this tab, keeping whichever link marks the current page and
// any label the member area gave a link.
TEST_CASE("set_items replaces the nav links and keeps the active marker", "[site_shell]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	site_shell shell{std::vector<nav_item>{{"home", "Home"}, {"frc", "FRC"}, {"members", "Members"}},
	                 theme::choice::auto_};
	shell.set_active("frc");
	shell.set_nav_label("members", std::string{"My account"});

	shell.set_items({{"home", "Home"}, {"outreach", "Outreach"}, {"frc", "FRC Team"}, {"members", "Members"}});
	const auto html = render(shell);
	const auto nav  = html.substr(html.find("id=\"site-nav\""),
	                              html.find("</nav>", html.find("id=\"site-nav\"")) - html.find("id=\"site-nav\""));

	CHECK(nav.find(">Outreach<") != std::string::npos);
	CHECK(nav.find(">FRC Team<") != std::string::npos);
	CHECK(nav.find(">FRC<") == std::string::npos);
	// In the new order.
	CHECK(nav.find(">Outreach<") < nav.find(">FRC Team<"));
	// The current page is still marked, on its new link.
	const auto frc = nav.rfind("<a", nav.find(">FRC Team<"));
	const auto tag = nav.substr(frc, nav.find('>', frc) - frc);
	CHECK(tag.find("aria-current=\"page\"") != std::string::npos);
	const auto outreach = nav.rfind("<a", nav.find(">Outreach<"));
	CHECK(nav.substr(outreach, nav.find('>', outreach) - outreach).find("aria-current=\"page\"") ==
	      std::string::npos);
	// The member area's label survives the rebuild.
	CHECK(nav.find(">My account<") != std::string::npos);

	// A page unpublished away leaves the nav.
	shell.set_items({{"home", "Home"}, {"members", "Members"}});
	const auto after = render(shell);
	CHECK(after.find(">FRC Team<") == std::string::npos);
	CHECK(after.find(">Outreach<") == std::string::npos);
}

// "Discard what you've entered?" for leaving with unsaved typing is built on
// every page's full render (Wt cannot create a <dialog> in an Ajax update);
// resources/js/form_dirty.js opens it. Keep editing comes first, is focused
// on opening and secondary; Discard is destructive. Each answer is marked for
// the script, which answers it with no server round trip.
TEST_CASE("every page carries the leave question, Keep editing first", "[site_shell]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	site_shell shell{std::vector<nav_item>{{"home", "Home"}}, theme::choice::auto_};
	const auto html = render(shell);

	const auto dialog = html.find("id=\"leave-dialog\"");
	REQUIRE(dialog != std::string::npos);

	const auto keep    = html.find("id=\"leave-keep\"", dialog);
	const auto discard = html.find("id=\"leave-discard\"", dialog);
	REQUIRE(keep != std::string::npos);
	REQUIRE(discard != std::string::npos);
	CHECK(keep < discard);

	const auto tag_of = [&html](std::size_t at) {
		const auto start = html.rfind('<', at);
		return html.substr(start, html.find('>', at) - start);
	};
	CHECK(tag_of(dialog).starts_with("<dialog"));
	const auto title = html.find("id=\"leave-dialog-title\"", dialog);
	REQUIRE(title != std::string::npos);
	CHECK(html.substr(html.find('>', title) + 1, 40).starts_with("Discard what you"));

	const auto keep_tag    = tag_of(keep);
	const auto discard_tag = tag_of(discard);
	CHECK(keep_tag.find("data-leave-action=\"keep\"") != std::string::npos);
	CHECK(keep_tag.find("autofocus") != std::string::npos);
	CHECK(keep_tag.find("button-secondary") != std::string::npos);
	CHECK(html.find(">Keep editing<", keep) < discard);
	CHECK(discard_tag.find("data-leave-action=\"discard\"") != std::string::npos);
	CHECK(discard_tag.find("button-destructive") != std::string::npos);
	CHECK(html.find(">Discard<", discard) != std::string::npos);

	// Built by ui::add_scripted_question, a confirm_popup question's own
	// structure: each answer marked for confirm.js's double-click guard.
	CHECK(keep_tag.find("data-confirm-safe") != std::string::npos);
	CHECK(discard_tag.find("data-confirm-action") != std::string::npos);
	CHECK(html.find("data-confirm=\"\"", dialog) < keep);
}

// The toast area (widgets/toast.hpp), built with every page so its live
// region is announced reliably, and found by ui::toast.
TEST_CASE("every page carries the toast area and its live region", "[site_shell]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auto* const shell =
	  app.root()->addNew<site_shell>(std::vector<nav_item>{{"home", "Home"}}, theme::choice::auto_);
	const auto html = render(*shell);

	const auto area = html.find("id=\"toasts\"");
	REQUIRE(area != std::string::npos);
	const auto live = html.find("id=\"toasts-live\"", area);
	REQUIRE(live != std::string::npos);
	CHECK(html.find("id=\"toast-list\"", live) != std::string::npos);

	ui::toast("Saved.");
	CHECK(render(*shell).find("Saved.") != std::string::npos);
}
