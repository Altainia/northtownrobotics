#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPasswordEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "widgets/form_field.hpp"
#include "widgets/icons.hpp"

// add_password_field: the WPasswordEdit, and the Show/Hide toggle that stands
// in for Wt's pointer-only reveal button. The claim page and sign-in form
// tests check that those screens USE this helper; these check what it does.

namespace
{
	// The eye-off is the only drawing with this stroke (see test_icons.cpp).
	const std::string slash = R"(d="m2 2 20 20")";

	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// The rendered element opened by `tag` that carries `id`, whatever order
	// Wt writes its attributes in (it pretty-prints across several lines).
	std::string element(const std::string& html, const std::string& tag, const std::string& id)
	{
		const auto at = html.find("id=\"" + id + "\"");
		if(at == std::string::npos)
		{
			return {};
		}
		const auto open  = html.rfind("<" + tag, at);
		const auto close = html.find('>', at);
		if(open == std::string::npos || close == std::string::npos)
		{
			return {};
		}
		return html.substr(open, close - open + 1);
	}

	bool has(const std::string& haystack, const std::string& needle)
	{
		return haystack.find(needle) != std::string::npos;
	}

	Wt::WWidget* find_by_id(Wt::WWidget* widget, const std::string& id)
	{
		if(widget->id() == id)
		{
			return widget;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_by_id(container->widget(i), id))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	struct fixture
	{
		Wt::Test::WTestEnvironment env;
		Wt::WApplication           app{env};
		Wt::WContainerWidget       form;
		form_field                 field;
		Wt::WPushButton*           toggle{nullptr};

		// WTestEnvironment is an Ajax session by default, which is the state
		// a scripted visitor's page is in once Wt's bootstrap has upgraded it.
		fixture():
		  field{add_password_field(&form, "pw", "Password", "current-password", true)},
		  toggle{dynamic_cast<Wt::WPushButton*>(find_by_id(&form, "pw-toggle"))}
		{
		}
	};
} // namespace

TEST_CASE("a password field is a WPasswordEdit that starts hidden", "[form_field]")
{
	fixture     f;
	auto* const edit = dynamic_cast<Wt::WPasswordEdit*>(f.field.control);
	REQUIRE(edit != nullptr);
	CHECK_FALSE(edit->isTextVisible());

	const auto input = element(render(f.form), "input", "pw");
	REQUIRE_FALSE(input.empty());
	CHECK(has(input, R"(type="password")"));
	CHECK(has(input, R"(autocomplete="current-password")"));
	CHECK(has(input, R"(required="required")"));
}

TEST_CASE("a password field's toggle is a real button, directly after the input", "[form_field]")
{
	// Wt's own reveal button is a background image inside the input that only
	// a pointer can press. This one must be keyboard-reachable and named.
	fixture f;
	REQUIRE(f.toggle != nullptr);
	// An eye icon whose accessible name is visually hidden text.
	CHECK(has(f.toggle->styleClass().toUTF8(), "icon-button"));
	{
		const auto html = render(f.form);
		CHECK(has(html, R"(class="visually-hidden">Show password<)"));
		CHECK_FALSE(has(html, slash));
	}
	CHECK(f.toggle->attributeValue("aria-controls").toUTF8() == "pw");

	// The toggle's holder is the input's next sibling in the .field group.
	auto* const group = dynamic_cast<Wt::WContainerWidget*>(f.field.control->parent());
	REQUIRE(group != nullptr);
	const int after = group->indexOf(f.field.control) + 1;
	REQUIRE(after < group->count());
	CHECK(find_by_id(group->widget(after), "pw-toggle") == f.toggle);

	// type="button": inside a <form> a bare <button> submits it, and showing
	// the password must never also send it.
	const auto button = element(render(f.form), "button", "pw-toggle");
	REQUIRE_FALSE(button.empty());
	CHECK(has(button, R"(type="button")"));
}

TEST_CASE("pressing the toggle shows the password, and pressing it again hides it", "[form_field]")
{
	fixture f;
	REQUIRE(f.toggle != nullptr);
	auto* const edit = dynamic_cast<Wt::WPasswordEdit*>(f.field.control);
	REQUIRE(edit != nullptr);

	f.toggle->clicked().emit(Wt::WMouseEvent{});
	CHECK(edit->isTextVisible());
	{
		const auto html = render(f.form);
		CHECK(has(html, R"(class="visually-hidden">Hide password<)"));
		CHECK_FALSE(has(html, "Show password"));
		CHECK(has(html, slash));
	}
	CHECK(has(element(render(f.form), "input", "pw"), R"(type="text")"));

	f.toggle->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(edit->isTextVisible());
	CHECK(has(render(f.form), R"(class="visually-hidden">Show password<)"));
	CHECK_FALSE(has(render(f.form), slash));
	CHECK(has(element(render(f.form), "input", "pw"), R"(type="password")"));
}

TEST_CASE("a password field carries no Wt validator tooltip, required or not", "[form_field]")
{
	// WPasswordValidator is mandatory by default and would title the input
	// "This field cannot be empty" beside this project's own error element.
	for(const bool required: {true, false})
	{
		Wt::Test::WTestEnvironment env;
		Wt::WApplication           app{env};
		Wt::WContainerWidget       form;
		add_password_field(&form, "pw", "Password", "new-password", required);

		const auto input = element(render(form), "input", "pw");
		INFO("required=" << required << "\n" << input);
		REQUIRE_FALSE(input.empty());
		CHECK_FALSE(has(input, "cannot be empty"));
		CHECK(has(input, R"(required="required")") == required);
	}
}

TEST_CASE("without JavaScript, a password field renders no toggle at all", "[form_field]")
{
	// With scripting off Wt renders a clicked-connected <button> as a SUBMIT
	// button, and one placed after the input would become the form's default
	// button: Enter in the username field would toggle the password instead
	// of signing in. So until Wt upgrades the page, there is no toggle.
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication     app{env};
	Wt::WContainerWidget form;
	const auto           field = add_password_field(&form, "pw", "Password", "current-password", true);

	CHECK(find_by_id(&form, "pw-toggle") == nullptr);
	const auto html = render(form);
	CHECK_FALSE(has(html, "pw-toggle"));
	CHECK_FALSE(has(html, "Show password"));
	// The field itself is unaffected.
	CHECK(has(element(html, "input", "pw"), R"(type="password")"));
}

// Wt renders a WLabel with an inline white-space:nowrap unless word wrap is
// turned on, and a long label then runs out of its form: the attachment
// review's removal reason label ran ~400px past its warning box at 1280px,
// in both themes. Every add_form_field label wraps.
TEST_CASE("add_form_field's label wraps rather than overflowing its form")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	Wt::WContainerWidget parent;
	add_form_field(&parent, "long-field",
	               "A label long enough that it must wrap at a narrow width rather than run out of its box",
	               std::make_unique<Wt::WLineEdit>(), false);

	const auto html = render(parent);
	CHECK(has(html, "A label long enough"));
	CHECK_FALSE(has(html, "nowrap"));
}
