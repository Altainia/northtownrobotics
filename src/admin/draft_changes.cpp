#include "admin/draft_changes.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Value.h>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "admin/draft_changes_parts.hpp"
#include "admin/draft_checks.hpp"
#include "admin/editor_anchors.hpp"
#include "content/gallery_display.hpp"
#include "content/section_types.hpp"

// What a draft changes, section by section and item by item
// (draft_changes.hpp). The fields, words and images are
// draft_changes_fields.cpp's, the album photos draft_changes_albums.cpp's.
namespace admin
{
	namespace
	{
		using namespace changes_detail;

		// ── Sections ────────────────────────────────────────────────────────

		struct section_json
		{
			long long        id{0};
			Wt::Json::Object obj;
			std::string      type;
		};

		std::vector<section_json> sections_of(const Wt::Json::Object& root)
		{
			std::vector<section_json> out;
			if(!root.contains("sections") || root.get("sections").type() != Wt::Json::Type::Array)
			{
				return out;
			}
			const Wt::Json::Array& sections = root.get("sections");
			for(const auto& value: sections)
			{
				if(value.type() != Wt::Json::Type::Object)
				{
					continue;
				}
				const Wt::Json::Object& obj = value;
				section_json            s{.obj = obj, .type = text_at(obj, "type")};
				s.id = obj.contains("id") ? static_cast<long long>(obj.get("id").toNumber().orIfNull(0)) : 0;
				out.push_back(std::move(s));
			}
			return out;
		}

		std::string type_label(const std::string& type)
		{
			const auto* info = content::find_section_type(type);
			return info != nullptr ? std::string{info->label} : type;
		}

		std::string display_label(const Wt::Json::Object& obj)
		{
			const auto display = content::gallery_display_of(text_at(obj, "gallery_display"));
			for(const auto& option: content::gallery_displays)
			{
				if(option.value == display)
				{
					return std::string{option.label};
				}
			}
			return {};
		}

		bool uses_key(const std::string& type)
		{
			return content::section_asset_key_is_image(type) || type == "gallery";
		}

		// One section's fields, image and album, either side possibly absent
		// (added or removed).
		void compare_section(const draft_payload& live, const draft_payload& draft, const listed_key& listed,
		                     const section_json* was, const section_json* now, section_changes& out)
		{
			static const Wt::Json::Object none;
			const auto&                   before      = was != nullptr ? was->obj : none;
			const auto&                   after       = now != nullptr ? now->obj : none;
			const std::string             before_type = was != nullptr ? was->type : std::string{};
			const std::string             after_type  = now != nullptr ? now->type : std::string{};

			if(was != nullptr && now != nullptr && before_type != after_type)
			{
				out.fields.push_back(text_change("Type", type_label(before_type), type_label(after_type), false));
			}
			compare_fields(before, after, {{"heading", "Heading"}, {"body", "Body", true}},
			               {"id", "ordinal", "page_id", "type", "asset_key", "gallery_display"}, out.fields);

			const bool before_gallery = before_type == "gallery";
			const bool after_gallery  = after_type == "gallery";
			// A gallery's Display: whenever the section is one now (from none
			// when it was not), or was one and is gone.
			if(after_gallery || (before_gallery && now == nullptr))
			{
				const auto was_display = before_gallery ? display_label(before) : std::string{};
				const auto now_display = after_gallery ? display_label(after) : std::string{};
				if(was_display != now_display)
				{
					out.fields.push_back(text_change("Display", was_display, now_display, false));
				}
			}

			const auto before_key   = text_at(before, "asset_key");
			const auto after_key    = text_at(after, "asset_key");
			const auto before_album = before_gallery ? before_key : std::string{};
			const auto after_album  = after_gallery ? after_key : std::string{};
			if(before_album != after_album)
			{
				out.fields.push_back(text_change("Album", before_album, after_album, false));
			}
			if(before_key != after_key && !uses_key(before_type) && !uses_key(after_type))
			{
				// A key neither type shows: still a difference Publish writes.
				out.fields.push_back(text_change("Asset key", before_key, after_key, false));
			}

			const auto anchor = section_anchor(out.section_id);
			out.image         = image_change(live, draft, placement_where(out.section_id),
                               content::section_asset_key_is_image(before_type) ? before_key : std::string{},
                               content::section_asset_key_is_image(after_type) ? after_key : std::string{},
                               anchor + "-image");
			out.album = album_diff(live_album(live, draft, before_album), draft_album(live, draft, after_album, listed),
			                       after_album.empty() ? before_album : after_album, out.heading, anchor + "-album");
		}

