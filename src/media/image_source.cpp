#include "image_source.hpp"

#include <utility>

#include <algorithm>
#include <ranges>

#include "admin/album_state.hpp"
#include "paths.hpp"

namespace
{
	// A tray photo's asset entry carries this in place of an img/ path, so
	// url_for can tell it from a listed asset without asking the tray again.
	constexpr std::string_view tray_dir = "tray/";
} // namespace

live_images::live_images(media_db& media): m_media{media} {}

std::optional<asset_entry> live_images::find_asset(const std::string& key)
{
	return m_media.find_asset(key);
}

std::vector<media_item_entry> live_images::load_album(const std::string& album)
{
	return m_media.load_album(album);
}

std::string live_images::url_for(const asset_entry& a)
{
	return std::string{paths::media_prefix} + a.path;
}

std::optional<media::place_words> live_images::words_for(const media::place_key& place,
                                                         const std::string&      image_key)
{
	if(auto found = m_media.find_place(place); found.has_value() && found->image_key == image_key)
	{
		return std::move(found->words);
	}
	return std::nullopt;
}

draft_images::draft_images(image_source& base, media::tray_db& tray, const admin::draft_payload& payload,
                           std::optional<media::place_key> item):
  m_base{base}, m_tray{tray}, m_payload{payload}, m_item_place{item}
{
}

namespace
{
	media::place_words words_of(const admin::placement& p)
	{
		return p.words();
	}
} // namespace

// The placement `where` a place is written under: "section:<id>" or
// "section:new-<n>" (id -n), and the drafted item's own "robot-hero" or
// "sponsor-logo". Nothing for another robot's or sponsor's place: a sponsor
// preview draws every card, and only the drafted sponsor's is this draft's.
std::optional<media::place_words> draft_images::words_for(const media::place_key& place,
                                                          const std::string&      image_key)
{
	std::string where;
	switch(place.kind)
	{
	case media::place_kind::section:
		where = place.id > 0   ? "section:" + std::to_string(place.id)
		        : place.id < 0 ? "section:new-" + std::to_string(-place.id)
		                       : std::string{};
		break;
	case media::place_kind::robot:
		where = m_item_place == place ? "robot-hero" : std::string{};
		break;
	case media::place_kind::sponsor:
		where = m_item_place == place ? "sponsor-logo" : std::string{};
		break;
	}
	if(!where.empty())
	{
		const auto found = std::ranges::find(m_payload.placements, where, &admin::placement::where);
		if(found != m_payload.placements.end() && found->key == image_key)
		{
			return words_of(*found);
		}
	}
	// The base's words, which are themselves only for `image_key`: a draft
	// that changed the image and placed no words for it has none.
	return m_base.words_for(place, image_key);
}

void draft_images::begin_section(long long section_id)
{
	m_section = section_id;
	m_item.reset();
	m_album.reset();
	m_base.begin_section(section_id);
}

void draft_images::begin_item(const std::string& where)
{
	m_item = where;
	m_section.reset();
	m_album.reset();
	m_base.begin_item(where);
}

// The placement for `key` where it is being drawn now: the section being
// rendered ("section:<id>" for a live section, "section:new-<n>" for a new
// one, id -n), the item begin_item named ("robot-hero", "sponsor-logo"), or
// the album a gallery has just loaded ("album:<name>"). Never another
// place's, so a tray photo the draft places in one section resolves there
// and nowhere else. The words drawn are words_for's, not this.
const admin::placement* draft_images::placement_for(const std::string& key) const
{
	std::string section;
	if(m_section.has_value())
	{
		const auto id = *m_section;
		section       = id > 0   ? "section:" + std::to_string(id)
		                : id < 0 ? "section:new-" + std::to_string(-id)
		                         : std::string{};
	}
	const auto item  = m_item.value_or(std::string{});
	const auto album = m_album.has_value() ? "album:" + *m_album : std::string{};
	for(const auto& p: m_payload.placements)
	{
		if(p.key != key)
		{
			continue;
		}
		if((!section.empty() && p.where == section) || (!item.empty() && p.where == item) ||
		   (!album.empty() && p.where == album))
		{
			return &p;
		}
	}
	return nullptr;
}

