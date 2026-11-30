#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WPushButton.h>

#include <catch2/catch_test_macros.hpp>

#include "widgets/button.hpp"

// ui::add_button and friends: the one place a button's kind classes are spelled.
TEST_CASE("each kind writes its two classes", "[button]")
{
	CHECK(ui::button_classes(ui::button_kind::primary) == "button button-primary");
	CHECK(ui::button_classes(ui::button_kind::secondary) == "button button-secondary");
	CHECK(ui::button_classes(ui::button_kind::destructive) == "button button-destructive");
	CHECK(ui::button_classes(ui::button_kind::secondary, ui::button_size::small) == "button button-secondary button-small");
}

TEST_CASE("add_button sets the label, the id and the kind", "[button]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	auto* button = ui::add_button(&container, "Save", ui::button_kind::primary, "save");
	CHECK(button->text().toUTF8() == "Save");
	CHECK(button->id() == "save");
	CHECK(button->hasStyleClass("button"));
	CHECK(button->hasStyleClass("button-primary"));
	CHECK_FALSE(button->hasStyleClass("button-secondary"));

	auto made = ui::make_button("Go", ui::button_kind::secondary, {}, ui::button_size::small);
	CHECK(made->hasStyleClass("button-secondary"));
	CHECK(made->hasStyleClass("button-small"));
}

TEST_CASE("a caller's class survives", "[button]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	auto* button = ui::add_button(&container, "Manage", ui::button_kind::secondary);
	button->addStyleClass("account-manage-button");
	CHECK(button->hasStyleClass("account-manage-button"));
	CHECK(button->hasStyleClass("button-secondary"));

	auto* anchor = container.addNew<Wt::WAnchor>();
	anchor->addStyleClass("account-site-admin");
	ui::style_as_button(anchor, ui::button_kind::primary);
	CHECK(anchor->hasStyleClass("account-site-admin"));
	CHECK(anchor->hasStyleClass("button"));
	CHECK(anchor->hasStyleClass("button-primary"));
}

TEST_CASE("set_button_kind swaps the kind and nothing else", "[button]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	auto* button = ui::add_button(&container, "x", ui::button_kind::secondary);
	button->addStyleClass("custom");
	ui::set_button_kind(button, ui::button_kind::primary);
	CHECK(button->hasStyleClass("button-primary"));
	CHECK_FALSE(button->hasStyleClass("button-secondary"));
	CHECK(button->hasStyleClass("button"));
	CHECK(button->hasStyleClass("custom"));
}

TEST_CASE("a label is text, never markup", "[button]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	auto* button = ui::add_button(&container, "<b>x</b>", ui::button_kind::primary);
	CHECK(button->textFormat() == Wt::TextFormat::Plain);
}
