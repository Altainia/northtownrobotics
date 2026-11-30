#include "alumni_section.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include "asset_image.hpp"

std::unique_ptr<Wt::WWidget> make_alumni_section(const section_entry& section, media_db& media)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-alumni");

	if(!section.heading.empty())
	{
		auto* const heading = container->addNew<Wt::WText>(section.heading);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

	// published_only: an entry is shown only with that person's consent.
	const auto people = media.load_alumni(true);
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
			if(auto photo = make_asset_image(media, person.asset_key))
			{
				card->addWidget(std::move(photo));
			}
		}

		auto* const name = card->addNew<Wt::WText>(person.name);
		name->setInline(false);
		name->setHtmlTagName("h3");

		if(person.grad_year > 0)
		{
			auto* const year = card->addNew<Wt::WText>("Class of " + std::to_string(person.grad_year));
			year->setInline(false);
			year->setStyleClass("alumni-year");
		}

		if(!person.team_role.empty())
		{
			auto* const role = card->addNew<Wt::WText>(person.team_role);
			role->setInline(false);
			role->setStyleClass("alumni-role");
		}

		if(!person.note.empty())
		{
			auto* const note = card->addNew<Wt::WText>(person.note);
			note->setInline(false);
		}
	}

	return container;
}
