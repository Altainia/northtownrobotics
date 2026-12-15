#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "admin/album_state.hpp"
#include "admin/draft_changes.hpp"
#include "admin/draft_changes_parts.hpp"

// An album's photos compared, photo by photo (draft_changes.hpp). A photo is
// matched by its key and its occurrence of that key, as merge_album_state
// matches by key; what is left over between the same two kept neighbours is
// paired in order as replaced, and the rest is added or removed.
namespace admin::changes_detail
{
	namespace
	{
		// A photo's identity in its list: its key and which occurrence of it.
		std::string identity(const std::vector<album_photo>& photos, std::size_t index)
		{
			return photos[index].key + '\x1f' + std::to_string(occurrence(photos, index));
		}

		std::string photo_id(const std::string& prefix, const std::vector<album_photo>& photos, std::size_t index)
		{
			return album_photo_id(prefix, photos[index].key, occurrence(photos, index));
		}

		photo_words words_of(const album_photo& p)
		{
			return photo_words{.caption = p.caption, .words = p.words};
		}

		// Where a card goes in album order: after draft photo `after` (-1:
		// first), then removed photos after the draft photo they follow, by
		// their old place.
		using card_order = std::tuple<long long, int, std::size_t>;
	} // namespace

	int occurrence(const std::vector<album_photo>& photos, std::size_t index)
	{
		int n = 0;
		for(std::size_t i = 0; i <= index && i < photos.size(); ++i)
		{
			if(photos[i].key == photos[index].key)
			{
				++n;
			}
		}
		return n;
	}

