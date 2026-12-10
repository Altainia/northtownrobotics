#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "contact/contact_db.hpp"
#include "contact/contact_guard.hpp"
#include "widgets/contact_form_section.hpp"
#include "widgets/form_field.hpp"

namespace
{
	// Depth-first search for the first widget carrying the given style class.
	Wt::WWidget* find_by_style_class(Wt::WWidget* widget, const std::string& style_class)
	{
		if(widget->hasStyleClass(style_class))
		{
			return widget;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_by_style_class(container->widget(i), style_class))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	// Depth-first search for the first descendant of a given concrete type.
	Wt::WLineEdit* find_line_edit(Wt::WWidget* widget)
	{
		if(auto* const edit = dynamic_cast<Wt::WLineEdit*>(widget))
		{
			return edit;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_line_edit(container->widget(i)))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	section_entry contact_section()
	{
		section_entry section;
		section.type    = "contact_form";
		section.heading = "Contact us";
		return section;
	}
} // namespace

TEST_CASE("the error summary and live region default to plain text")
{
	// A class-level guard, not an instance one: every caller passes a fixed
	// string today, so this defends the default itself. WText sanitises
	// inside setText() against the format current at that moment, so a caller
	// who sets text before format escapes nothing -- an ordering this branch
	// got wrong four times. With the default here, getting it wrong requires
	// asking for XHTML on purpose.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	Wt::WContainerWidget parent;
	auto* const          summary = add_error_summary(&parent, "probe-summary");
	auto* const          live    = add_live_region(&parent);

	REQUIRE(summary != nullptr);
	REQUIRE(live != nullptr);
	CHECK(summary->textFormat() == Wt::TextFormat::Plain);
	CHECK(live->textFormat() == Wt::TextFormat::Plain);

	// And it actually escapes: markup arriving from a future caller is text.
	summary->setText(Wt::WString::fromUTF8("<script>alert(1)</script>"));
	live->setText(Wt::WString::fromUTF8("<b>bold</b>"));
	CHECK(summary->text().toUTF8() == "<script>alert(1)</script>");
	CHECK(live->text().toUTF8() == "<b>bold</b>");
}

TEST_CASE("the honeypot field is hidden from assistive technology, not just from sight")
{
	// A screen reader user must never be asked to fill in a trap field. The
	// wrapper carries aria-hidden so AT skips it entirely, and the input itself
	// is pulled out of the tab order — CSS alone (position: absolute, off-screen)
	// hides it visually but says nothing to AT or to keyboard-only navigation.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	contact_db            db{":memory:"};
	contact::rate_limiter limiter{5};

	const auto widget = make_contact_form_section(contact_section(), db, limiter, "203.0.113.10");

	auto* const honeypot_group = find_by_style_class(widget.get(), "honeypot");
	REQUIRE(honeypot_group != nullptr);
	REQUIRE(honeypot_group->attributeValue("aria-hidden").toUTF8() == "true");

	auto* const honeypot_input = find_line_edit(honeypot_group);
	REQUIRE(honeypot_input != nullptr);
	REQUIRE(honeypot_input->attributeValue("tabindex").toUTF8() == "-1");
}

TEST_CASE("a NEEDS-INPUT heading is not drawn, and a real one is plain text")
{
	// Every other section drops a marker heading through add_section_heading;
	// this one drew its own h2 and showed "NEEDS-INPUT: …" to visitors
	// (review #33).
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	contact_db            db{":memory:"};
	contact::rate_limiter limiter{5};

	const auto render = [&](const std::string& heading) {
		auto section             = contact_section();
		section.heading          = heading;
		const auto        widget = make_contact_form_section(section, db, limiter, "203.0.113.10");
		std::stringstream out;
		widget->htmlText(out);
		return out.str();
	};

	const auto marked = render("NEEDS-INPUT: confirm wording");
	CHECK(marked.find("NEEDS-INPUT") == std::string::npos);
	CHECK(marked.find("<h2") == std::string::npos);

	const auto real = render("Write <b>to</b> us");
	CHECK(real.find("<h2") != std::string::npos);
	CHECK(real.find("<b>") == std::string::npos);
}
