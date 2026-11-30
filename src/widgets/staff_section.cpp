#include "staff_section.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>

#include "asset_image.hpp"
#include "widgets/icons.hpp"
#include "widgets/ui_text.hpp"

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

	// Coaches' own grid: centered, each column 200 to 240px, so one coach or
	// five sit in the middle of the page rather than at its left.
	auto* const grid = container->addNew<Wt::WContainerWidget>();
	grid->setStyleClass("staff-grid");

	// An empty frame is only worth drawing beside a photo: with no photo in
	// the section there is no row of names to line up, only blank blocks.
	// A key that names nothing counts as no key: only a photo that resolves
	// makes a row worth levelling.
	const auto resolves = [&media](const staff_entry& person) {
		return !person.asset_key.empty() && resolve_image(media, person.asset_key).resolved;
	};
	const bool any_photo = std::ranges::any_of(people, resolves);

	for(const auto& person: people)
	{
		auto* const card = grid->addNew<Wt::WContainerWidget>();
		card->setStyleClass("staff-card");

		// Before the name, in one 4:5 frame whatever shape was uploaded
		// (.staff-photo: object-fit cover, cropped from the top, where faces
		// are), so the names and roles of a row of cards line up. A key naming
		// nothing is treated as no key (make_asset_image logs it and returns
		// null). No photo renders an empty frame, hidden from assistive
		// technology because it shows nothing, but only when another coach in
		// the section has a photo that resolves: it is there only to keep the
		// row level. With no photo anywhere, the card starts at the name.
		auto photo = person.asset_key.empty() ? nullptr : make_asset_image(media, person.asset_key);
		if(photo)
		{
			photo->addStyleClass("staff-photo");
			card->addWidget(std::move(photo));
		}
		else if(any_photo)
		{
			auto* const frame = card->addNew<Wt::WContainerWidget>();
			frame->setStyleClass("staff-photo staff-photo-none");
			frame->setAttributeValue("aria-hidden", "true");
		}

		ui::add_heading(card, "h3", person.name);

		if(!person.role.empty())
		{
			ui::add_block(card, person.role, "staff-role");
		}

		if(!person.email.empty())
		{
			// Words a person can read and tap, with the envelope beside them;
			// the address is the link's target and never its text, because a
			// long address ran past a card on a narrow screen.
			auto* const link = card->addNew<Wt::WAnchor>(Wt::WLink{"mailto:" + person.email});
			link->setStyleClass("staff-email");
			ui::add_icon(link, ui::icon::envelope);
			ui::add_text(link, "Email " + person.name);
		}
	}

	return container;
}
