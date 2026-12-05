#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <sstream>
#include <string>

#include "widgets/header_panel.hpp"
#include "widgets/icons.hpp"
#include "widgets/ui_text.hpp"
#include "actor_check_fixture.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// The toggle's content is XHTML (ui::set_icon_button); these read the
	// spans a test cares about, as test_notification_badge.cpp does.
	std::string span_text(const Wt::WPushButton& toggle, const std::string& css_class)
	{
		const auto        markup = toggle.text().toUTF8();
		const std::string open   = "<span class=\"" + css_class + "\"";
		const auto        start  = markup.find(open);
		if(start == std::string::npos)
		{
			return "(no " + css_class + " span)";
		}
		const auto body = markup.find('>', start) + 1;
		return markup.substr(body, markup.find("</span>", body) - body);
	}

	Wt::WKeyEvent escape_key_event()
	{
		Wt::JavaScriptEvent js;
		js.keyCode = 27;
		return Wt::WKeyEvent{js};
	}

	// A host standing in for the bell or the mail icon: a count it sets, a
	// sentence per count, and one row in the panel saying how many there are.
	struct fake_host
	{
		std::size_t count{0};
		int         fills{0};

		ui::header_panel_config config(ui::actor_check check)
		{
			return ui::header_panel_config{
			  .id_prefix   = "thing",
			  .glyph       = ui::icon::envelope,
			  .outside_key = "ntThingOutside",
			  .name_for    = [](std::size_t n) {
				  return n == 0 ? std::string{"Things"} : "Things: " + std::to_string(n) + " new";
			  },
			  .fill =
			    [this](Wt::WContainerWidget* panel) {
				    ++fills;
				    ui::add_block(panel, "Row count " + std::to_string(count), "thing-row");
			    },
			  .count = [this] { return count; },
			  .check = std::move(check),
			};
		}
	};
} // namespace

TEST_CASE("a count of 0 shows no number and names the panel plainly", "[header_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	fake_host        host;
	ui::header_panel panel{host.config(live_actor())};
	panel.refresh();

	REQUIRE(panel.toggle() != nullptr);
	CHECK(panel.toggle()->id() == "thing-toggle");
	CHECK(panel.panel()->id() == "thing-panel");
	CHECK(span_text(*panel.toggle(), "visually-hidden") == "Things");
	CHECK(span_text(*panel.toggle(), "icon-tooltip") == "Things");
	CHECK(span_text(*panel.toggle(), "notification-count") == "(no notification-count span)");
	CHECK(panel.toggle()->attributeValue("aria-expanded") == "false");
	CHECK(panel.panel()->isHidden());
}

TEST_CASE("a count of 3 shows 3 and name_for(3)", "[header_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	fake_host        host;
	ui::header_panel panel{host.config(live_actor())};
	host.count = 3;
	panel.refresh();

	CHECK(span_text(*panel.toggle(), "visually-hidden") == "Things: 3 new");
	CHECK(span_text(*panel.toggle(), "icon-tooltip") == "Things: 3 new");
	CHECK(span_text(*panel.toggle(), "notification-count") == "3");

	// Back to zero: the numeral goes, the name is plain again.
	host.count = 0;
	panel.refresh();
	CHECK(span_text(*panel.toggle(), "notification-count") == "(no notification-count span)");
	CHECK(span_text(*panel.toggle(), "visually-hidden") == "Things");
}

TEST_CASE("a press opens the panel and fills it", "[header_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	fake_host        host;
	host.count = 2;
	ui::header_panel panel{host.config(live_actor())};
	panel.refresh();

	CHECK_FALSE(panel.outside_listener_armed());
	panel.toggle()->clicked().emit(Wt::WMouseEvent{});

	CHECK_FALSE(panel.panel()->isHidden());
	CHECK(panel.toggle()->attributeValue("aria-expanded") == "true");
	CHECK(panel.outside_listener_armed());
	CHECK(host.fills == 1);
	CHECK(render(panel).find("Row count 2") != std::string::npos);

	// The button again closes it.
	panel.toggle()->clicked().emit(Wt::WMouseEvent{});
	CHECK(panel.panel()->isHidden());
	CHECK(panel.toggle()->attributeValue("aria-expanded") == "false");
	CHECK_FALSE(panel.outside_listener_armed());

	// An outside press closes it too, leaving focus where the press put it.
	panel.toggle()->clicked().emit(Wt::WMouseEvent{});
	REQUIRE_FALSE(panel.panel()->isHidden());
	panel.outside_click().emit();
	CHECK(panel.panel()->isHidden());
	CHECK_FALSE(panel.outside_listener_armed());
}

TEST_CASE("close() empties it and returns focus to the button", "[header_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	fake_host        host;
	host.count = 1;
	ui::header_panel panel{host.config(live_actor())};
	panel.refresh();

	panel.toggle()->clicked().emit(Wt::WMouseEvent{});
	REQUIRE_FALSE(panel.panel()->isHidden());

	panel.close();

	// Closed: hidden, so none of its rows reach the page, and announced so.
	CHECK(panel.panel()->isHidden());
	CHECK(render(panel).find("Row count 1") == std::string::npos);
	CHECK(panel.toggle()->attributeValue("aria-expanded") == "false");
	CHECK_FALSE(panel.outside_listener_armed());
	CHECK(Wt::WApplication::instance()->focusedWidget() == panel.toggle());

	// Escape is the same close, bound on the container holding both halves.
	panel.toggle()->clicked().emit(Wt::WMouseEvent{});
	REQUIRE_FALSE(panel.panel()->isHidden());
	panel.toggle()->setFocus(false);
	panel.keyWentDown().emit(escape_key_event());
	CHECK(panel.panel()->isHidden());
	CHECK(Wt::WApplication::instance()->focusedWidget() == panel.toggle());

	// A refresh closes an open panel WITHOUT moving focus.
	panel.toggle()->clicked().emit(Wt::WMouseEvent{});
	REQUIRE_FALSE(panel.panel()->isHidden());
	panel.toggle()->setFocus(false);
	panel.refresh();
	CHECK(panel.panel()->isHidden());
	CHECK_FALSE(panel.outside_listener_armed());
	CHECK(Wt::WApplication::instance()->focusedWidget() != panel.toggle());
}

TEST_CASE("a press whose actor_check answers signed-out opens nothing", "[header_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	fake_host        host;
	host.count = 4;
	ui::header_panel panel{host.config(signed_out_actor())};
	panel.refresh();

	panel.toggle()->clicked().emit(Wt::WMouseEvent{});

	CHECK(panel.panel()->isHidden());
	CHECK(panel.toggle()->attributeValue("aria-expanded") == "false");
	CHECK_FALSE(panel.outside_listener_armed());
	CHECK(render(panel).find("Row count 4") == std::string::npos);
}
