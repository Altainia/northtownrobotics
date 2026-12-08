#include "admin/robot_album.hpp"

#include <algorithm>

#include "media/manifest_writer.hpp"

namespace admin
{
	namespace
	{
		bool album_has_photos(const media::manifest_document& document, const std::string& album)
		{
			return std::ranges::any_of(document.media_items, [&album](const auto& item) { return item.album == album; });
		}
	} // namespace

	std::string robot_album_move_refusal(const render_context& ctx, const std::string& from, const std::string& to)
	{
		if(from == to)
		{
			return {};
		}
		const auto loaded = ctx.manifest.load();
		if(loaded.parse_failed)
		{
			return "The image list (media/manifest.json) could not be read, so the robot's photos could not be moved "
			       "to the new slug. Fix the image list on Media first.";
		}
		if(album_has_photos(loaded.document, to) && album_has_photos(loaded.document, from))
		{
			return "Photos are already filed under '" + to +
			       "', so this robot's photos cannot move there. Choose another slug, or move those photos to another "
			       "album on Media first.";
		}
		return {};
	}

	std::string move_robot_album(const render_context& ctx, const std::string& from, const std::string& to)
	{
		if(from == to)
		{
			return {};
		}
		// From the load to the save: see manifest_writer::hold_writes.
		const auto held   = ctx.manifest.hold_writes();
		auto       loaded = ctx.manifest.load();
		const auto stayed = "The robot's photos stayed in the album '" + from +
		                    "', so its page shows no gallery until they are moved to '" + to + "' on Media";
		if(loaded.parse_failed)
		{
			return stayed + ": the image list could not be read.";
		}
		std::size_t moved = 0;
		for(auto& item: loaded.document.media_items)
		{
			if(item.album == from)
			{
				item.album = to;
				++moved;
			}
		}
		if(moved == 0)
		{
			return {};
		}
		const auto saved = ctx.manifest.save(loaded.document, loaded.on_disk_text);
		if(!saved.ok)
		{
			if(saved.unmigrated_on_disk)
			{
				return stayed + ". " + std::string{media::unmigrated_sentence};
			}
			return stayed + (saved.changed_on_disk ? ": the image list was changed by someone else meanwhile."
			                                       : ": the image list has errors to fix on Media first.");
		}
		return {};
	}
} // namespace admin
