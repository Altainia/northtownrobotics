#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WPushButton.h>

#include <catch2/catch_test_macros.hpp>

#include "widgets/button.hpp"

// ui::add_button and friends: the one place a button's kind classes are spelled.
TEST_CASE("each kind and size writes its classes", "[button]")
{
	CHECK(ui::button_classes(ui::button_kind::primary) == "button button-primary");
	CHECK(ui::button_classes(ui::button_kind::secondary) == "button button-secondary");
	CHECK(ui::button_classes(ui::button_kind::destructive) == "button button-destructive");
	CHECK(ui::button_classes(ui::button_kind::primary, ui::button_size::small) ==
	      "button button-primary button-small");
	CHECK(ui::button_classes(ui::button_kind::secondary, ui::button_size::small) ==
	      "button button-secondary button-small");
	CHECK(ui::button_classes(ui::button_kind::destructive, ui::button_size::small) ==
	      "button button-destructive button-small");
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

TEST_CASE("a label is text, never markup", "[button]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	auto* button = ui::add_button(&container, "<b>x</b>", ui::button_kind::primary);
	CHECK(button->textFormat() == Wt::TextFormat::Plain);
}

// The control families: a chip, a menu item, a tab... each a look of its own,
// defined once in _buttons.scss and spelled only in button.cpp.
TEST_CASE("style_as_filter_chip marks the current chip", "[button][family]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	auto* current = container.addNew<Wt::WAnchor>();
	ui::style_as_filter_chip(current, true);
	CHECK(current->hasStyleClass("filter-chip"));
	CHECK(current->hasStyleClass("is-current"));

	auto* other = container.addNew<Wt::WAnchor>();
	other->setStyleClass("accounts-chip");
	ui::style_as_filter_chip(other, false);
	CHECK(other->hasStyleClass("filter-chip"));
	CHECK_FALSE(other->hasStyleClass("is-current"));
	CHECK(other->hasStyleClass("accounts-chip"));
}

TEST_CASE("add_menu_item gives a menu item", "[button][family]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	auto* item = ui::add_menu_item(&container, "Done", "move-done");
	CHECK(item->hasStyleClass("menu-item"));
	CHECK_FALSE(item->hasStyleClass("button"));
	CHECK(item->text().toUTF8() == "Done");
	CHECK(item->textFormat() == Wt::TextFormat::Plain);
	CHECK(item->id() == "move-done");
}

TEST_CASE("add_family_button gives each family its classes", "[button][family]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	auto* add = ui::add_family_button(&container, "Add", ui::button_family::add_link, "board-add-todo");
	CHECK(add->hasStyleClass("add-link-button"));
	CHECK(add->text().toUTF8() == "Add");
	CHECK(add->id() == "board-add-todo");
	CHECK_FALSE(add->hasStyleClass("button"));

	CHECK(ui::family_classes(ui::button_family::tab_underline) == "tab-button tab-button-underline");
	CHECK(ui::family_classes(ui::button_family::tab_folder) == "tab-button tab-button-folder");
	CHECK(ui::family_classes(ui::button_family::toggle) == "toggle-button");
	CHECK(ui::family_classes(ui::button_family::toggle_header) == "toggle-button toggle-button-header");
	CHECK(ui::family_classes(ui::button_family::text_danger) == "text-button text-button-danger");
	CHECK(ui::family_classes(ui::button_family::add_link) == "add-link-button");
	CHECK(ui::family_classes(ui::button_family::option) == "option-button");
	CHECK(ui::family_classes(ui::button_family::tile) == "tile-button");

	auto* link = container.addNew<Wt::WAnchor>();
	link->setStyleClass("tasks-settings-delete");
	ui::style_as_family(link, ui::button_family::text_danger);
	CHECK(link->hasStyleClass("text-button"));
	CHECK(link->hasStyleClass("text-button-danger"));
	CHECK(link->hasStyleClass("tasks-settings-delete"));
}

// A joined pair (the documents form's All / None): one group, two secondary
// buttons of the same size sharing a border, the look in _buttons.scss.
TEST_CASE("add_button_pair is one named group of two secondary buttons", "[button][family]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	const auto [first, second] = ui::add_button_pair(&container, "Select roles", "All", "None", "documents-roles");
	REQUIRE(first != nullptr);
	REQUIRE(second != nullptr);
	CHECK(first->id() == "documents-roles-first");
	CHECK(second->id() == "documents-roles-second");
	CHECK(first->text().toUTF8() == "All");
	CHECK(second->text().toUTF8() == "None");
	CHECK(first->textFormat() == Wt::TextFormat::Plain);
	CHECK(first->parent() == second->parent());
	auto* const group = dynamic_cast<Wt::WContainerWidget*>(first->parent());
	REQUIRE(group != nullptr);
	CHECK(group->parent() == &container);
	CHECK(group->count() == 2);
	CHECK(group->attributeValue("role") == "group");
	CHECK(group->attributeValue("aria-label") == "Select roles");
	CHECK(group->hasStyleClass("button-pair"));
	for(auto* const b: {first, second})
	{
		CHECK(b->hasStyleClass("button"));
		CHECK(b->hasStyleClass("button-secondary"));
		CHECK_FALSE(b->hasStyleClass("button-small"));
	}
}

TEST_CASE("add_container_button gives a button tag holding children", "[button][family]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	auto* tile = ui::add_container_button(&container, ui::button_family::tile);
	tile->addStyleClass("picker-tile");
	CHECK(tile->htmlTagName() == "button");
	CHECK(tile->attributeValue("type") == "button");
	CHECK(tile->hasStyleClass("tile-button"));
	CHECK(tile->hasStyleClass("picker-tile"));
	CHECK_FALSE(tile->hasStyleClass("button"));
}

TEST_CASE("mute_icon_button adds the muted modifier", "[button][family]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	auto* button = container.addNew<Wt::WPushButton>();
	button->setStyleClass("icon-button");
	ui::mute_icon_button(button);
	CHECK(button->hasStyleClass("icon-button"));
	CHECK(button->hasStyleClass("icon-button-muted"));
}

TEST_CASE("set_button_label shows one word and hides the rest from sight only", "[button]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       container;

	auto* button = ui::add_button(&container, "x", ui::button_kind::secondary, "b");
	ui::set_button_label(button, "Allow", "drafting <site> & more");
	const auto text = button->text().toUTF8();
	CHECK(text.starts_with("Allow"));
	CHECK(text.find("visually-hidden") != std::string::npos);
	CHECK(text.find("drafting &lt;site&gt; &amp; more") != std::string::npos);
	CHECK(text.find("<site>") == std::string::npos);
	CHECK(button->textFormat() == Wt::TextFormat::XHTML);
}
