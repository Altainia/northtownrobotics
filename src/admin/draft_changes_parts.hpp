#pragma once

#include <Wt/Json/Object.h>

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "admin/draft_changes.hpp"
#include "admin/draft_payload.hpp"

// The pieces the changes model's three files share: draft_changes_fields.cpp
// (a field, a photo's words, a place's one image, the snapshot as JSON),
// draft_changes_albums.cpp (album photos) and draft_changes.cpp (sections and
// items). Internal to them: the model's callers read draft_changes.hpp.
namespace admin::changes_detail
{
	// One field, before and after: its word diff (md_diff for Markdown, else
	// word_diff) and whether only its spacing changed. Called for two values
	// that differ.
	field_change text_change(std::string field, std::string before, std::string after, bool markdown);

	// "Yes" or "No".
	std::string yes_no(bool value);

	// What an image place or album photo says: its caption (an album photo's
	// only) and its words.
	struct photo_words
	{
		std::optional<std::string> caption; // nullopt: a place with none (an item's image)
		media::place_words         words;
	};

	// Caption, Alt text, Credit, Decorative, in that order: those that differ
	// between `before` and `after`, or, with one side absent (an added or a
	// removed photo), every one the other side has (Decorative only when
	// ticked).
	std::vector<field_change> words_changes(const std::optional<photo_words>& before,
	                                        const std::optional<photo_words>& after);

	// An album's photos compared: `live` the album as it is, `draft` as it
	// will be. Photo ids are album_photo_id(id_prefix, key, occurrence).
	album_changes compare_album(const std::vector<album_photo>& live, const std::vector<album_photo>& draft,
	                            const std::string& album, const std::string& heading, const std::string& id_prefix);

	// The 1-based occurrence of photos[index]'s key among photos[0..index].
	int occurrence(const std::vector<album_photo>& photos, std::size_t index);

	// Of the items in both lists (unique ids, each in both), those that moved:
	// every one outside a longest common subsequence of the two orders, plus
	// the partner of a moved one that took its place (two swapped side by side
	// are both moved, though a subsequence keeps one). The rest kept their
	// order. Small inputs only (a page's sections, an album's photos).
	std::set<std::string> moved_of(const std::vector<std::string>& live_order,
	                               const std::vector<std::string>& draft_order);
	// A snapshot as a JSON object; empty for empty or malformed text.
	Wt::Json::Object parse_object(const std::string& text);

	// obj[key] as a person reads it: text as it is, Yes or No, a number
	// without a needless ".0", anything else as JSON; empty when absent.
	std::string text_at(const Wt::Json::Object& obj, const std::string& key);

	// A field with a drawing of its own: its JSON key and its name.
	struct field_spec
	{
		std::string_view key;
		std::string_view name;
		bool             markdown{false};
	};

	// The fields `specs` name, in that order, then every other key either
	// side holds that is neither named nor in `skip`, named by its key in
	// sentence case ("sort_order" is "Sort order"): each one that differs.
	void compare_fields(const Wt::Json::Object& live, const Wt::Json::Object& draft,
	                    const std::vector<field_spec>& specs, const std::set<std::string>& skip,
	                    std::vector<field_change>& out);

	// A place showing one image (a section's own, a robot's hero, a sponsor's
	// logo) at placement `where`: what changed about it, or nothing. The
	// draft's place with no placement for the image live shows keeps live's
	// words, as Publish does.
	std::optional<photo_change> image_change(const draft_payload& live, const draft_payload& draft,
	                                         std::string_view where, const std::string& before_key,
	                                         const std::string& after_key, std::string id);

	// The album `name` as it is live: live's state, else the draft state's
	// base (the live album when the copy began); nullopt when neither says.
	// No photos for no album (an empty name).
	std::optional<std::vector<album_photo>> live_album(const draft_payload& live, const draft_payload& draft,
	                                                   const std::string& name);

	// An album as Publish will leave it, and the photos the draft adds that
	// Publish leaves out (album_changes::left_out).
	struct album_side
	{
		std::vector<album_photo> photos;
		std::vector<std::string> left_out;
	};

	// What Publish's merge makes of a state's photos (it is rebased on live
	// already): those `listed` holds, each key once, the first kept. A refused
	// photo the state's base lacks is left out; one it holds is simply gone,
	// so the comparison shows it removed.
	album_side published_photos(const album_state& state, const listed_key& listed);

	// The album `name` as the draft will show it: the draft's state as Publish
	// will write it, else as it is live.
	std::optional<album_side> draft_album(const draft_payload& live, const draft_payload& draft,
	                                      const std::string& name, const listed_key& listed);

	// compare_album when both sides are known, and nothing when it finds no
	// change.
	std::optional<album_changes> album_diff(const std::optional<std::vector<album_photo>>& before,
	                                        const std::optional<album_side>& after, const std::string& album,
	                                        const std::string& heading, const std::string& id_prefix);
} // namespace admin::changes_detail