	album_changes compare_album(const std::vector<album_photo>& live, const std::vector<album_photo>& draft,
	                            const std::string& album, const std::string& heading, const std::string& id_prefix)
	{
		album_changes out{.album = album, .heading = heading};
		for(const auto& p: draft)
		{
			out.final_keys.push_back(p.key);
		}

		// Match by identity.
		std::map<std::string, std::size_t> draft_at;
		for(std::size_t j = 0; j < draft.size(); ++j)
		{
			draft_at.emplace(identity(draft, j), j);
		}
		std::vector<long long>   live_match(live.size(), -1);
		std::vector<long long>   draft_match(draft.size(), -1);
		std::vector<std::string> live_order;
		for(std::size_t i = 0; i < live.size(); ++i)
		{
			const auto found = draft_at.find(identity(live, i));
			if(found != draft_at.end())
			{
				live_match[i]              = static_cast<long long>(found->second);
				draft_match[found->second] = static_cast<long long>(i);
				live_order.push_back(found->first);
			}
		}
		std::vector<std::string> draft_order;
		for(std::size_t j = 0; j < draft.size(); ++j)
		{
			if(draft_match[j] >= 0)
			{
				draft_order.push_back(identity(draft, j));
			}
		}
		const auto moved = moved_of(live_order, draft_order);

		// The kept photos (matched, not moved) are the anchors; a photo's gap
		// is how many anchors come before it in its own list, the same
		// number on both sides for the same stretch of album.
		const auto is_anchor_live = [&](std::size_t i) {
			return live_match[i] >= 0 && !moved.contains(identity(live, i));
		};
		const auto is_anchor_draft = [&](std::size_t j) {
			return draft_match[j] >= 0 && !moved.contains(identity(draft, j));
		};
		std::map<int, std::vector<std::size_t>> live_gaps, draft_gaps;
		{
			int gap = 0;
			for(std::size_t i = 0; i < live.size(); ++i)
			{
				if(is_anchor_live(i))
				{
					++gap;
				}
				else if(live_match[i] < 0)
				{
					live_gaps[gap].push_back(i);
				}
			}
			gap = 0;
			for(std::size_t j = 0; j < draft.size(); ++j)
			{
				if(is_anchor_draft(j))
				{
					++gap;
				}
				else if(draft_match[j] < 0)
				{
					draft_gaps[gap].push_back(j);
				}
			}
		}

		const auto                                       count = static_cast<int>(draft.size());
		std::vector<std::pair<card_order, photo_change>> cards;
		const auto draft_card = [&](std::size_t j, change_kind kind, std::string before_key,
		                            std::vector<field_change>         words,
		                            std::optional<media::place_words> before_words = std::nullopt) {
			cards.emplace_back(card_order{static_cast<long long>(j), 0, 0},
			                   photo_change{.kind         = kind,
			                                .before_key   = std::move(before_key),
			                                .after_key    = draft[j].key,
			                                .position     = static_cast<int>(j) + 1,
			                                .count        = count,
			                                .words        = std::move(words),
			                                .id           = photo_id(id_prefix, draft, j),
			                                .before_words = std::move(before_words),
			                                .after_words  = draft[j].words});
		};

		// Replaced, added and removed, gap by gap.
		for(const auto& [gap, gone]: live_gaps)
		{
			const auto in_draft = draft_gaps.find(gap);
			const auto pairs =
			  in_draft == draft_gaps.end() ? std::size_t{0} : std::min(gone.size(), in_draft->second.size());
			for(std::size_t n = 0; n < pairs; ++n)
			{
				const auto i = gone[n];
				const auto j = in_draft->second[n];
				draft_card(j, change_kind::replaced, live[i].key, words_changes(words_of(live[i]), words_of(draft[j])),
				           live[i].words);
			}
			for(std::size_t n = pairs; n < gone.size(); ++n)
			{
				const auto i = gone[n];
				// After the anchor before it, in the draft's order.
				long long after = -1;
				for(std::size_t k = i; k-- > 0;)
				{
					if(is_anchor_live(k))
					{
						after = live_match[k];
						break;
					}
				}
				cards.emplace_back(card_order{after, 1, i},
				                   photo_change{.kind         = change_kind::removed,
				                                .before_key   = live[i].key,
				                                .after_key    = {},
				                                .position     = static_cast<int>(i) + 1,
				                                .count        = static_cast<int>(live.size()),
				                                .words        = words_changes(words_of(live[i]), std::nullopt),
				                                .id           = photo_id(id_prefix, live, i),
				                                .before_words = live[i].words,
				                                .after_words  = std::nullopt});
			}
		}
		for(const auto& [gap, added]: draft_gaps)
		{
			const auto in_live = live_gaps.find(gap);
			const auto paired =
			  in_live == live_gaps.end() ? std::size_t{0} : std::min(added.size(), in_live->second.size());
			for(std::size_t n = paired; n < added.size(); ++n)
			{
				draft_card(added[n], change_kind::added, {}, words_changes(std::nullopt, words_of(draft[added[n]])));
			}
		}

		// Words changed, and the moves.
		int changed = 0;
		for(std::size_t j = 0; j < draft.size(); ++j)
		{
			if(draft_match[j] < 0)
			{
				continue;
			}
			const auto i        = static_cast<std::size_t>(draft_match[j]);
			auto       words    = words_changes(words_of(live[i]), words_of(draft[j]));
			const bool did_move = moved.contains(identity(draft, j));
			const bool reworded = !words.empty();
			if(reworded)
			{
				draft_card(j, change_kind::words_changed, live[i].key, std::move(words), live[i].words);
			}
			if(did_move)
			{
				out.moves.push_back(photo_move{.key   = draft[j].key,
				                               .label = album_photo_name(draft[j]),
				                               .from  = static_cast<int>(i) + 1,
				                               .to    = static_cast<int>(j) + 1});
			}
			if(did_move || reworded)
			{
				++changed;
			}
		}
		out.unchanged = static_cast<int>(live_order.size()) - changed;

		std::ranges::stable_sort(cards, {}, &std::pair<card_order, photo_change>::first);
		for(auto& card: cards)
		{
			out.photos.push_back(std::move(card.second));
		}
		return out;
	}

