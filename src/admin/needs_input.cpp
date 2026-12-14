#include "admin/needs_input.hpp"

#include <format>
#include <numeric>

#include "admin/admin_routes.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_worklists.hpp"
#include "admin/editor_anchors.hpp"
#include "admin/entity_snapshot.hpp"

namespace admin
{
	namespace
	{
		std::string editor_path(screen list, const std::string& tail)
		{
			return std::format("{}/{}", path_for(list), tail);
		}

		void add_hit(std::vector<needs_input_hit>& hits, std::string where, std::string path, const std::string& json,
		             std::string anchor = {})
		{
			if(const auto found = count_needs_input(json); found > 0)
			{
				hits.push_back({.where       = std::move(where),
				                .editor_path = std::move(path),
				                .count       = found,
				                .anchor      = std::move(anchor)});
			}
		}
	} // namespace

	int count_needs_input(std::string_view text)
	{
		int         found = 0;
		std::size_t at    = text.find(needs_input_marker);
		while(at != std::string_view::npos)
		{
			++found;
			at = text.find(needs_input_marker, at + needs_input_marker.size());
		}
		return found;
	}

	std::vector<needs_input_hit> find_needs_input(content_db& content)
	{
		std::vector<needs_input_hit> hits;

		for(const auto& page: content.load_pages(false))
		{
			const auto name = page.title.empty() ? page.slug : page.title;
			const auto path = editor_path(screen::pages, page.slug);

			// The page's own fields: to_json with no sections is exactly them.
			add_hit(hits, "Page: " + name, path, to_json(page_snapshot{.page = page, .sections = {}}),
			        std::string{page_details_anchor});

			// Each section alone: an empty page beside it contributes nothing,
			// so this is the section's own share of the page's export.
			for(const auto& section: content.load_sections(page.id))
			{
				add_hit(hits, std::format("Page: {}, section {}", name, section.ordinal), path,
				        to_json(page_snapshot{.page = page_entry{}, .sections = {section}}), section_anchor(section.id));
			}
		}

		for(const auto& robot: content.load_robots())
		{
			add_hit(hits, std::format("Robot: {} ({})", robot.name, robot.year),
			        editor_path(screen::robots, std::to_string(robot.id)), to_json(robot));
		}

		for(const auto& sponsor: content.load_sponsors_all())
		{
			add_hit(hits, "Sponsor: " + sponsor.name, editor_path(screen::sponsors, std::to_string(sponsor.id)),
			        to_json(sponsor));
		}

		for(const auto& event: content.load_events_all())
		{
			add_hit(hits, "Event: " + event.title, editor_path(screen::events, std::to_string(event.id)),
			        to_json(event));
		}

		return hits;
	}

	std::vector<needs_input_hit> find_needs_input(content_db& content, draft_db& drafts, long long viewer)
	{
		auto hits = find_needs_input(content);
		for(const auto& draft: drafts.all())
		{
			const auto subject = subject_of(draft, content);
			if(!subject.has_value())
			{
				continue;
			}
			if(const auto found = needs_input_in_draft(draft); found > 0)
			{
				const auto copy = viewer == 0 ? std::nullopt : drafts.find_unsaved(viewer, draft.kind, draft.entity_id);
				hits.push_back({.where       = subject->label,
				                .editor_path = subject->editor_path,
				                .count       = found,
				                .in_draft    = true,
				                .anchor      = needs_input_anchor_for(draft, copy)});
			}
		}
		return hits;
	}

	int needs_input_in_draft(const draft_entry& draft)
	{
		// The text an export would write for the item the draft holds, as
		// every live hit is counted; its own text when it will not parse,
		// so a damaged draft's markers are not lost from the count.
		const auto& raw        = draft.payload.snapshot_json;
		const auto  as_written = [&](const auto& parsed) -> std::string {
      return parsed.has_value() ? to_json(*parsed) : raw;
		};
		switch(draft.kind)
		{
		case entity_kind::page:
			return count_needs_input(as_written(page_from_json(raw)));
		case entity_kind::robot:
			return count_needs_input(as_written(robot_from_json(raw)));
		case entity_kind::sponsor:
			return count_needs_input(as_written(sponsor_from_json(raw)));
		case entity_kind::event:
			return count_needs_input(as_written(event_from_json(raw)));
		}
		return count_needs_input(raw);
	}

	std::string needs_input_anchor_for(const draft_entry& draft, const std::optional<unsaved_copy>& viewer_copy)
	{
		if(draft.kind != entity_kind::page)
		{
			return {};
		}
		const auto parsed =
		  page_from_json(viewer_copy.has_value() ? viewer_copy->payload.snapshot_json : draft.payload.snapshot_json);
		if(!parsed.has_value())
		{
			// An unparseable payload has no sections to point at: the top.
			return {};
		}
		for(const auto& section: parsed->sections)
		{
			if(count_needs_input(to_json(page_snapshot{.page = page_entry{}, .sections = {section}})) > 0)
			{
				return section_anchor(section.id);
			}
		}
		if(count_needs_input(to_json(page_snapshot{.page = parsed->page, .sections = {}})) > 0)
		{
			return std::string{page_details_anchor};
		}
		return {};
	}

	int needs_input_total(const std::vector<needs_input_hit>& hits)
	{
		return std::accumulate(hits.begin(), hits.end(), 0,
		                       [](int total, const needs_input_hit& hit) { return total + hit.count; });
	}
} // namespace admin
