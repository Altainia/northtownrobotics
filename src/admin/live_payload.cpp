#include "admin/live_payload.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "admin/album_state.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_item.hpp"
#include "content/content_db.hpp"
#include "content/section_types.hpp"
#include "media/manifest_writer.hpp"

namespace admin
{
	namespace
	{
		// Each album in `names` as it is live, a state whose base and photos
		// are both the album; none when the image list does not read (every
		// album would read as empty).
		std::vector<album_state> live_albums(const render_context& ctx, const std::vector<std::string>& names)
		{
			std::vector<album_state> out;
			if(names.empty())
			{
				return out;
			}
			const auto loaded = ctx.manifest.load();
			if(loaded.parse_failed)
			{
				return out;
			}
			for(const auto& name: names)
			{
				auto photos = album_photos_of(loaded.document.media_items, name);
				out.push_back(album_state{.album = name, .base = photos, .photos = photos});
			}
			return out;
		}

		std::optional<draft_payload> page_payload(const render_context& ctx, long long id)
		{
			const auto page = ctx.content.find_page_by_id(id);
			if(!page.has_value())
			{
				return std::nullopt;
			}
			// What the page editor's checks and its base read: the live page
			// and its sections.
			const page_draft_base base{.page_id = id, .live_sections = ctx.content.load_sections(id)};
			const page_snapshot   snap{*page, base.live_sections};

			draft_payload out;
			out.snapshot_json = to_draft_json(snap);
			out.placements    = with_live_words(ctx, {}, page_image_places(snap));
			std::vector<std::string> albums;
			for(const auto& section: snap.sections)
			{
				if(section.type == "gallery" && !section.asset_key.empty() &&
				   !std::ranges::contains(albums, section.asset_key))
				{
					albums.push_back(section.asset_key);
				}
			}
			out.album_states = live_albums(ctx, albums);
			return out;
		}

		template<typename Entry>
		std::optional<draft_payload> item_payload(const render_context& ctx, long long id)
		{
			using traits    = item_traits<Entry>;
			const auto live = traits::find(ctx.content, id);
			if(!live.has_value())
			{
				return std::nullopt;
			}
			// What the item editor's checks and its base read: the live row.
			const item_draft_base<Entry> base{.live = *live};

			draft_payload out;
			out.snapshot_json = to_json(base.live);
			out.placements    = with_live_words(ctx, {}, item_image_places(base.live));
			if constexpr(std::is_same_v<Entry, robot_entry>)
			{
				// A robot's gallery is the album its slug names.
				out.album_states = live_albums(ctx, {base.live.slug});
			}
			return out;
		}
	} // namespace

	std::optional<draft_payload> live_payload(const render_context& ctx, entity_kind kind, long long id)
	{
		switch(kind)
		{
		case entity_kind::page:
			return page_payload(ctx, id);
		case entity_kind::robot:
			return item_payload<robot_entry>(ctx, id);
		case entity_kind::sponsor:
			return item_payload<sponsor_entry>(ctx, id);
		case entity_kind::event:
			return item_payload<event_entry>(ctx, id);
		}
		return std::nullopt;
	}
} // namespace admin
