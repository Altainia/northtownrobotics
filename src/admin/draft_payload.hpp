#pragma once

#include <map>
#include <string>
#include <vector>

#include "media/place.hpp"

namespace admin
{
	// One placed image, described where it is used: a draft keeps the alt
	// text, credit and Decorative tick a person gave the place the image is
	// shown (a section, a robot's hero, a sponsor's logo, an album photo),
	// never the file. Publishing writes them to that place alone
	// (draft_publish_steps.hpp's write_place_words).
	struct placement
	{
		// "section:<id>" or "section:new-<n>", "robot-hero",
		// "sponsor-logo", "album:<name>".
		std::string where;
		// The image the words describe: they count only while the place
		// shows it.
		std::string key;
		std::string alt_text;
		std::string credit;
		std::string caption; // album placements only
		bool        from_tray{false};
		// Drawn with alt="" and asked for no alt text.
		bool decorative{false};

		media::place_words words() const
		{
			return media::place_words{.alt_text = alt_text, .credit = credit, .decorative = decorative};
		}

		bool operator==(const placement&) const = default;
	};

	// A change to an album in the old form: drafts saved before album
	// states held a list of these (album_state.hpp reads them, never writes
	// them).
	struct album_change
	{
		std::string album;
		std::string key;
		bool        add{true};
		std::string caption;

		bool operator==(const album_change&) const = default;
	};

	// One photo of an album as a draft intends it: its caption and its
	// words in this album.
	struct album_photo
	{
		std::string        key;
		std::string        caption;
		media::place_words words;

		bool operator==(const album_photo&) const = default;
	};

	// An album as a draft or working copy intends it (album_state.hpp): the
	// whole list of its photos, in order, and the live album as it stood when
	// the copy first touched it, so Publish merges what changed live since.
	struct album_state
	{
		std::string              album;
		std::vector<album_photo> base;
		std::vector<album_photo> photos;

		bool operator==(const album_state&) const = default;
	};

	struct draft_payload
	{
		std::string            snapshot_json;
		std::vector<placement> placements;
		// One per album the copy or draft has touched (album_state.hpp);
		// stored in the album_changes_json column.
		std::vector<album_state> album_states;
		// A working copy's typing that its entry cannot hold (an event's date
		// or time picker that does not read), by field id: kept so nothing
		// typed lives only in the browser, and put back into the fields on
		// restore. Submit, Publish and Preview refuse while any is present.
		// Only a working copy stores it (unsaved_copy.raw_fields_json); a
		// draft never holds one.
		std::map<std::string, std::string> raw_fields;

		bool operator==(const draft_payload&) const = default;
	};

	std::string placements_to_json(const std::vector<placement>&);
	// Empty for anything malformed; never throws.
	std::vector<placement> placements_from_json(const std::string&);
	// The old form, for album_state.hpp's reading of it. Empty for anything
	// malformed; never throws.
	std::vector<album_change> album_changes_from_json(const std::string&);
	// A JSON object of field id to text; empty (no JSON at all) for none.
	std::string raw_fields_to_json(const std::map<std::string, std::string>&);
	// Empty for anything malformed, and a member whose value is not text is
	// left out; never throws.
	std::map<std::string, std::string> raw_fields_from_json(const std::string&);
} // namespace admin
