#include "album_state.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Serializer.h>
#include <Wt/Json/Value.h>
#include <Wt/WString.h>

#include <algorithm>
#include <format>
#include <optional>
#include <ranges>

namespace admin
{
	namespace
	{
		Wt::Json::Value put_string(const std::string& value)
		{
			return Wt::Json::Value{Wt::WString::fromUTF8(value)};
		}

		// A member that is text, or nullopt for one missing or of another
		// type.
		std::optional<std::string> text_of(const Wt::Json::Object& obj, const char* name)
		{
			if(!obj.contains(name) || obj.get(name).type() != Wt::Json::Type::String)
			{
				return std::nullopt;
			}
			return obj.get(name).toString().orIfNull("");
		}

		std::string string_or_empty(const Wt::Json::Object& obj, const char* name)
		{
			return text_of(obj, name).value_or("");
		}

		bool bool_or_false(const Wt::Json::Object& obj, const char* name)
		{
			return obj.contains(name) && obj.get(name).type() == Wt::Json::Type::Bool &&
			       obj.get(name).toBool().orIfNull(false);
		}

		Wt::Json::Array photos_to_json(const std::vector<album_photo>& photos)
		{
			Wt::Json::Array out;
			for(const auto& p: photos)
			{
				Wt::Json::Object obj;
				obj["key"]        = put_string(p.key);
				obj["caption"]    = put_string(p.caption);
				obj["alt_text"]   = put_string(p.words.alt_text);
				obj["credit"]     = put_string(p.words.credit);
				obj["decorative"] = p.words.decorative;
				out.push_back(Wt::Json::Value{obj});
			}
			return out;
		}

		// Nullopt when the member is not an array of photos each with a key.
		std::optional<std::vector<album_photo>> photos_from_json(const Wt::Json::Object& obj, const char* name)
		{
			if(!obj.contains(name))
			{
				return std::vector<album_photo>{};
			}
			if(obj.get(name).type() != Wt::Json::Type::Array)
			{
				return std::nullopt;
			}
			std::vector<album_photo> out;
			for(const Wt::Json::Value& value: static_cast<const Wt::Json::Array&>(obj.get(name)))
			{
				if(value.type() != Wt::Json::Type::Object)
				{
					return std::nullopt;
				}
				const auto& p   = static_cast<const Wt::Json::Object&>(value);
				const auto  key = text_of(p, "key");
				if(!key || key->empty())
				{
					return std::nullopt;
				}
				out.push_back(album_photo{.key     = *key,
				                          .caption = string_or_empty(p, "caption"),
				                          .words   = media::place_words{.alt_text   = string_or_empty(p, "alt_text"),
				                                                        .credit     = string_or_empty(p, "credit"),
				                                                        .decorative = bool_or_false(p, "decorative")}});
			}
			return out;
		}

		std::vector<album_state> states_from_object(const Wt::Json::Object& root)
		{
			std::vector<album_state> out;
			if(!root.contains("albums") || root.get("albums").type() != Wt::Json::Type::Array)
			{
				return out;
			}
			for(const Wt::Json::Value& value: static_cast<const Wt::Json::Array&>(root.get("albums")))
			{
				if(value.type() != Wt::Json::Type::Object)
				{
					continue;
				}
				const auto& obj    = static_cast<const Wt::Json::Object&>(value);
				const auto  album  = text_of(obj, "album");
				auto        base   = photos_from_json(obj, "base");
				auto        photos = photos_from_json(obj, "photos");
				if(!album || album->empty() || !base || !photos)
				{
					continue;
				}
				out.push_back(album_state{.album = *album, .base = std::move(*base), .photos = std::move(*photos)});
			}
			return out;
		}

		const album_photo* find_key(const std::vector<album_photo>& photos, const std::string& key)
		{
			const auto it = std::ranges::find(photos, key, &album_photo::key);
			return it == photos.end() ? nullptr : &*it;
		}

		album_photo* find_key(std::vector<album_photo>& photos, const std::string& key)
		{
			const auto it = std::ranges::find(photos, key, &album_photo::key);
			return it == photos.end() ? nullptr : &*it;
		}