		bool has_changes(const section_changes& s)
		{
			return !s.fields.empty() || s.image.has_value() || s.album.has_value();
		}

		void compare_sections(const draft_payload& live, const draft_payload& draft, const listed_key& listed,
		                      const Wt::Json::Object& live_root, const Wt::Json::Object& draft_root, item_changes& out)
		{
			const auto                       was = sections_of(live_root);
			const auto                       now = sections_of(draft_root);
			std::map<long long, std::size_t> was_at, now_at;
			for(std::size_t i = 0; i < was.size(); ++i)
			{
				was_at.emplace(was[i].id, i);
			}
			for(std::size_t j = 0; j < now.size(); ++j)
			{
				now_at.emplace(now[j].id, j);
			}
			std::vector<std::string> live_order, draft_order;
			for(const auto& s: was)
			{
				if(now_at.contains(s.id))
				{
					live_order.push_back(std::to_string(s.id));
				}
			}
			for(const auto& s: now)
			{
				if(was_at.contains(s.id))
				{
					draft_order.push_back(std::to_string(s.id));
				}
			}
			const auto moved = moved_of(live_order, draft_order);

			using order = std::tuple<long long, int, std::size_t>;
			std::vector<std::pair<order, section_changes>> found;
			for(std::size_t j = 0; j < now.size(); ++j)
			{
				const auto&     s = now[j];
				section_changes change{.section_id      = s.id,
				                       .position        = static_cast<int>(j) + 1,
				                       .sections_before = static_cast<int>(j),
				                       .type            = type_label(s.type),
				                       .heading         = text_at(s.obj, "heading"),
				                       .id              = section_anchor(s.id)};
				const auto      in_live = was_at.find(s.id);
				if(in_live == was_at.end())
				{
					change.kind = change_kind::added;
					compare_section(live, draft, listed, nullptr, &s, change);
					found.emplace_back(order{static_cast<long long>(j), 0, 0}, std::move(change));
					continue;
				}
				compare_section(live, draft, listed, &was[in_live->second], &s, change);
				if(moved.contains(std::to_string(s.id)))
				{
					change.kind       = change_kind::moved;
					change.moved_from = static_cast<int>(in_live->second) + 1;
				}
				else if(!has_changes(change))
				{
					++out.unchanged_sections;
					continue;
				}
				found.emplace_back(order{static_cast<long long>(j), 0, 0}, std::move(change));
			}
			for(std::size_t i = 0; i < was.size(); ++i)
			{
				const auto& s = was[i];
				if(now_at.contains(s.id))
				{
					continue;
				}
				section_changes change{.section_id = s.id,
				                       .position   = static_cast<int>(i) + 1,
				                       .type       = type_label(s.type),
				                       .heading    = text_at(s.obj, "heading"),
				                       .kind       = change_kind::removed,
				                       .id         = section_anchor(s.id)};
				compare_section(live, draft, listed, &s, nullptr, change);
				// Where it was: after the kept section before it.
				long long after = -1;
				for(std::size_t k = i; k-- > 0;)
				{
					const auto kept = now_at.find(was[k].id);
					if(kept != now_at.end() && !moved.contains(std::to_string(was[k].id)))
					{
						after = static_cast<long long>(kept->second);
						break;
					}
				}
				change.sections_before = static_cast<int>(after + 1);
				found.emplace_back(order{after, 1, i}, std::move(change));
			}
			std::ranges::stable_sort(found, {}, &std::pair<order, section_changes>::first);
			for(auto& f: found)
			{
				out.sections.push_back(std::move(f.second));
			}
		}

		// ── Items ───────────────────────────────────────────────────────────

		// Never compared: identity and live state, which a draft does not set.
		const std::set<std::string> item_skip{"entity_kind", "id", "published"};

