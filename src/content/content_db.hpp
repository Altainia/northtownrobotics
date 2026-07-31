#pragma once

#include <Wt/Dbo/Session.h>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "event.hpp"
#include "page.hpp"
#include "robot.hpp"
#include "sponsor.hpp"

class content_db
{
public:
	explicit content_db(const std::string& db_path);

	long long add_page(const page_entry& e);
	long long add_section(const section_entry& e);

	std::vector<page_entry>    load_pages(bool published_only);
	std::optional<page_entry>  find_page(const std::string& slug);
	std::vector<section_entry> load_sections(long long page_id);
	std::size_t                page_count();

	long long add_robot(const robot_entry& e);
	long long add_sponsor(const sponsor_entry& e);
	long long add_event(const event_entry& e);

	std::vector<robot_entry>   load_robots(); // newest year first
	std::optional<robot_entry> find_robot(const std::string& slug);
	std::vector<sponsor_entry> load_sponsors_by_tier(const std::string& tier);

	// Events with starts_at >= now, soonest first. Backs /upcoming-events.
	std::vector<event_entry> load_upcoming_events(const Wt::WDateTime& now);

	// (season, events) newest season first, events chronological within a
	// season. Backs /schedule, which retains past events.
	std::vector<std::pair<int, std::vector<event_entry>>> load_events_by_season();

	// Every non-empty asset key mentioned by tier 1 content, sorted and
	// de-duplicated. Paired with media::find_unresolved to detect fixtures
	// pointing at images the media store does not provide.
	std::vector<std::string> referenced_asset_keys();

private:
	Wt::Dbo::Session m_dbo;
};
