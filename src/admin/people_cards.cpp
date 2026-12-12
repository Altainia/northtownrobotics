#include "people_cards.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WImage.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include "widgets/button.hpp"
#include "widgets/icons.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		// What a card holds, the button's and the link's alike: the picture
		// or the placeholder, the name cut to one line with its whole self
		// in a tooltip, and "Not on site" when they are not.
		void fill_card(Wt::WWebWidget* card, Wt::WContainerWidget* inside, Wt::WContainerWidget* slot,
		               const person_card& person)
		{
			card->setId(person.id);
			card->setAttributeValue("aria-label", Wt::WString::fromUTF8(person.accessible_name));
			if(!person.picture.empty())
			{
				// alt="": the card's name says who.
				auto* const picture = inside->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, person.picture}, "");
				picture->setStyleClass("person-card-thumb");
				picture->setAttributeValue("loading", "lazy");
			}
			else
			{
				auto* const blank = inside->addNew<Wt::WContainerWidget>();
				blank->setStyleClass("person-card-thumb person-card-placeholder");
				ui::add_icon(blank, ui::icon::person);
			}
			auto* const name = ui::add_text(inside, person.name, "person-card-name");
			name->setAttributeValue("aria-hidden", "true");
			if(!person.on_site)
			{
				auto* const off = ui::add_text(inside, "Not on site", "person-card-off");
				off->setId(person.id + "-off");
				card->setAttributeValue("aria-describedby", person.id + "-off");
			}
			// The whole name, shown on hover and focus (_icons.scss), never
			// a title attribute; the card's own name already says it. Beside
			// the card, not in it: the card clips what overflows it.
			auto* const tip = ui::add_text(slot, person.name, "icon-tooltip");
			tip->setAttributeValue("aria-hidden", "true");
		}
	} // namespace

	people_drop_bridge::people_drop_bridge()
	{
		setId("people-drop-bridge");
		if(Wt::WApplication::instance()->environment().ajax())
		{
			define_drop_function();
		}
	}

	void people_drop_bridge::define_drop_function()
	{
		Wt::WApplication::instance()->doJavaScript("window.ntrPeopleDrop=function(g,f,t,b){" +
		                                           m_drop.createCall({"g", "f", "t", "b"}) + "};");
	}

	void people_drop_bridge::enableAjax()
	{
		Wt::WContainerWidget::enableAjax();
		define_drop_function();
	}

	void add_people_grid(Wt::WContainerWidget* parent, const std::string& grid_id,
	                     const std::vector<person_card>& cards, const std::function<void(std::size_t index)>& open,
	                     unsigned build)
	{
		// Escape dismisses a card's tooltip, as every other tooltip's.
		ui::detail::require_tooltip_script();
		parent->addNew<ui::scripted_slot>(
		  [grid_id, cards, open, build](Wt::WContainerWidget* slot) {
			  auto* const grid = slot->addNew<Wt::WContainerWidget>();
			  grid->setHtmlTagName("ul");
			  grid->setStyleClass("people-grid");
			  grid->setId(grid_id);
			  grid->setAttributeValue("data-people-grid", Wt::WString::fromUTF8(grid_id));
			  grid->setAttributeValue("data-drag", cards.size() >= 2 ? "on" : "off");
			  grid->setAttributeValue("data-people-build", std::to_string(build));
			  for(std::size_t position = 0; position < cards.size(); ++position)
			  {
				  const auto& person  = cards[position];
				  auto* const slot_li = grid->addNew<Wt::WContainerWidget>();
				  slot_li->setHtmlTagName("li");
				  slot_li->setStyleClass("person-card-slot");
				  auto* const card = ui::add_container_button(slot_li, ui::button_family::tile);
				  card->setAttributeValue("aria-haspopup", "dialog");
				  card->setAttributeValue("data-person-index", std::to_string(position));
				  fill_card(card, card, slot_li, person);
				  card->clicked().connect([open, index = person.index] { open(index); });
			  }
		  },
		  [grid_id, cards](Wt::WContainerWidget* slot) {
			  auto* const grid = slot->addNew<Wt::WContainerWidget>();
			  grid->setHtmlTagName("ul");
			  grid->setStyleClass("people-grid");
			  grid->setId(grid_id);
			  grid->setAttributeValue("data-people-grid", Wt::WString::fromUTF8(grid_id));
			  grid->setAttributeValue("data-drag", "off");
			  for(const auto& person: cards)
			  {
				  auto* const slot_li = grid->addNew<Wt::WContainerWidget>();
				  slot_li->setHtmlTagName("li");
				  slot_li->setStyleClass("person-card-slot");
				  // Without JavaScript: the person's own page.
				  auto* const link = slot_li->addNew<Wt::WAnchor>(ui::page_link(person.page_path));
				  link->setStyleClass("person-card");
				  fill_card(link, link, slot_li, person);
			  }
		  });
	}
} // namespace admin
