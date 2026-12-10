#include "staff_section.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>

#include "asset_image.hpp"
#include "content/needs_input.hpp"
#include "widgets/section_heading.hpp"
#include "widgets/icons.hpp"
#include "widgets/ui_text.hpp"

std::unique_ptr<Wt::WWidget> make_staff_section(const section_entry& section, media_db& media)
{
	live_images live{media};
	return make_staff_section(section, media, live);
}

std::unique_ptr<Wt::WWidget> make_staff_section(const section_entry& section, media_db& media,
                                                image_source& images)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-staff");

	const bool has_heading = ui::add_section_heading(container.get(), section);

	// published_only: an entry is shown only with that person's consent.
	// A person's name identifies them: one whose name is blank or a marker
	// is not listed.
	auto people = media.load_staff(true);
	std::erase_if(people, [](const staff_entry& person) { return !content::is_shown_text(person.name); });
	if(people.empty())
	{
		auto* const empty =
		  container->addNew<Wt::WText>("Our coaching staff list is being put together. Check back soon.");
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
	// A key that names nothing counts as no key, and so does a photo the
	// coach's entry has no words for: only a photo that is drawn makes a row
	// worth levelling.
	const auto resolves = [&images](const staff_entry& person) {
		return !person.asset_key.empty() && resolve_image(images, person.asset_key, person.words).resolved;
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
		// null), and so is a photo with no words for this coach. No photo
		// renders an empty frame, hidden from assistive technology because it
		// shows nothing, but only when another coach in the section has a photo
		// that is drawn: it is there only to keep the row level. With no photo anywhere, the card starts at the name.
		auto photo = person.asset_key.empty() ? nullptr : make_asset_image(images, person.asset_key, person.words);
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

		ui::add_heading(card, ui::child_heading_tag(has_heading), person.name);

		if(content::is_shown_text(person.role))
		{
			ui::add_block(card, person.role, "staff-role");
		}

		if(content::is_shown_text(person.email))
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