bool draft_images::draft_uses(const std::string& key) const
{
	return placement_for(key) != nullptr || std::ranges::any_of(m_payload.album_states, [&key](const auto& state) {
		       return std::ranges::contains(state.photos, key, &admin::album_photo::key);
	       });
}

std::optional<asset_entry> draft_images::find_asset(const std::string& key)
{
	auto asset = m_base.find_asset(key);
	if(!asset.has_value() && draft_uses(key))
	{
		if(const auto photo = m_tray.find_by_key(key); photo.has_value())
		{
			asset_entry from_tray;
			from_tray.key    = photo->key;
			from_tray.path   = std::string{tray_dir} + photo->file;
			from_tray.width  = photo->width;
			from_tray.height = photo->height;
			asset            = std::move(from_tray);
		}
	}
	return asset;
}

std::string draft_images::url_for(const asset_entry& a)
{
	// A listed asset's path is under img/ (validate_manifest holds that), so
	// a tray/ path is only ever one find_asset above made.
	if(a.path.starts_with(tray_dir))
	{
		return std::string{paths::unlisted_prefix} + a.path;
	}
	return m_base.url_for(a);
}

std::vector<media_item_entry> draft_images::load_album(const std::string& album)
{
	// The photos looked up next are this album's (placement_for), not the
	// item drawn before it: a robot's gallery photo is not its hero.
	m_album = album;
	m_item.reset();
	auto       items = m_base.load_album(album);
	const auto state = std::ranges::find(m_payload.album_states, album, &admin::album_state::album);
	if(state == m_payload.album_states.end())
	{
		return items;
	}
	// The album as Publish would leave it: the same merge, over the image
	// list or the tray, so a key neither holds is left out and never drawn.
	const auto listed = [this](const std::string& key) {
		return m_base.find_asset(key).has_value() || m_tray.find_by_key(key).has_value();
	};
	const auto merged = admin::merge_album_state(*state, admin::album_photos_of(items, album), listed);
	std::vector<media_item_entry> out;
	for(const auto& photo: merged)
	{
		const auto       live = std::ranges::find(items, photo.key, &media_item_entry::asset_key);
		media_item_entry entry;
		entry.id        = live != items.end() ? live->id : 0;
		entry.year      = live != items.end() ? live->year : 0;
		entry.album     = album;
		entry.caption   = photo.caption;
		entry.asset_key = photo.key;
		entry.ordinal   = static_cast<int>(out.size()) + 1;
		entry.words     = photo.words;
		out.push_back(std::move(entry));
	}
	return out;
}

withholding_images::withholding_images(image_source& base, std::set<std::string> shown, std::string words):
  m_base{base}, m_shown{std::move(shown)}, m_words{std::move(words)}
{
}

std::optional<asset_entry> withholding_images::find_asset(const std::string& key)
{
	if(!m_shown.contains(key))
	{
		return std::nullopt;
	}
	return m_base.find_asset(key);
}

std::vector<media_item_entry> withholding_images::load_album(const std::string& album)
{
	auto items = m_base.load_album(album);
	for(auto& item: items)
	{
		if(!m_shown.contains(item.asset_key))
		{
			item.caption.clear();
			item.words = {};
		}
	}
	return items;
}

std::string withholding_images::url_for(const asset_entry& a)
{
	return m_base.url_for(a);
}

std::optional<media::place_words> withholding_images::words_for(const media::place_key& place,
                                                                const std::string&      image_key)
{
	return m_base.words_for(place, image_key);
}

void withholding_images::begin_section(long long section_id)
{
	m_base.begin_section(section_id);
}

void withholding_images::begin_item(const std::string& where)
{
	m_base.begin_item(where);
}

std::optional<std::string> withholding_images::withheld(const std::string& key)
{
	if(key.empty() || m_shown.contains(key))
	{
		return std::nullopt;
	}
	return m_words;
}
