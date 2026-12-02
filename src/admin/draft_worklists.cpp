#include "admin/draft_worklists.hpp"

#include <algorithm>
#include <iterator>
#include <set>
#include <tuple>

#include "admin/draft_db.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/needs_input.hpp"
#include "admin/page_editor.hpp"
#include "auth/user_db.hpp"
#include "content/content_db.hpp"
#include "content/section_types.hpp"
#include "media/tray_db.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	namespace
	{
		void sort_references(std::vector<image_reference>& refs)
		{
			std::ranges::stable_sort(refs, [](const image_reference& a, const image_reference& b)
			                         { return std::tie(a.key, a.label) < std::tie(b.key, b.label); });
		}

		// The image keys one draft uses: its snapshot's image sections (its
		// raw placements alone when the snapshot will not parse), each
		// placement, and each photo an album change adds. A removal is not
		// a use: the draft takes that photo away.
		std::set<std::string> keys_of(const draft_entry& draft)
		{
			std::set<std::string> keys;
			if(const auto snap = page_from_json(draft.payload.snapshot_json); snap.has_value())
			{
				for(const auto& section: snap->sections)
				{
					if(!section.asset_key.empty() && content::section_asset_key_is_image(section.type))
					{
						keys.insert(section.asset_key);
					}
				}
			}
			for(const auto& placement: draft.payload.placements)
			{
				if(!placement.key.empty())
				{
					keys.insert(placement.key);
				}
			}
			for(const auto& change: draft.payload.album_changes)
			{
				if(change.add && !change.key.empty())
				{
					keys.insert(change.key);
				}
			}
			return keys;
		}
	} // namespace

	std::vector<image_reference> collect_draft_references(draft_db& drafts, content_db& content, media::tray_db& tray)
	{
		std::set<std::string> in_tray;
		for(const auto& photo: tray.list())
		{
			in_tray.insert(photo.key);
		}

		std::vector<image_reference> refs;
		for(const auto& draft: drafts.all())
		{
			if(draft.kind != entity_kind::page)
			{
				continue;
			}
			const auto page = content.find_page_by_id(draft.entity_id);
			if(!page.has_value())
			{
				// A draft of a page deleted meanwhile is deleted with it; one
				// left behind shows nothing anywhere.
				continue;
			}
			const auto title = draft_title(draft, *page);
			for(const auto& key: keys_of(draft))
			{
				if(in_tray.contains(key))
				{
					continue;
				}
				refs.push_back({.kind      = reference_kind::draft,
				                .key       = key,
				                .label     = draft_label(title),
				                .view_path = editor_path(page->slug),
				                .owner_id  = page->id,
				                .draft_of  = title});
			}
		}
		sort_references(refs);
		return refs;
	}

	std::vector<std::string> drafts_using(const std::vector<image_reference>& refs, const std::string& key)
	{
		std::vector<std::string> titles;
		for(const auto& ref: refs)
		{
			if(ref.kind == reference_kind::draft && ref.key == key)
			{
				titles.push_back(ref.draft_of);
			}
		}
		return titles;
	}

	std::vector<image_reference> live_references(const std::vector<image_reference>& refs)
	{
		std::vector<image_reference> live;
		std::ranges::copy_if(refs, std::back_inserter(live),
		                     [](const image_reference& ref) { return ref.kind != reference_kind::draft; });
		return live;
	}

	std::vector<image_reference> collect_image_references(const render_context& ctx, const media::manifest_document& doc)
	{
		auto refs = collect_image_references(ctx.content, doc);
		auto more = collect_draft_references(ctx.drafts, ctx.content, ctx.tray);
		refs.insert(refs.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
		sort_references(refs);
		return refs;
	}

	std::vector<missing_image> current_missing_images(const render_context& ctx)
	{
		const auto loaded = ctx.manifest.load();
		if(loaded.parse_failed)
		{
			return {};
		}
		return find_missing_images(collect_image_references(ctx, loaded.document), loaded.document);
	}

	std::vector<draft_row> collect_draft_rows(const render_context& ctx)
	{
		std::vector<draft_row> rows;
		for(const auto& draft: ctx.drafts.all())
		{
			if(draft.kind != entity_kind::page)
			{
				continue;
			}
			const auto page = ctx.content.find_page_by_id(draft.entity_id);
			if(!page.has_value())
			{
				continue;
			}
			std::set<std::string> tray_keys;
			for(const auto& placement: draft.payload.placements)
			{
				if(placement.from_tray)
				{
					tray_keys.insert(placement.key);
				}
			}
			rows.push_back({.page_id     = page->id,
			                .title       = draft_title(draft, *page),
			                .editor_path = editor_path(page->slug),
			                .live        = page->published,
			                .saved_by    = auth::display_name_for(ctx.users, draft.saved_by),
			                .saved_at    = draft.saved_at,
			                .tray_photos = static_cast<int>(tray_keys.size()),
			                .needs_input = needs_input_in_draft(draft)});
		}
		return rows;
	}
} // namespace admin
