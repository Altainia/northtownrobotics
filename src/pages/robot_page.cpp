#include "robot_page.hpp"

#include <Wt/WText.h>

#include <utility>

#include "widgets/asset_image.hpp"
#include "widgets/external_links.hpp"

namespace
{
	void add_prose(Wt::WContainerWidget* parent, const std::string& heading, const std::string& markdown,
	              const std::string& site_url)
	{
		if(markdown.empty())
		{
			return;
		}

		auto* const h = parent->addNew<Wt::WText>(heading);
		h->setInline(false);
		h->setHtmlTagName("h2");

		auto* const body = parent->addNew<Wt::WText>(ui::render_markdown(markdown, site_url), Wt::TextFormat::XHTML);
		body->setInline(false);
		body->setStyleClass("prose");
	}
} // namespace

namespace robots
{
	const std::vector<std::pair<std::string, std::string>>& legacy_redirects()
	{
		// The single source of truth for retired -> modern slugs. main() mounts a
		// 301 for each entry, and legacy_redirect() below searches this same
		// table — one table, so the mounted redirects and the tested lookup can
		// never drift apart.
		static const std::vector<std::pair<std::string, std::string>> table{
		  {"robbie-14", "robbie-2014"},
		  {"guido-15", "guido-2015"},
		  {"tim-16", "tim-2016"},
		  {"dennis-copperbottom-17", "dennis-copperbottom-2017"},
		  {"king-scott-18", "king-scott-2018"},
		  {"tim-v2-19-1", "tim-v2-2019"},
		  {"heckroot-copperbot-20", "heckroot-copperbot-2020"},
		  {"ritter-critter-22", "ritter-critter-2022"},
		  {"win-nguyen-23-1", "win-nguyen-2023"},
		  {"louis-the-xvi-v-24-1", "louis-the-xvi-v-2024"},
		  {"unnamed-robot-25-1", "unnamed-robot-2025"},
		};
		return table;
	}

	std::string legacy_redirect(const std::string& legacy_slug)
	{
		for(const auto& [legacy, modern]: legacy_redirects())
		{
			if(legacy_slug == legacy)
			{
				return modern;
			}
		}
		return {};
	}
} // namespace robots

robot_page::robot_page(const robot_entry& robot, media_db& media, const std::string& site_url)
{
	setStyleClass("section section-robot");

	auto* const heading = addNew<Wt::WText>(robot.name + " (" + std::to_string(robot.year) + ")");
	heading->setInline(false);
	heading->setHtmlTagName("h1");

	if(!robot.season.empty())
	{
		auto* const season = addNew<Wt::WText>(robot.season);
		season->setInline(false);
		season->setStyleClass("robot-season");
	}

	if(!robot.hero_asset_key.empty())
	{
		if(auto hero = make_asset_image(media, robot.hero_asset_key))
		{
			addWidget(std::move(hero));
		}
	}

	add_prose(this, "About", robot.description, site_url);
	add_prose(this, "Specifications", robot.specs, site_url);
	add_prose(this, "Awards", robot.awards, site_url);

	// Gallery images come from media_item rows in the album named for the
	// robot's slug, so no image reference lives in tier 1.
	const auto album = media.load_album(robot.slug);
	if(!album.empty())
	{
		auto* const gallery_heading = addNew<Wt::WText>("Gallery");
		gallery_heading->setInline(false);
		gallery_heading->setHtmlTagName("h2");

		auto* const grid = addNew<Wt::WContainerWidget>();
		grid->setStyleClass("gallery-grid");

		for(const auto& item: album)
		{
			auto image = make_asset_image(media, item.asset_key);
			if(!image)
			{
				continue;
			}
			auto* const figure = grid->addNew<Wt::WContainerWidget>();
			figure->setHtmlTagName("figure");
			figure->addWidget(std::move(image));

			if(!item.caption.empty())
			{
				auto* const caption = figure->addNew<Wt::WText>(item.caption);
				caption->setInline(false);
				caption->setHtmlTagName("figcaption");
			}
		}
	}
}
