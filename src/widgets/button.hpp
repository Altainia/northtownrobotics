#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WInteractWidget.h>
#include <Wt/WPushButton.h>

#include <memory>
#include <string_view>
#include <utility>

// The one place a button's kind classes are spelled. Every button on the site
// is built through these, so "button button-primary" is written in exactly one
// .cpp. Classes are added with addStyleClass, so a caller's own class (a layout
// or e2e hook) added before or after survives.
namespace ui
{
	enum class button_kind
	{
		primary,
		secondary,
		destructive
	};

	enum class button_size
	{
		normal,
		small
	};

	// A button with a plain-text label. An empty id sets none.
	Wt::WPushButton* add_button(Wt::WContainerWidget* parent, std::string_view label, button_kind kind,
	                            std::string_view id = {}, button_size size = button_size::normal);

	std::unique_ptr<Wt::WPushButton> make_button(std::string_view label, button_kind kind, std::string_view id = {},
	                                             button_size size = button_size::normal);

	// A button whose visible label is `shown` and whose accessible name is
	// `shown + " " + hidden_rest` (the rest is a .visually-hidden span). Both
	// are HTML-encoded; the text format is XHTML, never UnsafeXHTML.
	void set_button_label(Wt::WPushButton* button, std::string_view shown, std::string_view hidden_rest);

	// The same for a link drawn as a button (the no-JavaScript twin of a short
	// button): the same words, the same full name.
	void set_link_label(Wt::WAnchor* link, std::string_view shown, std::string_view hidden_rest);

	// For a WAnchor drawn as a button, or a button built elsewhere.
	void style_as_button(Wt::WInteractWidget* widget, button_kind kind, button_size size = button_size::normal);

	// "button button-primary", plus " button-small" when small. Used only inside
	// button.cpp; exposed for the test.
	std::string_view button_classes(button_kind kind, button_size size = button_size::normal);

	// The control families: looks that are not button kinds (a chip is not a
	// small secondary button). Each is defined once in _buttons.scss, keeps
	// its own shape, and is spelled only here. One value per look, so a
	// modifier is never added at a call site.
	enum class button_family
	{
		tab_underline, // the image picker's tabs: a bar under the selected one
		tab_folder,    // Write / Preview: the selected tab joins the panel below
		toggle,        // the task page's "Details" on a phone
		toggle_header, // the header's Menu, with its outline
		text_danger,   // words, underlined, no box, in the danger role (Board settings' Delete…)
		add_link,      // "+ Add to <column>": a link's look on a column
		option,        // one match in a list of choices (an assignee)
		tile           // a picture and its words, pressed to pick (the image picker)
	};

	// A filter chip (the board's, the timeline's, Accounts' roles): a link,
	// with is-current on the one in force. The caller sets aria-current.
	void style_as_filter_chip(Wt::WAnchor* anchor, bool current);

	// An entry in a small menu (a card's move menu, the task page's "⋯").
	Wt::WPushButton* add_menu_item(Wt::WContainerWidget* parent, std::string_view label, std::string_view id = {});

	// A button of one family, with a plain-text label. An empty id sets none.
	Wt::WPushButton* add_family_button(Wt::WContainerWidget* parent, std::string_view label, button_family family,
	                                   std::string_view id = {});

	// A <button type="button"> that holds other widgets (a picture and its
	// words), for a family whose control is more than a label: the image
	// picker's tiles. The only place a container is given the button tag.
	Wt::WContainerWidget* add_container_button(Wt::WContainerWidget* parent, button_family family);

	// For a link drawn as a family's control (a no-JavaScript fallback).
	void style_as_family(Wt::WInteractWidget* widget, button_family family);

	// An icon button (ui::add_icon_button) in the quieter look a card's "⋯"
	// takes: an outline only when hovered or open.
	void mute_icon_button(Wt::WPushButton* button);

	// A joined pair: two secondary buttons of the same size sharing one border
	// (the shared edge drawn once, the outer corners rounded), in a
	// role="group" container named by `group_label`. Ids `<id_prefix>-first`
	// and `<id_prefix>-second`. The look is _buttons.scss's .button-pair; give
	// neither button a class of its own (a data attribute for a script is fine).
	std::pair<Wt::WPushButton*, Wt::WPushButton*> add_button_pair(Wt::WContainerWidget* parent,
	                                                              std::string_view      group_label,
	                                                              std::string_view first, std::string_view second,
	                                                              std::string_view id_prefix);

	// A family's classes. Used only inside button.cpp; exposed for the test.
	std::string_view family_classes(button_family family);
} // namespace ui
