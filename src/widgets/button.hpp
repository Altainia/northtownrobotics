#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WInteractWidget.h>
#include <Wt/WPushButton.h>

#include <memory>
#include <string_view>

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
	Wt::WPushButton* add_button(Wt::WContainerWidget* parent, std::string_view label, button_kind kind, std::string_view id = {},
	                            button_size size = button_size::normal);

	std::unique_ptr<Wt::WPushButton> make_button(std::string_view label, button_kind kind, std::string_view id = {},
	                                             button_size size = button_size::normal);

	// For a WAnchor drawn as a button, or a button built elsewhere.
	void style_as_button(Wt::WInteractWidget* widget, button_kind kind, button_size size = button_size::normal);

	// Removes the other kinds' classes and adds this one.
	void set_button_kind(Wt::WInteractWidget* widget, button_kind kind);

	// "button button-primary", plus " button-small" when small. Used only inside
	// button.cpp; exposed for the test.
	std::string_view button_classes(button_kind kind, button_size size = button_size::normal);
} // namespace ui
