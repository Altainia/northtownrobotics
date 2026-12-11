#pragma once

#include <cstddef>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "admin/draft_payload.hpp"
#include "media/asset.hpp"
#include "media/place.hpp"

// An album as a draft or working copy intends it: the whole list of its
// photos, in order, each with its caption and its words in this album, and
// the live album as it stood when the copy first touched it (`base`), so
// Publish can merge what changed live since rather than overwrite it.
//
// Stored in the draft's album column as {"albums": [...]}. A value in the old
// form (a JSON array of album_change, which drafts saved before this held) is
// read as legacy changes and turned into states against the live album at
// the read (states_from_legacy). Pure: no database, no Wt widgets.
namespace admin
{
	// The live album's photos, in order; empty for an album with none.
	using live_album_reader = std::function<std::vector<album_photo>(const std::string& album)>;

	std::string album_states_to_json(const std::vector<album_state>&);

	struct album_json
	{
		std::vector<album_state>  states;
		std::vector<album_change> legacy;
		bool                      is_legacy{false};
	};

	// An object root is the new form, an array root the old one; anything
	// malformed is empty. Never throws.
	album_json read_album_json(const std::string& text);

	// Applies old changes in order to the live album, one state per album
	// they name, base the live album. Each album:<name> placement whose key
	// one of that album's adds names is folded into the photo's entry (its
	// words, and its caption when the change carried none) and removed from
	// `placements`. A removal of a key the album lacks does nothing; an add
	// of a key it already holds sets that entry's caption (when given).
	std::vector<album_state> states_from_legacy(const std::vector<album_change>& changes,
	                                            std::vector<placement>& placements, const live_album_reader& live);

	// The entries of `album`, by ordinal then id.
	std::vector<album_photo> album_photos_of(const std::vector<media_item_entry>& items, const std::string& album);

	// What Publish (and the preview) make of a state against the live album
	// now: the copy's photos whose key `listed` holds, in the copy's order,
	// each still live taking live's caption when the copy's equals base's,
	// and live's words when the copy's equal base's; less a photo removed
	// live since base that the copy did not change; then every photo added
	// live since base that the copy does not hold, appended in live order.
	std::vector<album_photo> merge_album_state(const album_state& state, const std::vector<album_photo>& live,
	                                           const std::function<bool(const std::string&)>& listed);

	// Moves photos[from] to index `to`; nothing when either is out of range.
	void move_photo(std::vector<album_photo>& photos, std::size_t from, std::size_t to);

	// A photo's name in sentences: its caption, else its key.
	std::string album_photo_name(const album_photo&);

	// "Position 4 of 8 — after “Pit crew”, before “Awards”", or "The only
	// photo in this album"; empty for an index out of range.
	std::string position_sentence(const std::vector<album_photo>& photos, std::size_t index);

	// Whether Submit and Publish ask for this photo's words: it is new to the
	// album since base, or the copy changed its words. A caption change or a
	// move asks nothing.
	bool photo_needs_words(const album_state& state, const album_photo& photo);

	// Drops each state for an album the copy no longer shows, and each whose
	// merge with the live album now (every key counted as listed) equals it
	// (keys, order, captions and words): nothing of the copy's own is left.
	// An empty `live` (the image list could not be read) drops only the
	// albums not shown.
	void prune_album_states(std::vector<album_state>& states, const std::set<std::string>& names_shown,
	                        const live_album_reader& live);

	// The state rebased on `live_now`: base becomes `live_now` and photos the
	// merge with it (every key counted as listed, so a deleted image stays to
	// be seen), which means at Publish what the state meant before. The
	// album editor draws and edits a state this way, so its grid holds what
	// Publish would and a move counts positions in it.
	album_state rebased(const album_state& state, const std::vector<album_photo>& live_now);

	// The state for `album`, rebased on `live_now`, or made (base and photos
	// both `live_now`) when there is none.
	album_state& state_for(std::vector<album_state>& states, const std::string& album,
	                       const std::vector<album_photo>& live_now);
} // namespace admin
