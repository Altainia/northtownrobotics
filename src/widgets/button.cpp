#include "widgets/button.hpp"

#include <Wt/Utils.h>
#include <Wt/WString.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "widgets/ui_text.hpp"

namespace ui
{
	namespace
	{
		constexpr std::string_view kind_class(button_kind kind)
		{
			switch(kind)
			{
			case button_kind::primary:
				return "button-primary";
			case button_kind::secondary:
				return "button-secondary";
			case button_kind::destructive:
				return "button-destructive";
			}
			std::unreachable();
		}
	} // namespace

	std::string_view button_classes(button_kind kind, button_size size)
	{
		// Each class name is written once, in kind_class. The six combinations
		// (three kinds, two sizes) are built from it on first use and found by
		// their kind and size, so the table never depends on the enum's order.
		struct entry
		{
			button_kind kind;
			button_size size;
			std::string classes;
		};
		static const auto table = [] {
			std::vector<entry> out;
			for(const auto k: {button_kind::primary, button_kind::secondary, button_kind::destructive})
			{
				for(const auto z: {button_size::normal, button_size::small})
				{
					std::string classes{"button "};
					classes += kind_class(k);
					if(z == button_size::small)
					{
						classes += " button-small";
					}
					out.push_back({k, z, std::move(classes)});
				}
			}
			return out;
		}();
		const auto found =
		  std::ranges::find_if(table, [&](const entry& e) { return e.kind == kind && e.size == size; });
		return found->classes;
	}

	void style_as_button(Wt::WInteractWidget* widget, button_kind kind, button_size size)
	{
		widget->addStyleClass(Wt::WString::fromUTF8(std::string{button_classes(kind, size)}));
	}

	std::unique_ptr<Wt::WPushButton> make_button(std::string_view label, button_kind kind, std::string_view id,
	                                             button_size size)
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

	Wt::WPushButton* add_button(Wt::WContainerWidget* parent, std::string_view label, button_kind kind,
	                            std::string_view id, button_size size)
	{
		return parent->addWidget(make_button(label, kind, id, size));
	}

	namespace
	{
		// The visible word, then the rest of the name for a screen reader.
		Wt::WString short_label(std::string_view shown, std::string_view hidden_rest)
		{
			return Wt::WString::fromUTF8(Wt::Utils::htmlEncode(std::string{shown}) +
			                             "<span class=\"visually-hidden\"> " +
			                             Wt::Utils::htmlEncode(std::string{hidden_rest}) + "</span>");
		}
	} // namespace

	void set_button_label(Wt::WPushButton* button, std::string_view shown, std::string_view hidden_rest)
	{
		button->setTextFormat(Wt::TextFormat::XHTML);
		button->setText(short_label(shown, hidden_rest));
	}

	void set_link_label(Wt::WAnchor* link, std::string_view shown, std::string_view hidden_rest)
	{
		link->setTextFormat(Wt::TextFormat::XHTML);
		link->setText(short_label(shown, hidden_rest));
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
		case button_family::text_danger:
			return "text-button text-button-danger";
		case button_family::add_link:
			return "add-link-button";
		case button_family::option:
			return "option-button";
		case button_family::tile:
			return "tile-button";
		}
		std::unreachable();
	}

	void style_as_family(Wt::WInteractWidget* widget, button_family family)
	{
		widget->addStyleClass(Wt::WString::fromUTF8(std::string{family_classes(family)}));
	}

	Wt::WContainerWidget* add_container_button(Wt::WContainerWidget* parent, button_family family)
	{
		auto* const button = parent->addNew<Wt::WContainerWidget>();
		button->setHtmlTagName("button");
		button->setAttributeValue("type", "button");
		style_as_family(button, family);
		return button;
	}

	Wt::WPushButton* add_family_button(Wt::WContainerWidget* parent, std::string_view label, button_family family,
	                                   std::string_view id)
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

	std::pair<Wt::WPushButton*, Wt::WPushButton*> add_button_pair(Wt::WContainerWidget* parent,
	                                                              std::string_view      group_label,
	                                                              std::string_view first, std::string_view second,
	                                                              std::string_view id_prefix)
	{
		auto* const group = parent->addNew<Wt::WContainerWidget>();
		group->setStyleClass("button-pair");
		group->setAttributeValue("role", "group");
		group->setAttributeValue("aria-label", Wt::WString::fromUTF8(std::string{group_label}));
		const std::string prefix{id_prefix};
		auto* const       a = add_button(group, first, button_kind::secondary, prefix + "-first");
		auto* const       b = add_button(group, second, button_kind::secondary, prefix + "-second");
		return {a, b};
	}

	void mute_icon_button(Wt::WPushButton* button)
	{
		button->addStyleClass("icon-button-muted");
	}
} // namespace ui