		void compare_page(const draft_payload& live, const draft_payload& draft, const listed_key& listed,
		                  item_changes& out)
		{
			const auto live_root  = parse_object(live.snapshot_json);
			const auto draft_root = parse_object(draft.snapshot_json);
			const auto page_of    = [](const Wt::Json::Object& root) {
        if(root.contains("page") && root.get("page").type() == Wt::Json::Type::Object)
        {
          return static_cast<const Wt::Json::Object&>(root.get("page"));
        }
        return Wt::Json::Object{};
			};
			compare_fields(page_of(live_root), page_of(draft_root),
			               {{"title", "Title"},
			                {"nav_label", "Navigation label"},
			                {"slug", "Address"},
			                {"meta_description", "Description"}},
			               {"id", "nav_order", "published"}, out.fields);
			compare_fields(live_root, draft_root, {}, {"entity_kind", "page", "sections"}, out.fields);
			compare_sections(live, draft, listed, live_root, draft_root, out);
		}

		void compare_robot(const draft_payload& live, const draft_payload& draft, const listed_key& listed,
		                   item_changes& out)
		{
			const auto before = parse_object(live.snapshot_json);
			const auto after  = parse_object(draft.snapshot_json);
			auto       skip   = item_skip;
			skip.insert("hero_asset_key");
			compare_fields(before, after,
			               {{"name", "Name"},
			                {"slug", "Address"},
			                {"season", "Season"},
			                {"description", "Description", true},
			                {"specs", "Specifications", true},
			                {"awards", "Awards", true}},
			               skip, out.fields);
			out.image = image_change(live, draft, "robot-hero", text_at(before, "hero_asset_key"),
			                         text_at(after, "hero_asset_key"), std::string{robot_hero_anchor});

			// Its one album, the one its slug names (a slug changed in the
			// draft takes it along).
			const auto* was = live.album_states.empty() ? nullptr : &live.album_states.front();
			const auto* now = draft.album_states.empty() ? nullptr : &draft.album_states.front();
			if(was == nullptr && now == nullptr)
			{
				return;
			}
			const auto before_photos = was != nullptr ? was->photos : now->base;
			const auto after_photos =
			  now != nullptr ? published_photos(*now, listed) : album_side{.photos = before_photos, .left_out = {}};
			out.album = album_diff(before_photos, after_photos, now != nullptr ? now->album : was->album, {},
			                       std::string{robot_gallery_anchor});
		}

		void compare_sponsor(const draft_payload& live, const draft_payload& draft, item_changes& out)
		{
			const auto before = parse_object(live.snapshot_json);
			const auto after  = parse_object(draft.snapshot_json);
			auto       skip   = item_skip;
			skip.insert("logo_asset_key");
			// Set on the Sponsors list, never in a draft; an old draft's is
			// ignored by Publish too.
			skip.insert("sort_order");
			compare_fields(before, after, {{"name", "Name"}, {"tier", "Tier"}, {"url", "Website"}}, skip, out.fields);
			out.image = image_change(live, draft, "sponsor-logo", text_at(before, "logo_asset_key"),
			                         text_at(after, "logo_asset_key"), std::string{sponsor_logo_anchor});
		}

		void compare_event(const draft_payload& live, const draft_payload& draft, item_changes& out)
		{
			compare_fields(parse_object(live.snapshot_json), parse_object(draft.snapshot_json),
			               {{"title", "Title"},
			                {"starts_at", "Starts"},
			                {"ends_at", "Ends"},
			                {"all_day", "All day"},
			                {"location", "Location"},
			                {"description", "Description"}},
			               item_skip, out.fields);
		}
	} // namespace

	bool item_changes::empty() const
	{
		return fields.empty() && sections.empty() && !image.has_value() && !album.has_value();
	}

	item_changes compare(entity_kind kind, const draft_payload& live, const draft_payload& draft,
	                     const listed_key& listed)
	{
		item_changes out{.kind = kind};
		switch(kind)
		{
		case entity_kind::page:
			compare_page(live, draft, listed, out);
			break;
		case entity_kind::robot:
			compare_robot(live, draft, listed, out);
			break;
		case entity_kind::sponsor:
			compare_sponsor(live, draft, out);
			break;
		case entity_kind::event:
			compare_event(live, draft, out);
			break;
		}
		return out;
	}
} // namespace admin
