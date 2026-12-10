#include "alumni_section.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include "asset_image.hpp"
#include "content/needs_input.hpp"
#include "widgets/section_heading.hpp"
#include "widgets/ui_text.hpp"

std::unique_ptr<Wt::WWidget> make_alumni_section(const section_entry& section, media_db& media)
{
	live_images live{media};
	return make_alumni_section(section, media, live);
}

std::unique_ptr<Wt::WWidget> make_alumni_section(const section_entry& section, media_db& media,
                                                 image_source& images)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-alumni");

	const bool has_heading = ui::add_section_heading(container.get(), section);

	// published_only: an entry is shown only with that person's consent.
	// A person's name identifies them: one whose name is blank or a marker
	// is not listed.
	auto people = media.load_alumni(true);
	std::erase_if(people, [](const alumni_entry& person) { return !content::is_shown_text(person.name); });
	if(people.empty())
	{
		auto* const empty = container->addNew<Wt::WText>("Our alumni list is being put together. Check back soon.");
		empty->setInline(false);
		empty->setStyleClass("empty-state");
		return container;
	}

	auto* const grid = container->addNew<Wt::WContainerWidget>();
	grid->setStyleClass("alumni-grid");

	for(const auto& person: people)
	{
		auto* const card = grid->addNew<Wt::WContainerWidget>();
		card->setStyleClass("alumni-card");

		if(!person.asset_key.empty())
		{
			if(auto photo = make_asset_image(images, person.asset_key, person.words))
			{
				card->addWidget(std::move(photo));
			}
		}

		ui::add_heading(card, ui::child_heading_tag(has_heading), person.name);

		if(person.grad_year > 0)
		{
			auto* const year = card->addNew<Wt::WText>("Class of " + std::to_string(person.grad_year));
			year->setInline(false);
			year->setStyleClass("alumni-year");
		}

		if(content::is_shown_text(person.team_role))
		{
			auto* const role = card->addNew<Wt::WText>();
			// Plain, before the text: stored text a person typed, shown as
			// typed, never as markup (ui_text.hpp).
			ui::set_plain_text(role, person.team_role);
			role->setInline(false);
			role->setStyleClass("alumni-role");
		}

		if(content::is_shown_text(person.note))
		{
			auto* const note = card->addNew<Wt::WText>();
			ui::set_plain_text(note, person.note);
			note->setInline(false);
		}
	}

	return container;
}
