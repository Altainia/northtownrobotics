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
} // namespace ui
