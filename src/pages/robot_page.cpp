#include "robot_page.hpp"

#include <Wt/WText.h>

#include <array>
#include <utility>

#include "content/markdown.hpp"
#include "widgets/asset_image.hpp"

namespace
{
	void add_prose(Wt::WContainerWidget* parent, const std::string& heading, const std::string& markdown)
	{
		if(markdown.empty())
		{
			return;
		}

		auto* const h = parent->addNew<Wt::WText>(heading);
		h->setInline(false);
		h->setHtmlTagName("h2");

		auto* const body = parent->addNew<Wt::WText>(content::markdown_to_html(markdown), Wt::TextFormat::XHTML);
		body->setInline(false);
		body->setStyleClass("prose");
	}
} // namespace

namespace robots
{
	std::string legacy_redirect(const std::string& legacy_slug)
	{
		static constexpr std::array<std::pair<std::string_view, std::string_view>, 11> table{{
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
		}};

		for(const auto& [legacy, modern]: table)
		{
			if(legacy_slug == legacy)
			{
				return std::string{modern};
			}
		}
		return {};
	}

	const std::vector<std::pair<std::string, std::string>>& legacy_redirects()
	{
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
} // namespace robots

robot_page::robot_page(const robot_entry& robot, media_db& media)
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
		addWidget(make_asset_image(media, robot.hero_asset_key));
	}

	add_prose(this, "About", robot.description);
	add_prose(this, "Specifications", robot.specs);
	add_prose(this, "Awards", robot.awards);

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
			auto* const figure = grid->addNew<Wt::WContainerWidget>();
			figure->setHtmlTagName("figure");
			figure->addWidget(make_asset_image(media, item.asset_key));

			if(!item.caption.empty())
			{
				auto* const caption = figure->addNew<Wt::WText>(item.caption);
				caption->setInline(false);
				caption->setHtmlTagName("figcaption");
			}
		}
	}
}
