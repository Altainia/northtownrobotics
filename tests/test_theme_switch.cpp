#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "theme.hpp"
#include "widgets/site_shell.hpp"
#include "widgets/theme_switch.hpp"

// The footer's Dark · Auto · Light switch. Three PLAIN links -- real hrefs to
// the stateless /theme/<choice> resource, never Wt internal-path anchors -- so
// a visitor without JavaScript gets a working switch, and theme.js can take
// the same links over without Wt's own link handling ever seeing a click.

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	void collect_anchors(Wt::WWidget* widget, std::vector<Wt::WAnchor*>& out)
	{
		if(auto* const anchor = dynamic_cast<Wt::WAnchor*>(widget))
		{
			out.push_back(anchor);
			return;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				collect_anchors(container->widget(i), out);
			}
		}
	}

	std::vector<Wt::WAnchor*> anchors_of(Wt::WWidget* widget)
	{
		std::vector<Wt::WAnchor*> out;
		collect_anchors(widget, out);
		return out;
	}

	// The opening tag of the first element carrying `marker`.
	std::string tag_with(const std::string& html, const std::string& marker)
	{
		const auto at = html.find(marker);
		if(at == std::string::npos)
		{
			return {};
		}
		const auto start = html.rfind('<', at);
		return html.substr(start, html.find('>', at) - start + 1);
	}
} // namespace

TEST_CASE("switch_href percent-encodes the whole return path", "[theme_switch]")
{
	CHECK(theme::switch_href(theme::choice::dark, "/") == "/theme/dark?return=%2F");
	CHECK(theme::switch_href(theme::choice::auto_, "/tasks?x=1") == "/theme/auto?return=%2Ftasks%3Fx%3D1");
	CHECK(theme::switch_href(theme::choice::light, "/tasks?filter=mine&x=1") ==
	      "/theme/light?return=%2Ftasks%3Ffilter%3Dmine%26x%3D1");
	// encodeURIComponent's rule: a space is %20, never '+', which safe_return
	// would otherwise see decoded as a literal '+' in the path.
	CHECK(theme::switch_href(theme::choice::dark, "/a b+c") == "/theme/dark?return=%2Fa%20b%2Bc");
	// Unreserved characters stay as they are.
	CHECK(theme::switch_href(theme::choice::dark, "/robots/sting-r_2.0~") ==
	      "/theme/dark?return=%2Frobots%2Fsting-r_2.0~");
	// Non-ASCII UTF-8 is encoded byte by byte, uppercase hex.
	CHECK(theme::switch_href(theme::choice::dark, "/\xC3\xA9") == "/theme/dark?return=%2F%C3%A9");
}

TEST_CASE("choice_name is the word the URL and the cookie use", "[theme_switch]")
{
	CHECK(theme::choice_name(theme::choice::dark) == "dark");
	CHECK(theme::choice_name(theme::choice::auto_) == "auto");
	CHECK(theme::choice_name(theme::choice::light) == "light");
}

TEST_CASE("the switch is three plain links, Dark, Auto, Light, in a nav labelled Theme", "[theme_switch]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auto       sw    = ui::make_theme_switch(theme::choice::auto_, "/tasks?x=1");
	const auto links = anchors_of(sw.get());
	const auto html  = render(*sw);

	REQUIRE(links.size() == 3);
	CHECK(links[0]->text().toUTF8() == "Dark");
	CHECK(links[1]->text().toUTF8() == "Auto");
	CHECK(links[2]->text().toUTF8() == "Light");

	const std::vector<std::string> choices{"dark", "auto", "light"};
	for(std::size_t i = 0; i < links.size(); ++i)
	{
		CAPTURE(i);
		CHECK(links[i]->attributeValue("data-theme-choice").toUTF8() == choices[i]);
		// A URL link: an internal-path anchor would be intercepted by Wt and
		// carry a Wt-rewritten href, which is not a link to the resource.
		CHECK(links[i]->link().type() == Wt::LinkType::Url);
		CHECK(links[i]->link().url() == "/theme/" + choices[i] + "?return=%2Ftasks%3Fx%3D1");
		// The text is plain, not markup.
		CHECK(links[i]->textFormat() == Wt::TextFormat::Plain);
		// The rendered href is exactly the resource URL.
		const auto tag = tag_with(html, "data-theme-choice=\"" + choices[i] + "\"");
		CHECK(tag.find("href=\"/theme/" + choices[i] + "?return=%2Ftasks%3Fx%3D1\"") != std::string::npos);
	}

	// In order in the markup, too.
	const auto dark  = html.find("data-theme-choice=\"dark\"");
	const auto autop = html.find("data-theme-choice=\"auto\"");
	const auto light = html.find("data-theme-choice=\"light\"");
	CHECK(dark < autop);
	CHECK(autop < light);

	// A navigation landmark named Theme by a visible label.
	CHECK(html.rfind("<nav", 0) == 0);
	const auto nav = tag_with(html, "<nav");
	CHECK(nav.find("aria-labelledby=\"theme-switch-label\"") != std::string::npos);
	const auto label = tag_with(html, "id=\"theme-switch-label\"");
	REQUIRE_FALSE(label.empty());
	CHECK(html.find(">Theme<", html.find("id=\"theme-switch-label\"")) != std::string::npos);
}

