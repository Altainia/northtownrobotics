#include "sponsors_section.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <array>

#include "asset_image.hpp"

namespace
{
	// The three tiers the design spec records, in display order. Sponsors
	// carry their tier as free text in tier 1 fixtures (content/sponsors.json),
	// so this fixed list — not a value read from the database — is what
	// guarantees the order and guarantees every tier's heading renders even
	// when that tier currently has no sponsors.
	constexpr std::array<const char*, 3> tiers{"Business", "Foundations", "Education"};

	bool has_real_link(const std::string& url)
	{
		return !url.empty() && !url.starts_with("NEEDS-INPUT");
	}
} // namespace

std::unique_ptr<Wt::WWidget> make_sponsors_section(const section_entry& section, content_db& content, media_db& media)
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

	for(const auto* const tier: tiers)
	{
		auto* const tier_heading = container->addNew<Wt::WText>(tier);
		tier_heading->setInline(false);
		tier_heading->setHtmlTagName("h3");

		const auto tier_sponsors = content.load_sponsors_by_tier(tier);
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
				auto* const link = card->addNew<Wt::WAnchor>(Wt::WLink{sponsor.url}, sponsor.name);
				link->setInline(false);
				link->setStyleClass("sponsor-name");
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
