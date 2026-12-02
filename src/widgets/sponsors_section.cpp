#include "sponsors_section.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <string>
#include <tuple>
#include <vector>

#include "asset_image.hpp"
#include "content/needs_input.hpp"
#include "content/section_types.hpp"
#include "external_links.hpp"
#include "links.hpp"
#include "widgets/section_heading.hpp"
#include "widgets/ui_text.hpp"

namespace
{
	// A url that is blank, a NEEDS-INPUT marker, or not a web address is no
	// link: the sponsor's name is drawn as text instead. A stored
	// "javascript:" href would run on this site's origin when clicked, and a
	// bare "acme.com" resolves against this site; the editor no longer saves
	// either (links::website_from), and this covers what was saved before.
	bool has_real_link(const std::string& url) { return content::is_shown_text(url) && links::is_web_address(url); }
} // namespace

std::unique_ptr<Wt::WWidget> make_sponsors_section(const section_entry& section, content_db& content, media_db& media,
                                                      const std::string& site_url)
{
	live_images live{media};
	return make_sponsors_section(section, content, live, site_url);
}

std::unique_ptr<Wt::WWidget> make_sponsors_section(const section_entry& section, content_db& content,
                                                      image_source& images, const std::string& site_url,
                                                      std::optional<sponsor_entry> replacement)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-sponsors");

	const bool has_heading = ui::add_section_heading(container.get(), section);

	// The tiers, in display order, from the one list the admin editor's tier
	// picker also reads. A Sponsor whose tier matches none of these renders
	// nowhere, so the two must not be able to disagree.
	for(const auto tier: content::sponsor_tiers)
	{
		ui::add_heading(container.get(), ui::child_heading_tag(has_heading), tier);

		// A sponsor's name identifies it: one named with a marker is not listed.
		auto tier_sponsors = content.load_sponsors_by_tier(std::string{tier});
		if(replacement.has_value())
		{
			// Out of whichever tier it was listed in, into the one it names,
			// in load_sponsors_by_tier's order (sort_order, then name).
			std::erase_if(tier_sponsors, [&replacement](const sponsor_entry& sponsor) { return sponsor.id == replacement->id; });
			if(replacement->tier == tier)
			{
				const auto at = std::ranges::find_if(tier_sponsors, [&replacement](const sponsor_entry& sponsor)
				                                     {
					                                     return std::tie(sponsor.sort_order, sponsor.name)
					                                            > std::tie(replacement->sort_order, replacement->name);
				                                     });
				tier_sponsors.insert(at, *replacement);
			}
		}
		std::erase_if(tier_sponsors, [](const sponsor_entry& sponsor) { return !content::is_shown_text(sponsor.name); });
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

			// The placement its editor writes, for the sponsor being
			// previewed only: another sponsor showing the same logo is not
			// the draft's, and keeps the image list's words.
			images.begin_item(!replacement.has_value() || sponsor.id == replacement->id ? "sponsor-logo" : "");
			auto logo = sponsor.logo_asset_key.empty() ? nullptr : make_asset_image(images, sponsor.logo_asset_key);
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
				auto* const name = card->addNew<Wt::WText>();
				// Plain, before the text: stored text a person typed, shown as
				// typed, never as markup (ui_text.hpp).
				ui::set_plain_text(name, sponsor.name);
				name->setInline(false);
				name->setStyleClass("sponsor-name");
			}
		}
	}

	return container;
}
