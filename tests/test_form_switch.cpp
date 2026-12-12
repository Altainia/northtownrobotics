#include <Wt/Http/Request.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>
#include <vector>

#include "widgets/form_switch.hpp"

// ui::form_switch: a form_checkbox announced as a switch. The markup is read
// back through the widget's DOM the way the browser would receive it.
namespace
{
	std::string render(Wt::WContainerWidget* root)
	{
		// The whole page as Wt writes it for a first render.
		std::stringstream out;
		root->htmlText(out);
		return out.str();
	}

	template<typename Box>
	struct probe_of: Box
	{
		void post(const Wt::Http::ParameterValues& values)
		{
			const std::vector<Wt::Http::UploadedFile> no_files{};
			this->setFormData(typename Box::FormData{values, no_files});
		}
		void rendered() { this->propagateRenderOk(true); }
	};
	using probe = probe_of<ui::form_switch>;
}

TEST_CASE("form_switch: add_switch draws a checkbox with role switch, its class and its state", "[form_switch]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auto* const on  = ui::add_switch(app.root(), "sw-on", "Notify me", true);
	auto* const off = ui::add_switch(app.root(), "sw-off", "Other", false);
	CHECK(on->isChecked());
	CHECK_FALSE(off->isChecked());
	CHECK(on->id() != off->id());
	CHECK(on->attributeValue("role").toUTF8() == "switch");
	CHECK(on->id() == "sw-on");
	CHECK(on->hasStyleClass("form-switch"));
	CHECK(off->hasStyleClass("form-switch"));
}

TEST_CASE("form_switch: the label names the switch and holds plain text", "[form_switch]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	ui::add_switch(app.root(), "sw-name", "Show <b>read</b> ones", false);
	const auto html = render(app.root());
	CHECK(html.find("for=\"sw-name\"") != std::string::npos);
	CHECK(html.find("Show &lt;b&gt;read&lt;/b&gt; ones") != std::string::npos);
	CHECK(html.find("switch-row") != std::string::npos);
	CHECK(html.find("type=\"checkbox\"") != std::string::npos);
	CHECK(html.find("role=\"switch\"") != std::string::npos);
}

TEST_CASE("form_switch: without JavaScript, a switch left out of the post reads off", "[form_switch]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	auto* const sw = app.root()->addNew<probe>();
	sw->setChecked(true);
	sw->rendered();
	sw->post({});
	CHECK_FALSE(sw->isChecked());
}

TEST_CASE("form_switch: without JavaScript, a switch posted on stays on", "[form_switch]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	auto* const sw = app.root()->addNew<probe>();
	sw->rendered();
	sw->post({"on"});
	CHECK(sw->isChecked());
}
