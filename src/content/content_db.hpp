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

	// ── Writes ────────────────────────────────────────────────────────────
	// Every one matches on the entry's `id` and returns false when no row
	// has it — an update must never turn into an insert, or a stale editor
	// tab resurrects a page a coach deleted.
	bool update_page(const page_entry& e);
	bool update_section(const section_entry& e);
	bool update_robot(const robot_entry& e);
	bool update_sponsor(const sponsor_entry& e);
	bool update_event(const event_entry& e);

	// delete_page cascades to the page's sections: nothing loads a section
	// except through its page, so an orphan is invisible until an id is
	// reused and it reappears under someone else's page.
	bool delete_page(long long page_id);
	bool delete_section(long long section_id);
	bool delete_robot(long long robot_id);
	bool delete_sponsor(long long sponsor_id);
	bool delete_event(long long event_id);

	// Rewrite this page's section ordinals to 1..n in their current order.
	// Called after a delete or a reorder, because the editor asks a coach to
	// type an ordinal and gaps make that arithmetic behave unpredictably.
	void renumber_sections(long long page_id);

	// ── Reads the editors need ────────────────────────────────────────────
	std::optional<page_entry>    find_page_by_id(long long id);
	std::optional<robot_entry>   find_robot_by_id(long long id);
	std::optional<sponsor_entry> find_sponsor_by_id(long long id);
	std::optional<event_entry>   find_event_by_id(long long id);

	// Every sponsor, ordered by tier then sort_order. load_sponsors_by_tier
	// would silently omit a sponsor whose tier is a typo — which is exactly
	// the row someone opened the editor to fix.
	std::vector<sponsor_entry> load_sponsors_all();

	// Every event, newest first. Deliberately unlike load_upcoming_events:
	// a past event must stay editable after it passes.
	std::vector<event_entry> load_events_all();

private:
	Wt::Dbo::Session m_dbo;
};