		std::string quoted(const album_photo& p)
		{
			return "“" + album_photo_name(p) + "”";
		}
	} // namespace

	std::string album_states_to_json(const std::vector<album_state>& states)
	{
		Wt::Json::Array albums;
		for(const auto& s: states)
		{
			Wt::Json::Object obj;
			obj["album"]  = put_string(s.album);
			obj["base"]   = Wt::Json::Value{photos_to_json(s.base)};
			obj["photos"] = Wt::Json::Value{photos_to_json(s.photos)};
			albums.push_back(Wt::Json::Value{obj});
		}
		Wt::Json::Object root;
		root["albums"] = Wt::Json::Value{albums};
		return Wt::Json::serialize(root);
	}

	album_json read_album_json(const std::string& text)
	{
		album_json out;
		try
		{
			Wt::Json::Value root;
			Wt::Json::parse(text, root);
			if(root.type() == Wt::Json::Type::Object)
			{
				out.states = states_from_object(static_cast<const Wt::Json::Object&>(root));
			}
			else if(root.type() == Wt::Json::Type::Array)
			{
				out.is_legacy = true;
				out.legacy    = album_changes_from_json(text);
			}
		}
		catch(const std::exception&)
		{
			out = album_json{};
		}
		return out;
	}

	std::vector<album_state> states_from_legacy(const std::vector<album_change>& changes,
	                                            std::vector<placement>& placements, const live_album_reader& live)
	{
		std::vector<album_state> states;
		// Per album, the keys its adds name and whether that add carried a
		// caption (the last add of a key decides).
		std::vector<std::pair<std::string, std::vector<std::pair<std::string, bool>>>> adds;
		for(const auto& c: changes)
		{
			if(c.album.empty() || c.key.empty())
			{
				continue;
			}
			auto it = std::ranges::find(states, c.album, &album_state::album);
			if(it == states.end())
			{
				auto now = live(c.album);
				states.push_back(album_state{.album = c.album, .base = now, .photos = now});
				adds.emplace_back(c.album, std::vector<std::pair<std::string, bool>>{});
				it = std::prev(states.end());
			}
			auto& photos = it->photos;
			auto& added  = std::ranges::find(adds, c.album, &decltype(adds)::value_type::first)->second;
			if(!c.add)
			{
				std::erase_if(photos, [&](const album_photo& p) { return p.key == c.key; });
				std::erase_if(added, [&](const auto& a) { return a.first == c.key; });
				continue;
			}
			if(auto* held = find_key(photos, c.key))
			{
				if(!c.caption.empty())
				{
					held->caption = c.caption;
				}
			}
			else
			{
				photos.push_back(album_photo{.key = c.key, .caption = c.caption, .words = {}});
			}
			std::erase_if(added, [&](const auto& a) { return a.first == c.key; });
			added.emplace_back(c.key, !c.caption.empty());
		}

		std::erase_if(placements, [&](const placement& p) {
			if(!p.where.starts_with("album:"))
			{
				return false;
			}
			const std::string album = p.where.substr(6);
			const auto        state = std::ranges::find(states, album, &album_state::album);
			const auto        list  = std::ranges::find(adds, album, &decltype(adds)::value_type::first);
			if(state == states.end() || list == adds.end())
			{
				return false;
			}
			const auto add  = std::ranges::find(list->second, p.key, &std::pair<std::string, bool>::first);
			auto*      held = find_key(state->photos, p.key);
			if(add == list->second.end() || held == nullptr)
			{
				return false;
			}
			held->words = p.words();
			if(!add->second && !p.caption.empty())
			{
				held->caption = p.caption;
			}
			return true;
		});
		return states;
	}

	std::vector<album_photo> album_photos_of(const std::vector<media_item_entry>& items, const std::string& album)
	{
		std::vector<const media_item_entry*> mine;
		for(const auto& item: items)
		{
			if(item.album == album)
			{
				mine.push_back(&item);
			}
		}
		std::ranges::stable_sort(mine, [](const media_item_entry* a, const media_item_entry* b) {
			return a->ordinal != b->ordinal ? a->ordinal < b->ordinal : a->id < b->id;
		});
		std::vector<album_photo> out;
		for(const auto* item: mine)
		{
			out.push_back(album_photo{.key = item->asset_key, .caption = item->caption, .words = item->words});
		}
		return out;
	}

