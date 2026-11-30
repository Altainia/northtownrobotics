#include "widgets/button.hpp"

#include "widgets/ui_text.hpp"

#include <Wt/WString.h>

namespace ui
{
	namespace
	{
		constexpr std::string_view kind_class(button_kind kind)
		{
			switch(kind)
			{
				case button_kind::primary: return "button-primary";
				case button_kind::secondary: return "button-secondary";
				case button_kind::destructive: return "button-destructive";
			}
			return "button-secondary";
		}

		constexpr button_kind all_kinds[] = {button_kind::primary, button_kind::secondary, button_kind::destructive};
	} // namespace

	std::string_view button_classes(button_kind kind, button_size size)
	{
		switch(kind)
		{
			case button_kind::primary:
				return size == button_size::small ? "button button-primary button-small" : "button button-primary";
			case button_kind::secondary:
				return size == button_size::small ? "button button-secondary button-small" : "button button-secondary";
			case button_kind::destructive:
				return size == button_size::small ? "button button-destructive button-small" : "button button-destructive";
		}
		return "button button-secondary";
	}

	void style_as_button(Wt::WInteractWidget* widget, button_kind kind, button_size size)
	{
		widget->addStyleClass(Wt::WString::fromUTF8(std::string{button_classes(kind, size)}));
	}

	void set_button_kind(Wt::WInteractWidget* widget, button_kind kind)
	{
		for(const auto other : all_kinds)
		{
			if(other != kind)
			{
				widget->removeStyleClass(Wt::WString::fromUTF8(std::string{kind_class(other)}));
			}
		}
		widget->addStyleClass("button");
		widget->addStyleClass(Wt::WString::fromUTF8(std::string{kind_class(kind)}));
	}

	std::unique_ptr<Wt::WPushButton> make_button(std::string_view label, button_kind kind, std::string_view id, button_size size)
	{
		auto button = std::make_unique<Wt::WPushButton>();
		set_plain_text(button.get(), label);
		if(!id.empty())
		{
			button->setId(std::string{id});
		}
		style_as_button(button.get(), kind, size);
		return button;
	}

	Wt::WPushButton* add_button(Wt::WContainerWidget* parent, std::string_view label, button_kind kind, std::string_view id,
	                            button_size size)
	{
		return parent->addWidget(make_button(label, kind, id, size));
	}

	std::string_view family_classes(button_family family)
	{
		switch(family)
		{
		case button_family::tab_underline:
			return "tab-button tab-button-underline";
		case button_family::tab_folder:
			return "tab-button tab-button-folder";
		case button_family::toggle:
			return "toggle-button";
		case button_family::toggle_header:
			return "toggle-button toggle-button-header";
		case button_family::text:
			return "text-button";
		case button_family::text_danger:
			return "text-button text-button-danger";
		case button_family::add_link:
			return "add-link-button";
		case button_family::option:
			return "option-button";
		}
		return "text-button";
	}

	void style_as_family(Wt::WInteractWidget* widget, button_family family)
	{
		widget->addStyleClass(Wt::WString::fromUTF8(std::string{family_classes(family)}));
	}

	Wt::WPushButton* add_family_button(Wt::WContainerWidget* parent, std::string_view label, button_family family, std::string_view id)
	{
		auto* const button = parent->addNew<Wt::WPushButton>();
		set_plain_text(button, label);
		if(!id.empty())
		{
			button->setId(std::string{id});
		}
		style_as_family(button, family);
		return button;
	}

	void style_as_filter_chip(Wt::WAnchor* anchor, bool current)
	{
		anchor->addStyleClass("filter-chip");
		if(current)
		{
			anchor->addStyleClass("is-current");
		}
	}

	Wt::WPushButton* add_menu_item(Wt::WContainerWidget* parent, std::string_view label, std::string_view id)
	{
		auto* const button = parent->addNew<Wt::WPushButton>();
		set_plain_text(button, label);
		if(!id.empty())
		{
			button->setId(std::string{id});
		}
		button->addStyleClass("menu-item");
		return button;
	}

	void style_as_menu_item(Wt::WAnchor* anchor)
	{
		anchor->addStyleClass("menu-item");
	}

	void mute_icon_button(Wt::WPushButton* button)
	{
		button->addStyleClass("icon-button-muted");
	}
} // namespace ui
