#include "staff_section.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include "asset_image.hpp"
#include "widgets/icons.hpp"

std::unique_ptr<Wt::WWidget> make_staff_section(const section_entry& section, media_db& media)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-staff");

	if(!section.heading.empty())
	{
		auto* const heading = container->addNew<Wt::WText>(section.heading);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

	// published_only: an entry is shown only with that person's consent.
	const auto people = media.load_staff(true);
	if(people.empty())
	{
		auto* const empty = container->addNew<Wt::WText>("Our coaching staff list is being put together. Check back soon.");
		empty->setInline(false);
		empty->setStyleClass("empty-state");
		return container;
	}

	// Same grid and card classes the alumni section uses, so both card lists
	// share one layout, photo sizing included, even though alumni has no
	// email.
	auto* const grid = container->addNew<Wt::WContainerWidget>();
	grid->setStyleClass("alumni-grid");

	for(const auto& person: people)
	{
		auto* const card = grid->addNew<Wt::WContainerWidget>();
		card->setStyleClass("alumni-card staff-card");

		// Before the name, as on an alumni card. A key naming nothing listed
		// renders the accessible placeholder; no key renders nothing.
		if(!person.asset_key.empty())
		{
			card->addWidget(make_asset_image(media, person.asset_key));
		}

		auto* const name = card->addNew<Wt::WText>(person.name);
		name->setInline(false);
		name->setHtmlTagName("h3");

		if(!person.role.empty())
		{
			auto* const role = card->addNew<Wt::WText>(person.role);
			role->setInline(false);
			role->setStyleClass("alumni-role");
		}

		if(!person.email.empty())
		{
			// An envelope, not the address as text: a long address in a card on
			// a narrow screen ran past the card. The address is the tooltip.
			auto* const link =
			  ui::add_icon_link(card, Wt::WLink{"mailto:" + person.email}, ui::icon::envelope, "Email " + person.name, person.email);
			link->addStyleClass("staff-email");
		}
	}

	return container;
}
