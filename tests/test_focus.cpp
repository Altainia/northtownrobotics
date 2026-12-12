#include <catch2/catch_test_macros.hpp>

#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WStringStream.h>

#include <sstream>
#include <string>

#include "widgets/focus.hpp"

// ui::focus_selector_in_place: the focus moved, in the update that drew the
// target, to the first element a selector names, without scrolling. Queued on
// a widget it runs after that widget is drawn; its statements are read here
// the way the browser would be handed them.
namespace
{
	std::string queued_js(Wt::WWidget& widget)
	{
		std::stringstream html;
		Wt::WStringStream js;
		widget.htmlText(html, js);
		return js.str();
	}
} // namespace

TEST_CASE("focus_selector_in_place focuses the selector's element in place, never scrolling")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       carrier;

	ui::focus_selector_in_place("#section-12 > details > summary", &carrier);
	const auto js = queued_js(carrier);
	CHECK(js.find("querySelector('#section-12 > details > summary')") != std::string::npos);
	CHECK(js.find("focus({preventScroll:true})") != std::string::npos);
	// A <summary> is focusable as it is: never given a tabindex, which would
	// take it out of the tab order.
	CHECK(js.find("summary") != std::string::npos);
	CHECK(js.find("a[href],button,input,select,textarea,summary,[tabindex]") != std::string::npos);
}

TEST_CASE("focus_selector_in_place writes the selector as a string, never as script")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       carrier;

	ui::focus_selector_in_place("a[title='x'];alert(1)", &carrier);
	const auto js = queued_js(carrier);
	CHECK(js.find(R"('a[title=\'x\'];alert(1)')") != std::string::npos);
}

TEST_CASE("focus_selector_in_place with nothing to focus queues nothing")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       carrier;

	ui::focus_selector_in_place("", &carrier);
	CHECK(queued_js(carrier).find("focus(") == std::string::npos);
}
