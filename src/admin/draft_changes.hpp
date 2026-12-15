#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "admin/draft_payload.hpp"
#include "admin/entity_snapshot.hpp"
#include "diff/md_runs.hpp"

// What a draft changes compared with live, item by item and photo by photo
// (docs/superpowers/specs/2026-12-14-draft-changes-review-design.md): the
// model the changes view draws. Pure: no database and no widgets; the two
// payloads are all it reads.
//
// Every field that differs appears. A field with no drawing of its own is a
// field_change named by its JSON key in sentence case ("ribbon_color" is
// "Ribbon color") with its old and new values, never left out. What is never
// compared: the item's identity and state (`entity_kind`, `id`, `page_id`,
// `published`), a page's `nav_order` and a sponsor's `sort_order` (set on the
// Pages and Sponsors lists, never in a draft), and a section's `ordinal` (its
// place is its position in the list).
//
// Ids (`section_changes::id`, `photo_change::id`) are stable within one
// comparison and spelled on editor_anchors.hpp:
//   a section             section_anchor(id)                 section-12, section-new-1
//   a section's image     <section anchor>-image             section-12-image
//   a gallery's photo     album_photo_id(<section anchor>-album, key, n)   section-12-album-3f09…
//   a robot's hero        robot_hero_anchor                  robot-hero-image
//   a robot's photo       album_photo_id(robot_gallery_anchor, key, n)
//   a sponsor's logo      sponsor_logo_anchor                sponsor-logo-image
// where <n> is the photo's occurrence of its key, from 1, on the side it is
// drawn from (the draft's, or live's for a removed photo), so the same key
// twice in one album gives two ids. A removed photo's (key, n) is never an
// unmatched draft photo's, because those would have matched. A photo id
// never holds the key (a drafter may not be shown it): it is hashed, so the
// same photo has the same id at every reading.
namespace admin
{
	enum class change_kind
	{
		changed,
		added,
		removed,
		replaced,
		words_changed,
		moved,
	};

	// One field that differs. `text` is the word diff of the field as a
	// reader sees it: a Markdown field's (`markdown`) through diff::md_diff,
	// so formatting-only changes are format_notes; any other field's through
	// diff::word_diff, with no notes. `before` and `after` are the values as
	// stored (a Markdown field's source; Yes or No for a switch; a type's or
	// a display's label). `spacing_only` when the two differ only in
	// whitespace, decided on the stored text, and for Markdown only when
	// md_diff names no formatting change either: re-wrapping a paragraph is
	// spacing, but a paragraph split, a list made or lost, or a code block is
	// a change the reader sees (its format_notes), never spacing.
	struct field_change
	{
		std::string     field;
		diff::md_change text;
		std::string     before, after;
		bool            markdown{false};
		bool            spacing_only{false};
	};

	// An album photo, or an item's single image (a section's own, a robot's
	// hero, a sponsor's logo).
	struct photo_change
	{
		change_kind kind{change_kind::changed}; // added | removed | replaced | words_changed
		std::string before_key, after_key;      // empty on the side that has none
		// "Photo N of M" in the album as it will be (removed: its old
		// position, of the old count). 0 for an item's single image.
		int position{0}, count{0};
		// Caption (album photos only), Alt text, Credit, Decorative: the
		// ones that differ; for an added or removed photo, every one it has
		// (Decorative only when ticked).
		std::vector<field_change> words;
		std::string               id;
		// Each side's words in full (an album photo's entry, a place's live
		// words or the draft's placement): what its picture is described
		// with. nullopt on the side that has none, or a place with no words.
		std::optional<media::place_words> before_words, after_words;
	};

	// A photo whose place in the album changed: 1-based positions in live
	// and in the album as it will be; `label` its caption, else its key.
	struct photo_move
	{
		std::string key, label;
		int         from{0}, to{0};
	};

	struct album_changes
	{
		// The album as it will be, and the gallery section's heading (empty
		// for a robot's gallery, which has none of its own).
		std::string               album, heading;
		std::vector<photo_change> photos; // in album order, a removed photo where it was
		std::vector<photo_move>   moves;  // in the order of where they go
		int                       unchanged{0};
		std::vector<std::string>  final_keys; // the album as it will be
		// Photos the draft adds whose key the image list lacks (`listed`):
		// Publish leaves them out, so they are no card and not in the count,
		// but a reader may still want to know the draft named them. A photo
		// on the page whose key the list lacks is a Removed card instead.
		std::vector<std::string> left_out;

		bool empty() const { return photos.empty() && moves.empty() && left_out.empty(); }
	};

	struct section_changes
	{
		long long section_id{0};
		// 1-based, in the page as it will be (removed: where it was).
		int position{0};
		// Where the change is drawn among the draft's sections: how many of
		// them come before it. A section the draft holds is at its own index
		// (position - 1); a removed one sits after the kept, unmoved section
		// that came before it in live (0 when none did). The view folds the
		// unchanged sections around this, never placing a change again itself.
		int         sections_before{0};
		std::string type;                       // the type's label ("Text"), else its spelling
		std::string heading;                    // the draft's (removed: live's)
		change_kind kind{change_kind::changed}; // changed | added | removed | moved (moved may also carry fields)
		std::optional<int>           moved_from;
		std::vector<field_change>    fields;
		std::optional<photo_change>  image;
		std::optional<album_changes> album;
		std::string                  id;
	};

	struct item_changes
	{
		entity_kind               kind{entity_kind::page};
		std::vector<field_change> fields; // the item's own fields
		// A page's changed sections, in the page's order as it will be, a
		// removed one where it was.
		std::vector<section_changes> sections;
		int                          unchanged_sections{0};
		std::optional<photo_change>  image; // hero / logo
		std::optional<album_changes> album; // a robot's gallery

		bool empty() const;
	};

	// An album photo's id: `prefix` ("section-12-album", "robot-gallery-
	// album"), "-" and 16 hex digits hashed from the key and its occurrence.
	// The same photo gets the same id at every reading, and no id holds the
	// key, which a drafter may not be shown.
	std::string album_photo_id(std::string_view prefix, std::string_view key, int occurrence);

	// Whether Publish's album step will find `key` in the image list: listed
	// now, or a tray photo this draft's publish lists first.
	using listed_key = std::function<bool(const std::string& key)>;

	// `live` is live_payload(ctx, kind, id, &draft): the item as it is live,
	// with the live album of every album either payload names. `draft` is what
	// Publish would write: its album states rebased on the live album
	// (admin::rebased, every key counted as listed), as the editor draws them.
	// `listed` then does what merge_album_state's does at Publish: a state's
	// photo whose key it refuses is left out, as is a key's second
	// occurrence in one state (Publish keeps the first). An album no draft
	// state names is live's, untouched.
	//
	// A draft's place with no placement for the image it shows keeps that
	// place's live words, as Publish does. An album photo is matched by its key
	// and its occurrence of it (the first x with the first x), as
	// merge_album_state matches by key. What is left unmatched between the
	// same two photos that kept their place is paired in order as Replaced,
	// so where no photo kept its place (an album reversed) a removed photo and
	// an added one are paired across positions. A gallery's live album is
	// live's state for its name, else the draft state's base; an album neither
	// payload holds is not compared (its name's change is still a field). A
	// snapshot that does not read (an empty one: a robot never submitted)
	// compares as empty, so every field is added.
	item_changes compare(entity_kind kind, const draft_payload& live, const draft_payload& draft,
	                     const listed_key& listed);
} // namespace admin
