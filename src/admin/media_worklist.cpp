#include "media_worklist.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>

#include "admin/admin_routes.hpp"
#include "content/needs_input.hpp"
#include "content/section_types.hpp"
#include "display/date_format.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	namespace
	{
		// A published page's public address. "home" is served at "/", not
		// "/home" (northtown_app.cpp and site_shell.cpp spell the same rule).
		std::string public_page_path(const std::string& slug)
		{
			return slug == "home" ? std::string{paths::home_path} : "/" + slug;
		}

		std::string page_editor_path(const std::string& slug)
		{
			return std::format("{}/{}", path_for(screen::pages), slug);
		}

		std::set<std::string> asset_keys(const media::manifest_document& doc)
		{
			std::set<std::string> keys;
			for(const auto& asset: doc.assets)
			{
				keys.insert(asset.key);
			}
			return keys;
		}

		// A content place's words for `image_key`: its "places" entry, when
		// that was written for this image; else none, which is undescribed.
		media::place_words content_place_words(const media::manifest_document& doc, media::place_kind kind,
		                                       long long id, const std::string& image_key)
		{
			const media::place_key key{.kind = kind, .id = id};
			const auto             found = std::ranges::find(doc.places, key, &media::place_entry::key);
			if(found == doc.places.end() || found->image_key != image_key)
			{
				return {};
			}
			return found->words;
		}
	} // namespace

	std::string use_anchor(const image_reference& use)
	{
		switch(use.kind)
		{
		case reference_kind::section:
			return section_anchor(use.owner_id);
		case reference_kind::robot:
			return std::string{robot_hero_anchor};
		case reference_kind::sponsor:
			return std::string{sponsor_logo_anchor};
		case reference_kind::staff_photo:
		case reference_kind::alumni:
			return use.person_index.has_value()
			         ? person_card_anchor(use.kind == reference_kind::staff_photo, *use.person_index)
			         : std::string{};
		case reference_kind::gallery_entry:
		case reference_kind::draft:
			return {};
		}
		return {};
	}

	std::string words_summary(const media::place_words& words)
	{
		if(words.decorative)
		{
			return "Decorative";
		}
		if(!words.described())
		{
			return "No description";
		}
		return text::trim_copy(words.alt_text);
	}

	std::vector<image_reference> collect_image_references(content_db& content, const media::manifest_document& doc)
	{
		std::vector<image_reference> refs;

		// The page that shows sponsors, if one is published: the first
		// published page (in load_pages order) with a sponsors section. A
		// draft one would 404 for the visitor the link is meant to imitate.
		std::optional<std::string> sponsors_page;

		for(const auto& page: content.load_pages(false))
		{
			for(const auto& section: content.load_sections(page.id))
			{
				if(page.published && !sponsors_page.has_value() && section.type == "sponsors")
				{
					sponsors_page = public_page_path(page.slug);
				}
				if(section.asset_key.empty() || !content::section_asset_key_is_image(section.type))
				{
					continue;
				}
				refs.push_back({
				  .kind = reference_kind::section,
				  .key  = section.asset_key,
				  .label =
				    std::format("Page: {}, section {}", page.title.empty() ? page.slug : page.title, section.ordinal),
				  .view_path = page.published ? public_page_path(page.slug) : page_editor_path(page.slug),
				  .edit_path = page_editor_path(page.slug),
				  .owner_id  = section.id,
				  .words     = content_place_words(doc, media::place_kind::section, section.id, section.asset_key),
				});
			}
		}

		// Every robot, Live or Not on site: a Not-on-site robot's hero is still
		// the one it shows the moment it is published. Its view is then its
		// editor, as an unpublished page's is, because its public page is the
		// 404.
		for(const auto& robot: content.load_robots())
		{
			if(robot.hero_asset_key.empty())
			{
				continue;
			}
			refs.push_back({
			  .kind      = reference_kind::robot,
			  .key       = robot.hero_asset_key,
			  .label     = std::format("Robot: {} ({})", robot.name, robot.year),
			  .view_path = robot.published ? std::string{paths::robot_prefix} + robot.slug
			                               : std::format("{}/{}", path_for(screen::robots), robot.id),
			  .edit_path = std::format("{}/{}", path_for(screen::robots), robot.id),
			  .owner_id  = robot.id,
			  .words     = content_place_words(doc, media::place_kind::robot, robot.id, robot.hero_asset_key),
			});
		}

		for(const auto& sponsor: content.load_sponsors_all())
		{
			if(sponsor.logo_asset_key.empty())
			{
				continue;
			}
			refs.push_back({
			  .kind      = reference_kind::sponsor,
			  .key       = sponsor.logo_asset_key,
			  .label     = "Sponsor: " + sponsor.name,
			  .view_path = sponsor.published && sponsors_page.has_value()
			                 ? *sponsors_page
			                 : std::format("{}/{}", path_for(screen::sponsors), sponsor.id),
			  .edit_path = std::format("{}/{}", path_for(screen::sponsors), sponsor.id),
			  .owner_id  = sponsor.id,
			  .words     = content_place_words(doc, media::place_kind::sponsor, sponsor.id, sponsor.logo_asset_key),
			});
		}

		// An album is edited where it is shown (the album editor, spec
		// 2026-12-11-media-library-album-editor-design.md): every gallery
		// section naming it, in page order, then the robot whose slug names
		// it. The first is its editor; the library's Used in lists each, so
		// each lands on its own gallery (people cards spec, §1). An album
		// nobody shows has no editor, and says so.
		std::map<std::string, std::vector<album_home>> album_homes;
		for(const auto& page: content.load_pages(false))
		{
			for(const auto& section: content.load_sections(page.id))
			{
				if(section.type == "gallery" && !section.asset_key.empty())
				{
					album_homes[section.asset_key].push_back(
					  album_home{.label = std::format("Page: {}, section {}", page.title.empty() ? page.slug : page.title,
					                                  section.ordinal),
					             .edit_path = page_editor_path(page.slug),
					             .view_path = page.published ? public_page_path(page.slug) : page_editor_path(page.slug),
					             .anchor    = section_anchor(section.id)});
				}
			}
		}
		for(const auto& robot: content.load_robots())
		{
			const auto editor = std::format("{}/{}", path_for(screen::robots), robot.id);
			album_homes[robot.slug].push_back(
			  album_home{.label     = std::format("Robot: {} ({})", robot.name, robot.year),
			             .edit_path = editor,
			             .view_path = robot.published ? std::string{paths::robot_prefix} + robot.slug : editor,
			             .anchor    = std::string{robot_gallery_anchor}});
		}

		for(const auto& item: doc.media_items)
		{
			if(item.asset_key.empty())
			{
				continue;
			}
			const auto name  = item.album.empty() ? std::to_string(item.year) : item.album;
			const auto home  = album_homes.find(item.album);
			const bool shown = home != album_homes.end();
			refs.push_back({
			  .kind      = reference_kind::gallery_entry,
			  .key       = item.asset_key,
			  .label     = "Album " + name + (shown ? "" : " (not on any page)"),
			  .view_path = shown ? home->second.front().view_path : std::string{path_for(screen::media)},
			  .edit_path = shown ? home->second.front().edit_path : std::string{},
			  .owner_id  = 0,
			  .words     = item.words,
			  .homes     = shown ? home->second : std::vector<album_home>{},
			});
		}

		// Every alumni entry, published or not: a draft entry's photo is
		// still the one it will show the moment it is published.
		for(std::size_t i = 0; i < doc.alumni.size(); ++i)
		{
			const auto& person = doc.alumni[i];
			if(person.asset_key.empty())
			{
				continue;
			}
			refs.push_back({
			  .kind         = reference_kind::alumni,
			  .key          = person.asset_key,
			  .label        = "Alumni photo",
			  .view_path    = std::string{path_for(screen::media)} + "/people",
			  .edit_path    = std::string{path_for(screen::media)} + "/people",
			  .owner_id     = 0,
			  .words        = person.words,
			  .person_index = i,
			});
		}

		// Every staff entry, published or not, by the alumni rule above.
		for(std::size_t i = 0; i < doc.staff.size(); ++i)
		{
			const auto& person = doc.staff[i];
			if(person.asset_key.empty())
			{
				continue;
			}
			refs.push_back({
			  .kind         = reference_kind::staff_photo,
			  .key          = person.asset_key,
			  .label        = "Staff photo",
			  .view_path    = std::string{path_for(screen::media)} + "/people",
			  .edit_path    = std::string{path_for(screen::media)} + "/people",
			  .owner_id     = 0,
			  .words        = person.words,
			  .person_index = i,
			});
		}

		std::ranges::stable_sort(refs, [](const image_reference& a, const image_reference& b) {
			return std::tie(a.key, a.label) < std::tie(b.key, b.label);
		});
		return refs;
	}

	std::vector<image_reference> collect_published_image_references(content_db&                     content,
	                                                                const media::manifest_document& doc)
	{
		std::vector<image_reference> refs;
		// The places that show each album, by the place's name.
		std::vector<std::pair<std::string, std::string>> album_places;
		std::optional<std::string>                       sponsors_place;
		std::optional<std::string>                       sponsors_path;

		for(const auto& page: content.load_pages(true))
		{
			if(!content::is_for_visitors(page))
			{
				continue;
			}
			const auto place = page.title;
			for(const auto& section: content.load_sections(page.id))
			{
				if(section.type == "sponsors" && !sponsors_place.has_value())
				{
					sponsors_place = place;
					sponsors_path  = public_page_path(page.slug);
				}
				if(section.type == "gallery" && !section.asset_key.empty())
				{
					album_places.emplace_back(section.asset_key, place);
				}
				if(section.asset_key.empty() || !content::section_asset_key_is_image(section.type))
				{
					continue;
				}
				refs.push_back(
				  {.kind      = reference_kind::section,
				   .key       = section.asset_key,
				   .label     = place,
				   .view_path = public_page_path(page.slug),
				   .owner_id  = section.id,
				   .words     = content_place_words(doc, media::place_kind::section, section.id, section.asset_key)});
			}
		}

		for(const auto& robot: content.load_robots())
		{
			if(!content::is_for_visitors(robot))
			{
				continue;
			}
			const auto place = std::format("{} ({})", robot.name, robot.year);
			album_places.emplace_back(robot.slug, place);
			if(!robot.hero_asset_key.empty())
			{
				refs.push_back(
				  {.kind      = reference_kind::robot,
				   .key       = robot.hero_asset_key,
				   .label     = place,
				   .view_path = std::string{paths::robot_prefix} + robot.slug,
				   .owner_id  = robot.id,
				   .words     = content_place_words(doc, media::place_kind::robot, robot.id, robot.hero_asset_key)});
			}
		}

		if(sponsors_place.has_value())
		{
			// As the sponsors section draws them (sponsors_section.cpp): the
			// known tiers only, and never a sponsor named with a marker.
			std::vector<sponsor_entry> shown;
			for(const auto tier: content::sponsor_tiers)
			{
				for(auto& sponsor: content.load_sponsors_by_tier(std::string{tier}))
				{
					if(content::is_shown_text(sponsor.name))
					{
						shown.push_back(std::move(sponsor));
					}
				}
			}
			for(const auto& sponsor: shown)
			{
				if(sponsor.logo_asset_key.empty())
				{
					continue;
				}
				refs.push_back(
				  {.kind      = reference_kind::sponsor,
				   .key       = sponsor.logo_asset_key,
				   .label     = *sponsors_place,
				   .view_path = *sponsors_path,
				   .owner_id  = sponsor.id,
				   .words     = content_place_words(doc, media::place_kind::sponsor, sponsor.id, sponsor.logo_asset_key)});
			}
		}

		for(const auto& item: doc.media_items)
		{
			if(item.asset_key.empty())
			{
				continue;
			}
			for(const auto& [album, place]: album_places)
			{
				if(album == item.album)
				{
					refs.push_back({.kind      = reference_kind::gallery_entry,
					                .key       = item.asset_key,
					                .label     = place,
					                .view_path = std::string{path_for(screen::media)},
					                .owner_id  = 0,
					                .words     = item.words});
				}
			}
		}

		std::ranges::stable_sort(refs, [](const image_reference& a, const image_reference& b) {
			return std::tie(a.key, a.label) < std::tie(b.key, b.label);
		});
		return refs;
	}

	bool photo_used_only_by_its_person(const std::vector<image_reference>& refs, const std::string& key)
	{
		return std::ranges::count_if(refs, [&key](const image_reference& ref) { return ref.key == key; }) == 1;
	}

	std::vector<missing_image> find_missing_images(const std::vector<image_reference>& refs,
	                                               const media::manifest_document&     doc)
	{
		const auto listed = asset_keys(doc);

		std::vector<missing_image> missing;
		for(const auto& ref: refs)
		{
			if(listed.contains(ref.key) || ref.unsaved_copy)
			{
				continue;
			}
			const auto row = std::ranges::find_if(missing, [&ref](const missing_image& m) { return m.key == ref.key; });
			if(row == missing.end())
			{
				missing.push_back({.key = ref.key, .uses = {ref}});
			}
			else
			{
				row->uses.push_back(ref);
			}
		}

		std::ranges::stable_sort(missing, {}, &missing_image::key);
		return missing;
	}

	std::vector<image_reference> find_undescribed_places(const std::vector<image_reference>& refs,
	                                                     const media::manifest_document&     doc)
	{
		const auto listed = asset_keys(doc);

		std::vector<image_reference> undescribed;
		for(const auto& ref: refs)
		{
			// A draft's words are its placements; a key nothing holds is
			// Missing; a described place is done.
			if(!ref.words.has_value() || !listed.contains(ref.key) || ref.words->described())
			{
				continue;
			}
			undescribed.push_back(ref);
		}
		return undescribed;
	}

	std::vector<asset_entry> find_unused_images(const std::vector<image_reference>& refs,
	                                            const media::manifest_document&     doc)
	{
		std::set<std::string> used;
		for(const auto& ref: refs)
		{
			used.insert(ref.key);
		}

		std::vector<asset_entry> unused;
		for(const auto& asset: doc.assets)
		{
			if(!used.contains(asset.key))
			{
				unused.push_back(asset);
			}
		}

		std::ranges::sort(unused, {}, &asset_entry::key);
		return unused;
	}

	std::string unlisted_preview_url(const std::string& relative_path)
	{
		constexpr std::string_view hex = "0123456789ABCDEF";

		std::string url{paths::unlisted_prefix};
		for(const char c: relative_path)
		{
			const auto byte = static_cast<unsigned char>(c);
			// '/' separates components and is kept; everything else outside
			// RFC 3986's unreserved set is encoded, ASCII-only on purpose.
			const bool unreserved = (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
			                        (byte >= '0' && byte <= '9') || byte == '-' || byte == '.' || byte == '_' ||
			                        byte == '~';
			if(unreserved || byte == '/')
			{
				url += c;
			}
			else
			{
				url += '%';
				url += hex[byte >> 4];
				url += hex[byte & 0x0F];
			}
		}
		return url;
	}
	std::string describe_uses(const std::vector<image_reference>& uses)
	{
		std::string out;
		for(const auto& use: uses)
		{
			out += out.empty() ? "" : "; ";
			out += use.label;
		}
		return out;
	}

	std::string format_modified(std::filesystem::file_time_type modified, const display::date_format& formats,
	                            const std::chrono::time_zone* zone)
	{
		if(modified == std::filesystem::file_time_type{})
		{
			return "date unknown";
		}
		const auto system = std::chrono::clock_cast<std::chrono::system_clock>(modified);
		const auto at     = std::chrono::floor<std::chrono::seconds>(system);
		return display::short_date_time(at, formats, zone, display::current_year(zone));
	}
} // namespace admin
