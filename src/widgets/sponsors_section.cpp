#include "sponsors_section.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include "asset_image.hpp"
#include "content/section_types.hpp"
#include "external_links.hpp"

namespace
{
	bool has_real_link(const std::string& url)
	{
		return !url.empty() && !url.starts_with("NEEDS-INPUT");
	}
} // namespace

std::unique_ptr<Wt::WWidget> make_sponsors_section(const section_entry& section, content_db& content, media_db& media,
                                                      const std::string& site_url)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-sponsors");

	if(!section.heading.empty())
	{
		auto* const heading = container->addNew<Wt::WText>(section.heading);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

	// The tiers, in display order, from the one list the admin editor's tier
	// picker also reads. A Sponsor whose tier matches none of these renders
	// nowhere, so the two must not be able to disagree.
	for(const auto tier: content::sponsor_tiers)
	{
		auto* const tier_heading = container->addNew<Wt::WText>(std::string{tier});
		tier_heading->setInline(false);
		tier_heading->setHtmlTagName("h3");

		const auto tier_sponsors = content.load_sponsors_by_tier(std::string{tier});
		if(tier_sponsors.empty())
		{
			auto* const empty = container->addNew<Wt::WText>("No sponsors listed yet.");
			empty->setInline(false);
			empty->setStyleClass("empty-state");
			continue;
		}

		auto* const grid = container->addNew<Wt::WContainerWidget>();
		grid->setStyleClass("sponsor-grid");

		for(const auto& sponsor: tier_sponsors)
		{
			auto* const card = grid->addNew<Wt::WContainerWidget>();
			card->setStyleClass("sponsor-card");

			if(!sponsor.logo_asset_key.empty())
			{
				card->addWidget(make_asset_image(media, sponsor.logo_asset_key));
			}

			if(has_real_link(sponsor.url))
			{
				auto* const link = card->addNew<Wt::WAnchor>(Wt::WLink{sponsor.url});
				link->setInline(false);
				// Before mark_external: setStyleClass replaces the whole class
				// attribute, and mark_external's "external-link" must survive it.
				link->setStyleClass("sponsor-name");
				ui::mark_external(link, sponsor.name, site_url);
			}
			else
			{
				auto* const name = card->addNew<Wt::WText>(sponsor.name);
				name->setInline(false);
				name->setStyleClass("sponsor-name");
			}
		}
	}

	return container;
}