TEST_CASE("only the current choice carries aria-current=\"true\"", "[theme_switch]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	const std::vector<theme::choice> all{theme::choice::dark, theme::choice::auto_, theme::choice::light};
	for(std::size_t current = 0; current < all.size(); ++current)
	{
		CAPTURE(current);
		auto       sw    = ui::make_theme_switch(all[current], "/");
		const auto links = anchors_of(sw.get());
		REQUIRE(links.size() == 3);
		for(std::size_t i = 0; i < links.size(); ++i)
		{
			CAPTURE(i);
			CHECK((links[i]->attributeValue("aria-current") == "true") == (i == current));
		}
		const auto  html  = render(*sw);
		std::size_t count = 0;
		for(auto at = html.find("aria-current=\"true\""); at != std::string::npos;
		    at      = html.find("aria-current=\"true\"", at + 1))
		{
			++count;
		}
		CHECK(count == 1);
	}
}

TEST_CASE("set_theme_return changes only the hrefs, never the current marker", "[theme_switch]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auto       sw     = ui::make_theme_switch(theme::choice::dark, "/");
	const auto before = anchors_of(sw.get());
	REQUIRE(before.size() == 3);

	// theme.js owns the marker once a scripted switch has moved it; the
	// server re-applying its session-start choice here would put it back.
	before[1]->setAttributeValue("aria-current", "true");
	before[0]->setAttributeValue("aria-current", "false");

	ui::set_theme_return(sw.get(), "/sponsors");
	const auto after = anchors_of(sw.get());
	REQUIRE(after.size() == 3);
	for(std::size_t i = 0; i < after.size(); ++i)
	{
		CAPTURE(i);
		// The same widgets, not rebuilt ones.
		CHECK(after[i] == before[i]);
	}
	CHECK(after[0]->link().url() == "/theme/dark?return=%2Fsponsors");
	CHECK(after[1]->link().url() == "/theme/auto?return=%2Fsponsors");
	CHECK(after[2]->link().url() == "/theme/light?return=%2Fsponsors");
	CHECK(after[0]->attributeValue("aria-current") == "false");
	CHECK(after[1]->attributeValue("aria-current") == "true");
}

TEST_CASE("the site footer holds the switch, marked with the session's choice", "[theme_switch]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	site_shell shell{std::vector<nav_item>{{"home", "Home"}}, theme::choice::light};
	const auto html   = render(shell);
	const auto footer = html.find("class=\"site-footer");
	REQUIRE(footer != std::string::npos);
	const auto switch_at = html.find("aria-labelledby=\"theme-switch-label\"");
	REQUIRE(switch_at != std::string::npos);
	CHECK(switch_at > footer);
	const auto light = tag_with(html, "data-theme-choice=\"light\"");
	CHECK(light.find("aria-current=\"true\"") != std::string::npos);
	// The initial return is the app's internal path at construction.
	CHECK(light.find("href=\"/theme/light?return=%2F\"") != std::string::npos);
}