	std::set<std::string> moved_of(const std::vector<std::string>& live_order,
	                               const std::vector<std::string>& draft_order)
	{
		const auto n = live_order.size();
		const auto m = draft_order.size();
		// lengths[i][j]: the longest common subsequence of live_order[i..]
		// and draft_order[j..].
		std::vector<std::vector<int>> lengths(n + 1, std::vector<int>(m + 1, 0));
		for(std::size_t i = n; i-- > 0;)
		{
			for(std::size_t j = m; j-- > 0;)
			{
				lengths[i][j] = live_order[i] == draft_order[j] ? lengths[i + 1][j + 1] + 1
				                                                : std::max(lengths[i + 1][j], lengths[i][j + 1]);
			}
		}
		std::set<std::string> kept;
		for(std::size_t i = 0, j = 0; i < n && j < m;)
		{
			if(live_order[i] == draft_order[j])
			{
				kept.insert(live_order[i]);
				++i;
				++j;
			}
			else if(lengths[i + 1][j] >= lengths[i][j + 1])
			{
				++i;
			}
			else
			{
				++j;
			}
		}
		std::set<std::string>              moved;
		std::map<std::string, std::size_t> live_rank, draft_rank;
		for(std::size_t i = 0; i < n; ++i)
		{
			live_rank[live_order[i]] = i;
			if(!kept.contains(live_order[i]))
			{
				moved.insert(live_order[i]);
			}
		}
		for(std::size_t j = 0; j < m; ++j)
		{
			draft_rank[draft_order[j]] = j;
		}
		// A moved one's partner: the one that was where it went and went
		// where it was.
		for(const auto& id: std::set<std::string>{moved})
		{
			const auto went_to = draft_rank.at(id);
			if(went_to >= n)
			{
				continue;
			}
			const auto& other = live_order[went_to];
			if(draft_rank.at(other) == live_rank.at(id))
			{
				moved.insert(other);
			}
		}
		return moved;
	}

	namespace
	{
		const album_state* state_named(const draft_payload& payload, const std::string& album)
		{
			const auto it = std::ranges::find(payload.album_states, album, &album_state::album);
			return it == payload.album_states.end() ? nullptr : &*it;
		}
	} // namespace

	std::optional<std::vector<album_photo>> live_album(const draft_payload& live, const draft_payload& draft,
	                                                   const std::string& name)
	{
		if(name.empty())
		{
			return std::vector<album_photo>{};
		}
		if(const auto* state = state_named(live, name))
		{
			return state->photos;
		}
		if(const auto* state = state_named(draft, name))
		{
			return state->base;
		}
		return std::nullopt;
	}

	album_side published_photos(const album_state& state, const listed_key& listed)
	{
		album_side out;
		for(const auto& p: state.photos)
		{
			if(!listed(p.key))
			{
				if(!std::ranges::contains(state.base, p.key, &album_photo::key) &&
				   !std::ranges::contains(out.left_out, p.key))
				{
					out.left_out.push_back(p.key);
				}
				continue;
			}
			if(!std::ranges::contains(out.photos, p.key, &album_photo::key))
			{
				out.photos.push_back(p);
			}
		}
		return out;
	}

	std::optional<album_side> draft_album(const draft_payload& live, const draft_payload& draft,
	                                      const std::string& name, const listed_key& listed)
	{
		if(const auto* state = name.empty() ? nullptr : state_named(draft, name))
		{
			return published_photos(*state, listed);
		}
		auto photos = live_album(live, draft, name);
		if(!photos.has_value())
		{
			return std::nullopt;
		}
		return album_side{.photos = std::move(*photos), .left_out = {}};
	}

	std::optional<album_changes> album_diff(const std::optional<std::vector<album_photo>>& before,
	                                        const std::optional<album_side>& after, const std::string& album,
	                                        const std::string& heading, const std::string& id_prefix)
	{
		if(!before.has_value() || !after.has_value())
		{
			return std::nullopt;
		}
		auto out     = compare_album(*before, after->photos, album, heading, id_prefix);
		out.left_out = after->left_out;
		if(out.empty())
		{
			return std::nullopt;
		}
		return out;
	}
} // namespace admin::changes_detail

namespace admin
{
	std::string album_photo_id(std::string_view prefix, std::string_view key, int occurrence)
	{
		// FNV-1a, 64 bits, over the key, a separator no key holds, and the
		// occurrence.
		std::uint64_t hash = 0xcbf29ce484222325ULL;
		const auto    feed = [&hash](std::string_view bytes) {
      for(const char c: bytes)
      {
        hash ^= static_cast<unsigned char>(c);
        hash *= 0x100000001b3ULL;
      }
		};
		feed(key);
		feed("\x1f");
		feed(std::to_string(occurrence));
		return std::format("{}-{:016x}", prefix, hash);
	}
} // namespace admin
