#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "widgets/icons.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// Every attribute value an icon's drawing depends on, read from the
	// SOURCE markup: path data, and the geometry of the rect and circle.
	// Asserting each one survives is what "the filter kept the drawing"
	// means — a check for the <svg> wrapper alone would pass on an empty box.
	std::vector<std::string> drawing_attributes(std::string_view svg)
	{
		static const std::regex attribute{R"re(\b(d|x|y|x1|x2|y1|y2|rx|cx|cy|r|width|height|points)="([^"]*)")re"};

		std::vector<std::string> found;
		const std::string        source{svg};
		for(auto it = std::sregex_iterator{source.begin(), source.end(), attribute}; it != std::sregex_iterator{};
		    ++it)
		{
			found.push_back((*it)[0].str());
		}
		return found;
	}

	constexpr ui::icon all_icons[] = {ui::icon::envelope,      ui::icon::eye,           ui::icon::eye_off,
	                                  ui::icon::bell,          ui::icon::external_link, ui::icon::close,
	                                  ui::icon::ellipsis,      ui::icon::person,        ui::icon::bold,
	                                  ui::icon::italic,        ui::icon::link,          ui::icon::heading,
	                                  ui::icon::bulleted_list, ui::icon::numbered_list, ui::icon::quote,
	                                  ui::icon::code,          ui::icon::clipboard,     ui::icon::clipboard_check};
} // namespace

TEST_CASE("every icon survives Wt's XHTML filter", "[icons]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	for(const auto i: all_icons)
	{
		const auto source = ui::icon_svg(i);
		INFO(source);

		Wt::WText text;
		text.setTextFormat(Wt::TextFormat::XHTML);
		text.setText(Wt::WString::fromUTF8(std::string{source}));
		const auto html = render(text);
		INFO(html);

		CHECK(html.find("<svg") != std::string::npos);
		CHECK(html.find(R"(viewBox="0 0 24 24")") != std::string::npos);
		CHECK(html.find(R"(aria-hidden="true")") != std::string::npos);
		CHECK(html.find(R"(focusable="false")") != std::string::npos);
		CHECK(html.find(R"(stroke="currentColor")") != std::string::npos);
		CHECK(html.find(R"(fill="none")") != std::string::npos);

		const auto attributes = drawing_attributes(source);
		CHECK(!attributes.empty());
		for(const auto& attribute: attributes)
		{
			INFO(attribute);
			CHECK(html.find(attribute) != std::string::npos);
		}
	}
}

TEST_CASE("an icon is decorative and carries the icon class", "[icons]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	auto* const icon = ui::add_icon(&c, ui::icon::bell);
	CHECK(icon->hasStyleClass("icon"));

	const auto html = render(c);
	CHECK(html.find(R"(aria-hidden="true")") != std::string::npos);
	CHECK(html.find("<svg") != std::string::npos);
}

TEST_CASE("an icon button has a name, a tooltip and no title", "[icons]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	auto* const button = ui::add_icon_button(&c, ui::icon::eye, "Show password");
	CHECK(button->hasStyleClass("icon-button"));

	const auto html = render(c);
	INFO(html);
	CHECK(html.find("<button") != std::string::npos);
	CHECK(html.find(R"(type="button")") != std::string::npos);
	CHECK(html.find(R"(class="visually-hidden">Show password<)") != std::string::npos);
	CHECK(html.find(R"(class="icon-tooltip" aria-hidden="true">Show password<)") != std::string::npos);
	CHECK(html.find("title=") == std::string::npos);
	CHECK(html.find("<svg") != std::string::npos);
	// The eye, not the eye-off: the eye-off is the only one with the slash.
	CHECK(html.find(R"(d="m2 2 20 20")") == std::string::npos);
}

TEST_CASE("an icon button's tooltip may say less than its name", "[icons]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	ui::add_icon_button(&c, ui::icon::ellipsis, "Move <b>Chassis</b>", "Move");

	const auto html = render(c);
	INFO(html);
	CHECK(html.find(R"(class="visually-hidden">Move &lt;b&gt;Chassis&lt;/b&gt;<)") != std::string::npos);
	CHECK(html.find(R"(class="icon-tooltip" aria-hidden="true">Move<)") != std::string::npos);
	CHECK(html.find("title=") == std::string::npos);
}

TEST_CASE("set_icon_button changes the icon, the name and the tooltip", "[icons]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	auto* const button = ui::add_icon_button(&c, ui::icon::eye, "Show password");
	ui::set_icon_button(button, ui::icon::eye_off, "Hide password");

	const auto html = render(c);
	INFO(html);
	CHECK(html.find("Show password") == std::string::npos);
	CHECK(html.find(R"(class="visually-hidden">Hide password<)") != std::string::npos);
	CHECK(html.find(R"(class="icon-tooltip" aria-hidden="true">Hide password<)") != std::string::npos);
	CHECK(html.find(R"(d="m2 2 20 20")") != std::string::npos);
	// Exactly one drawing: the swap replaces the old icon rather than adding one.
	CHECK(html.find("<svg") == html.rfind("<svg"));
}

TEST_CASE("the count span appears only when a count is given", "[icons]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	auto* const button = ui::add_icon_button(&c, ui::icon::bell, "No unread notifications");
	CHECK(render(c).find("notification-count") == std::string::npos);

	ui::set_icon_button(button, ui::icon::bell, "Notifications: 3 unread", "3");
	const auto with_count = render(c);
	INFO(with_count);
	CHECK(with_count.find(R"(class="notification-count" aria-hidden="true">3<)") != std::string::npos);

	ui::set_icon_button(button, ui::icon::bell, "No unread notifications");
	CHECK(render(c).find("notification-count") == std::string::npos);
}

TEST_CASE("a label is text, not markup", "[icons]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	auto* const button = ui::add_icon_button(&c, ui::icon::envelope, "placeholder");
	ui::set_icon_button(button, ui::icon::envelope, "Email <b>Ann</b> & co", "<i>9</i>");
	const auto html = render(c);
	INFO(html);
	CHECK(html.find("<b>") == std::string::npos);
	CHECK(html.find("<i>") == std::string::npos);
	CHECK(html.find("&lt;b&gt;Ann&lt;/b&gt; &amp; co") != std::string::npos);
	CHECK(html.find("&lt;i&gt;9&lt;/i&gt;") != std::string::npos);
}

TEST_CASE("an icon link's tooltip can differ from its name", "[icons]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	auto* const link =
	  ui::add_icon_link(&c, Wt::WLink{"mailto:a@b.org"}, ui::icon::envelope, "Email Ann", "a@b.org");
	CHECK(link->hasStyleClass("icon-link"));

	const auto html = render(c);
	INFO(html);
	CHECK(html.find(R"(href="mailto:a@b.org")") != std::string::npos);
	CHECK(html.find(R"(class="visually-hidden">Email Ann<)") != std::string::npos);
	CHECK(html.find(R"(class="icon-tooltip" aria-hidden="true">a@b.org<)") != std::string::npos);
	CHECK(html.find("title=") == std::string::npos);
	CHECK(html.find("<svg") != std::string::npos);
}

TEST_CASE("tooltip text is focusable, described by its tooltip, and has no title", "[icons]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	auto* const span = ui::add_tooltip_text(&c, "Set <up>", "Whether <this> & that");
	REQUIRE(span != nullptr);
	CHECK(span->hasStyleClass("tooltip-text"));

	const auto html = render(c);
	INFO(html);
	// Visible words, encoded.
	CHECK(html.find("Set &lt;up&gt;") != std::string::npos);
	// Reachable by keyboard, so :focus-visible can show the tooltip.
	CHECK(html.find(R"(tabindex="0")") != std::string::npos);
	// The tooltip is hidden from the name and offered as the description.
	CHECK(html.find(R"(aria-hidden="true" class="icon-tooltip">Whether &lt;this&gt; &amp; that<)") !=
	      std::string::npos);
	const auto described = html.find("aria-describedby=\"");
	REQUIRE(described != std::string::npos);
	const auto start  = described + std::string_view{"aria-describedby=\""}.size();
	const auto tip_id = html.substr(start, html.find('"', start) - start);
	CHECK_FALSE(tip_id.empty());
	CHECK(html.find("id=\"" + tip_id + "\"") != std::string::npos);
	CHECK(html.find("title=") == std::string::npos);
}
