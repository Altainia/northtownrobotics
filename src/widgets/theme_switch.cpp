#include "theme_switch.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>

#include <array>

#include "ui_text.hpp"

namespace
{
	struct option
	{
		theme::choice    value;
		std::string_view label;
	};

	// The order is the specification's: Dark · Auto · Light.
	constexpr std::array<option, 3> options{{
	  {theme::choice::dark, "Dark"},
	  {theme::choice::auto_, "Auto"},
	  {theme::choice::light, "Light"},
	}};

	// Every anchor in the switch carrying data-theme-choice, in order.
	void for_each_link(Wt::WContainerWidget* container, auto&& visit)
	{
		for(auto* const child: container->children())
		{
			if(auto* const anchor = dynamic_cast<Wt::WAnchor*>(child))
			{
				if(!anchor->attributeValue("data-theme-choice").empty())
				{
					visit(anchor);
				}
			}
			else if(auto* const inner = dynamic_cast<Wt::WContainerWidget*>(child))
			{
				for_each_link(inner, visit);
			}
		}
	}
} // namespace

namespace ui
{
	std::unique_ptr<Wt::WContainerWidget> make_theme_switch(theme::choice current, const std::string& return_path)
	{
		auto root = std::make_unique<Wt::WContainerWidget>();
		root->setHtmlTagName("nav");
		root->setStyleClass("theme-switch");
		// Named by the visible label rather than a second, hidden copy of the
		// same word, so what a screen reader announces is what is on screen.
		root->setAttributeValue("aria-labelledby", "theme-switch-label");

		auto* const label = add_text(root.get(), "Theme", "theme-switch-label");
		label->setId("theme-switch-label");

		auto* const list = root->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		for(const auto& [value, text]: options)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");

			// A URL link, not InternalPath: Wt must neither rewrite the href
			// nor intercept the click. Without JavaScript the browser follows
			// it to the resource; with JavaScript theme.js takes it over.
			auto* const link = item->addNew<Wt::WAnchor>(Wt::WLink{theme::switch_href(value, return_path)});
			set_plain_text(link, text);
			link->setAttributeValue("data-theme-choice", std::string{theme::choice_name(value)});
			// "false", not "": see site_shell::set_active.
			link->setAttributeValue("aria-current", value == current ? "true" : "false");
		}
		return root;
	}

	void set_theme_return(Wt::WContainerWidget* theme_switch, const std::string& return_path)
	{
		for_each_link(theme_switch, [&](Wt::WAnchor* link) {
			const auto choice = theme::parse_choice(link->attributeValue("data-theme-choice").toUTF8());
			if(choice.has_value())
			{
				link->setLink(Wt::WLink{theme::switch_href(*choice, return_path)});
			}
		});
	}
} // namespace ui
