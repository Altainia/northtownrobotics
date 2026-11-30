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

			auto logo = sponsor.logo_asset_key.empty() ? nullptr : make_asset_image(media, sponsor.logo_asset_key);
			if(logo)
			{
				// The plaque is a fixed light ground in both themes, so a logo
				// with a transparent background looks the way its owner drew it
				// on a dark page too (resources/scss/_sections.scss). Any later
				// screen that shows a logo reuses this class.
				auto* const plaque = card->addNew<Wt::WContainerWidget>();
				plaque->setStyleClass("sponsor-logo-plaque");
				plaque->addWidget(std::move(logo));
			}

			if(has_real_link(sponsor.url))
			{
				auto* const link = card->addNew<Wt::WAnchor>(Wt::WLink{sponsor.url});
				link->setInline(false);
				// addStyleClass, so the order against mark_external cannot
				// matter: setStyleClass would drop its "external-link".
				link->addStyleClass("sponsor-name");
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
