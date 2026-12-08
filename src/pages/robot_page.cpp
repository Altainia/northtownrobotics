#include "robot_page.hpp"

#include <Wt/WText.h>

#include <memory>
#include <utility>
#include <vector>

#include "content/needs_input.hpp"
#include "widgets/asset_image.hpp"
#include "widgets/external_links.hpp"
#include "widgets/ui_text.hpp"
#include "paths.hpp"

namespace
{
	void add_prose(Wt::WContainerWidget* parent, const std::string& heading, const std::string& markdown,
	              const std::string& site_url)
	{
		// Blank or a NEEDS-INPUT marker: no heading and no body.
		if(!content::is_shown_text(markdown))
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
		// paths::legacy_robot_paths is the single source of truth for retired
		// -> modern slugs: main() mounts a 301 for each entry, legacy_redirect()
		// below searches it, and paths::reserved_slugs keeps a page from
		// taking one.
		static const std::vector<std::pair<std::string, std::string>> table = []
		{
			std::vector<std::pair<std::string, std::string>> out;
			for(const auto& [retired, modern]: paths::legacy_robot_paths)
			{
				out.emplace_back(retired, modern);
			}
			return out;
		}();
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

robot_page::robot_page(const robot_entry& robot, image_source& images, const std::string& site_url)
{
	setStyleClass("section section-robot");

	auto* const heading = addNew<Wt::WText>();
	// Plain, before the text: stored text a person typed, shown as
	// typed, never as markup (ui_text.hpp).
	ui::set_plain_text(heading, robot.name + " (" + std::to_string(robot.year) + ")");
	heading->setInline(false);
	heading->setHtmlTagName("h1");

	if(content::is_shown_text(robot.season))
	{
		auto* const season = addNew<Wt::WText>();
		ui::set_plain_text(season, robot.season);
		season->setInline(false);
		season->setStyleClass("robot-season");
	}

	if(!robot.hero_asset_key.empty())
	{
		images.begin_item("robot-hero");
		if(auto hero = make_asset_image(images, robot.hero_asset_key, images.words_for({.kind = media::place_kind::robot, .id = robot.id}, robot.hero_asset_key)))
		{
			addWidget(std::move(hero));
		}
	}

	add_prose(this, "About", robot.description, site_url);
	add_prose(this, "Specifications", robot.specs, site_url);
	add_prose(this, "Awards", robot.awards, site_url);

	// Gallery images come from media_item rows in the album named for the
	// robot's slug, so no image reference lives in tier 1.
	std::vector<std::pair<std::unique_ptr<Wt::WWidget>, std::string>> photos;
	for(const auto& item: images.load_album(robot.slug))
	{
		if(auto image = make_asset_image(images, item.asset_key, item.words))
		{
			photos.emplace_back(std::move(image), item.caption);
		}
	}
	// Only photos that resolve, and no "Gallery" heading over none.
	if(photos.empty())
	{
		return;
	}

	auto* const gallery_heading = addNew<Wt::WText>("Gallery");
	gallery_heading->setInline(false);
	gallery_heading->setHtmlTagName("h2");

	auto* const grid = addNew<Wt::WContainerWidget>();
	grid->setStyleClass("gallery-grid");

	for(auto& [image, caption]: photos)
	{
		auto* const figure = grid->addNew<Wt::WContainerWidget>();
		figure->setHtmlTagName("figure");
		figure->addWidget(std::move(image));

		if(content::is_shown_text(caption))
		{
			ui::add_tagged(figure, "figcaption", caption);
		}
	}
}