	std::vector<album_photo> merge_album_state(const album_state& state, const std::vector<album_photo>& live,
	                                           const std::function<bool(const std::string&)>& listed)
	{
		std::vector<album_photo> result;
		for(const auto& p: state.photos)
		{
			if(listed(p.key) && find_key(result, p.key) == nullptr)
			{
				result.push_back(p);
				// Still live, and a field this copy left as base held it:
				// live's, which another draft may have fixed and published
				// since (alt text that named a student). The copy's own
				// changes, and its order, stay.
				const auto* in_base = find_key(state.base, p.key);
				const auto* in_live = find_key(live, p.key);
				if(in_base != nullptr && in_live != nullptr)
				{
					if(in_base->caption == p.caption)
					{
						result.back().caption = in_live->caption;
					}
					if(in_base->words == p.words)
					{
						result.back().words = in_live->words;
					}
				}
			}
		}
		std::erase_if(result, [&](const album_photo& p) {
			const auto* in_base = find_key(state.base, p.key);
			return in_base != nullptr && find_key(live, p.key) == nullptr && *in_base == p;
		});
		for(const auto& l: live)
		{
			if(find_key(state.base, l.key) == nullptr && find_key(result, l.key) == nullptr && listed(l.key))
			{
				result.push_back(l);
			}
		}
		return result;
	}

	void move_photo(std::vector<album_photo>& photos, std::size_t from, std::size_t to)
	{
		if(from >= photos.size() || to >= photos.size() || from == to)
		{
			return;
		}
		auto moving = std::move(photos[from]);
		photos.erase(photos.begin() + static_cast<std::ptrdiff_t>(from));
		photos.insert(photos.begin() + static_cast<std::ptrdiff_t>(to), std::move(moving));
	}

	std::string album_photo_name(const album_photo& p)
	{
		return p.caption.empty() ? p.key : p.caption;
	}

	std::string position_sentence(const std::vector<album_photo>& photos, std::size_t index)
	{
		const auto count = photos.size();
		if(index >= count)
		{
			return {};
		}
		if(count == 1)
		{
			return "The only photo in this album";
		}
		const auto lead = std::format("Position {} of {} — ", index + 1, count);
		if(index == 0)
		{
			return lead + "first, before " + quoted(photos[1]);
		}
		if(index + 1 == count)
		{
			return lead + "last, after " + quoted(photos[index - 1]);
		}
		return lead + "after " + quoted(photos[index - 1]) + ", before " + quoted(photos[index + 1]);
	}

	bool photo_needs_words(const album_state& state, const album_photo& photo)
	{
		const auto* in_base = find_key(state.base, photo.key);
		return in_base == nullptr || in_base->words != photo.words;
	}

	void prune_album_states(std::vector<album_state>& states, const std::set<std::string>& names_shown,
	                        const live_album_reader& live)
	{
		const auto all = [](const std::string&) { return true; };
		std::erase_if(states, [&](const album_state& s) {
			if(!names_shown.contains(s.album))
			{
				return true;
			}
			if(!live)
			{
				return false;
			}
			const auto now = live(s.album);
			return merge_album_state(s, now, all) == now;
		});
	}

	album_state rebased(const album_state& state, const std::vector<album_photo>& live_now)
	{
		const auto all = [](const std::string&) { return true; };
		return album_state{.album = state.album, .base = live_now, .photos = merge_album_state(state, live_now, all)};
	}

	album_state& state_for(std::vector<album_state>& states, const std::string& album,
	                       const std::vector<album_photo>& live_now)
	{
		const auto it = std::ranges::find(states, album, &album_state::album);
		if(it != states.end())
		{
			*it = rebased(*it, live_now);
			return *it;
		}
		states.push_back(album_state{.album = album, .base = live_now, .photos = live_now});
		return states.back();
	}
} // namespace admin
