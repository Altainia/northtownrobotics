#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "admin/admin_routes.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/event_editor.hpp"
#include "admin/robot_editor.hpp"
#include "admin/sponsor_editor.hpp"
#include "content/content_db.hpp"
#include "media/place.hpp"

// What a robot, a sponsor and an event each are to the drafts code:
// one content row, kept in a draft as its to_json snapshot. The publish
// sequence (draft_publish.cpp) and the editor's lifecycle
// (draft_item_editor.hpp) are written once, over these traits; a new kind of
// item is one more specialisation here, never a third copy of either.
namespace admin
{
	template<typename Entry>
	struct item_traits;

	template<>
	struct item_traits<robot_entry>
	{
		static constexpr entity_kind kind = entity_kind::robot;
		// One lower-case word, spelled into sentences ("the robot").
		static constexpr std::string_view noun = "robot";
		static constexpr screen           list = screen::robots;
		// Whether it shows an image (its editor then has the picker, and its
		// confirmation the media lists). An event has none.
		static constexpr bool has_image = true;

		static std::optional<robot_entry> find(content_db& content, long long id)
		{
			return content.find_robot_by_id(id);
		}
		static bool update(content_db& content, const robot_entry& entry) { return content.update_robot(entry); }
		static bool erase(content_db& content, long long id) { return content.delete_robot(id); }
		static std::optional<robot_entry> parse(const std::string& json) { return robot_from_json(json); }
		// What names it in a sentence.
		static const std::string& name(const robot_entry& entry) { return entry.name; }
		static std::string        describe_change(const robot_entry& before, const robot_entry& after,
		                                          const std::vector<std::string>& also = {})
		{
			return describe_robot_change(before, after, also);
		}
		// Its one image key (empty: none).
		static const std::string& image_key(const robot_entry& entry) { return entry.hero_asset_key; }
		// The image's placement `where` (and its fields' id prefix), and what
		// a refusal calls its key and its photo (placed_image_words).
		static constexpr std::string_view image_where      = "robot-hero";
		static constexpr std::string_view image_key_noun   = "hero image key";
		static constexpr std::string_view image_photo_noun = "hero photo";
		// Its image's place (robot:<id>), where its words are kept.
		static constexpr media::place_kind place_kind = media::place_kind::robot;
	};

	template<>
	struct item_traits<sponsor_entry>
	{
		static constexpr entity_kind      kind      = entity_kind::sponsor;
		static constexpr std::string_view noun      = "sponsor";
		static constexpr screen           list      = screen::sponsors;
		static constexpr bool             has_image = true;

		static std::optional<sponsor_entry> find(content_db& content, long long id)
		{
			return content.find_sponsor_by_id(id);
		}
		static bool update(content_db& content, const sponsor_entry& entry) { return content.update_sponsor(entry); }
		static bool erase(content_db& content, long long id) { return content.delete_sponsor(id); }
		static std::optional<sponsor_entry> parse(const std::string& json) { return sponsor_from_json(json); }
		static const std::string&           name(const sponsor_entry& entry) { return entry.name; }
		static std::string                  describe_change(const sponsor_entry& before, const sponsor_entry& after,
		                                                    const std::vector<std::string>& also = {})
		{
			return describe_sponsor_change(before, after, also);
		}
		static const std::string&          image_key(const sponsor_entry& entry) { return entry.logo_asset_key; }
		static constexpr std::string_view  image_where      = "sponsor-logo";
		static constexpr std::string_view  image_key_noun   = "logo key";
		static constexpr std::string_view  image_photo_noun = "logo";
		static constexpr media::place_kind place_kind       = media::place_kind::sponsor;
	};

	template<>
	struct item_traits<event_entry>
	{
		static constexpr entity_kind      kind      = entity_kind::event;
		static constexpr std::string_view noun      = "event";
		static constexpr screen           list      = screen::events;
		static constexpr bool             has_image = false;

		static std::optional<event_entry> find(content_db& content, long long id)
		{
			return content.find_event_by_id(id);
		}
		static bool update(content_db& content, const event_entry& entry) { return content.update_event(entry); }
		static bool erase(content_db& content, long long id) { return content.delete_event(id); }
		static std::optional<event_entry> parse(const std::string& json) { return event_from_json(json); }
		static const std::string&         name(const event_entry& entry) { return entry.title; }
		static std::string                describe_change(const event_entry& before, const event_entry& after,
		                                                  const std::vector<std::string>& also = {})
		{
			return describe_event_change(before, after, also);
		}
		// None: an event shows no image.
		static const std::string& image_key(const event_entry&)
		{
			static const std::string none;
			return none;
		}
	};
} // namespace admin
