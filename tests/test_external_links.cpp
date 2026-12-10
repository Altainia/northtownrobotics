#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "widgets/external_links.hpp"
#include "widgets/icons.hpp"
#include "widgets/page_link.hpp"

namespace
{
	constexpr std::string_view site = "https://northtownrobotics.com";

	constexpr std::string_view hidden_text  = R"(class="visually-hidden"> (opens in a new tab)<)";
	constexpr std::string_view tooltip_text = R"(aria-hidden="true">Opens in a new tab<)";

	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// What the page actually receives: the markup through Wt's XHTML filter.
	std::string filtered(const std::string& markup)
	{
		Wt::WText text;
		text.setTextFormat(Wt::TextFormat::XHTML);
		text.setText(Wt::WString::fromUTF8(markup));
		return render(text);
	}

	std::size_t count(std::string_view haystack, std::string_view needle)
	{
		std::size_t n = 0;
		for(auto at = haystack.find(needle); at != std::string_view::npos; at = haystack.find(needle, at + 1))
		{
			++n;
		}
		return n;
	}

	// The external-link drawing's path data, read from the catalogue.
	std::vector<std::string> icon_paths()
	{
		static const std::regex  d{R"re(\bd="[^"]*")re"};
		const std::string        svg{ui::icon_svg(ui::icon::external_link)};
		std::vector<std::string> found;
		for(auto it = std::sregex_iterator{svg.begin(), svg.end(), d}; it != std::sregex_iterator{}; ++it)
		{
			found.push_back((*it)[0].str());
		}
		return found;
	}

	void check_marked(const std::string& html)
	{
		INFO(html);
		CHECK(html.find(R"(target="_blank")") != std::string::npos);
		CHECK(html.find(R"(rel="noopener noreferrer")") != std::string::npos);
		CHECK(html.find(hidden_text) != std::string::npos);
		CHECK(html.find(tooltip_text) != std::string::npos);
		const auto paths = icon_paths();
		REQUIRE(paths.size() == 3);
		for(const auto& p: paths)
		{
			CHECK(html.find(p) != std::string::npos);
		}
		// Icon, name and tooltip all inside the anchor, never after it.
		const auto close = html.rfind("</a>");
		REQUIRE(close != std::string::npos);
		CHECK(html.find(hidden_text) < close);
		CHECK(html.find(tooltip_text) < close);
		CHECK(html.rfind("<svg") < close);
		CHECK(html.find("title=") == std::string::npos);
	}

	void check_unmarked(const std::string& html)
	{
		INFO(html);
		CHECK(html.find("target=") == std::string::npos);
		CHECK(html.find("rel=") == std::string::npos);
		CHECK(html.find("<svg") == std::string::npos);
		CHECK(html.find("opens in a new tab") == std::string::npos);
		CHECK(html.find("Opens in a new tab") == std::string::npos);
		CHECK(html.find("external-link") == std::string::npos);
	}
} // namespace

TEST_CASE("a Markdown link to another site is marked external", "[external]")
{
	const auto html = ui::render_markdown("[FIRST](https://www.firstinspires.org/)", site);
	check_marked(html);
	CHECK(html.find(R"(href="https://www.firstinspires.org/")") != std::string::npos);
	CHECK(html.find(">FIRST<") != std::string::npos);
	CHECK(count(html, "<svg") == 1);
}

TEST_CASE("Markdown links to the site itself are left alone", "[external]")
{
	// Review Focus 1: the site's own host, written as an absolute URL.
	const auto own = ui::render_markdown("[Join](https://northtownrobotics.com/frc)", site);
	check_unmarked(own);
	CHECK(own.find(R"(href="https://northtownrobotics.com/frc")") != std::string::npos);

	check_unmarked(ui::render_markdown("[x](/frc)", site));
	check_unmarked(ui::render_markdown("[top](#top)", site));
	check_unmarked(ui::render_markdown("[mail](mailto:a@b.org)", site));
	check_unmarked(ui::render_markdown("No links at all.", site));
}

TEST_CASE("the test server's own origin is not external", "[external]")
{
	check_unmarked(ui::render_markdown("[x](http://localhost:9000/frc)", "http://localhost:9000"));
}

TEST_CASE("only the external links in a mixed body are marked", "[external]")
{
	const auto html = ui::render_markdown(
	  "[a](/frc), [b](https://x.org/), [c](https://northtownrobotics.com/), [d](//cdn.x.org/)", site);
	INFO(html);
	CHECK(count(html, R"(target="_blank")") == 2);
	CHECK(count(html, "<svg") == 2);
	CHECK(html.find(R"(<a href="/frc">a</a>)") != std::string::npos);
	CHECK(html.find(R"(<a href="https://northtownrobotics.com/">c</a>)") != std::string::npos);
}

TEST_CASE("link text that is already markup is neither broken nor double-escaped", "[external]")
{
	// Review Focus 2.
	const auto html = ui::render_markdown("[**bold** & 1 < 2](https://x.org)", site);
	check_marked(html);
	CHECK(html.find("<strong>bold</strong> &amp; 1 &lt; 2") != std::string::npos);
	CHECK(html.find("&amp;amp;") == std::string::npos);
	CHECK(html.find("&amp;lt;") == std::string::npos);
	CHECK(count(html, "<a ") == 1);
	CHECK(count(html, "</a>") == 1);
}

TEST_CASE("a link with a title keeps it, and the icon still lands inside", "[external]")
{
	// Review Focus 2. The title is the author's, from Markdown; only the
	// icon helpers promise never to add one.
	const auto html = ui::render_markdown(R"([FIRST](https://x.org "FIRST & co"))", site);
	INFO(html);
	CHECK(html.find(R"(href="https://x.org" title="FIRST &amp; co")") != std::string::npos);
	CHECK(html.find(R"(target="_blank")") != std::string::npos);
	CHECK(html.find(R"(rel="noopener noreferrer")") != std::string::npos);
	CHECK(count(html, "<svg") == 1);
	CHECK(html.find(hidden_text) < html.find("</a>"));
	CHECK(count(html, "<a ") == 1);
}

TEST_CASE("an image link is marked once and keeps its alt text", "[external]")
{
	// Review Focus 4: the alt text is the link's name, plus the hidden note.
	const auto html = ui::render_markdown("[![Team photo](/asset/img/team.jpg)](https://x.org)", site);
	check_marked(html);
	CHECK(count(html, "<svg") == 1);
	CHECK(count(html, "opens in a new tab") == 1);
	CHECK(count(html, "Opens in a new tab") == 1);
	const auto alt = html.find(R"(alt="Team photo")");
	REQUIRE(alt != std::string::npos);
	CHECK(alt > html.find("<a "));
	CHECK(alt < html.find("</a>"));
}

TEST_CASE("the marked Markdown survives Wt's XHTML filter", "[external]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	check_marked(filtered(ui::render_markdown("[FIRST](https://www.firstinspires.org/)", site)));
	check_marked(filtered(ui::render_markdown("[![Team photo](/asset/img/team.jpg)](https://x.org)", site)));
}

TEST_CASE("mark_external marks an anchor to another site", "[external]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	auto* const anchor = c.addNew<Wt::WAnchor>(Wt::WLink{"https://www.firstinspires.org/"});
	ui::mark_external(anchor, "FIRST <Robotics> & co", site);

	const auto html = render(c);
	check_marked(html);
	CHECK(html.find("FIRST &lt;Robotics&gt; &amp; co") != std::string::npos);
	CHECK(html.find("<Robotics>") == std::string::npos);
	CHECK(anchor->hasStyleClass("external-link"));
}

TEST_CASE("mark_external leaves an internal anchor as plain text", "[external]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	auto* const own = c.addNew<Wt::WAnchor>(Wt::WLink{"/sponsors"});
	ui::mark_external(own, "Our <sponsors>", site);
	auto* const absolute = c.addNew<Wt::WAnchor>(Wt::WLink{"https://northtownrobotics.com/sponsors"});
	ui::mark_external(absolute, "Sponsors", site);

	const auto html = render(c);
	check_unmarked(html);
	CHECK(html.find("Our &lt;sponsors&gt;") != std::string::npos);
	CHECK(html.find(R"(href="https://northtownrobotics.com/sponsors")") != std::string::npos);
}

TEST_CASE("render_markdown with new_tab marks this site's own pages too", "[external]")
{
	const auto marked = ui::render_markdown("[t](/tasks/3)", site, ui::own_links::new_tab);
	CHECK(marked.find(R"(target="_blank")") != std::string::npos);
	CHECK(marked.find(R"(rel="noopener noreferrer")") != std::string::npos);
	CHECK(marked.find(R"(class="external-link")") != std::string::npos);
	CHECK(marked.find("(opens in a new tab)") != std::string::npos);

	const auto same = ui::render_markdown("[t](/tasks/3)", site);
	CHECK(same.find("target") == std::string::npos);
	CHECK(same.find("external-link") == std::string::npos);
	CHECK(same.find("(opens in a new tab)") == std::string::npos);

	const auto mail = ui::render_markdown("[m](mailto:a@b.c)", site, ui::own_links::new_tab);
	CHECK(mail.find("target") == std::string::npos);
}

TEST_CASE("mark_new_tab marks an anchor unconditionally", "[external]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	auto* const anchor = c.addNew<Wt::WAnchor>(ui::page_link("/tasks/3"));
	ui::mark_new_tab(anchor, "Open <b>full page");

	const auto html = render(c);
	check_marked(html);
	CHECK(html.find("Open &lt;b&gt;full page") != std::string::npos);
	CHECK(anchor->hasStyleClass("external-link"));
}
