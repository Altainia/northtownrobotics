#pragma once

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
		bool        decorative{false};

		media::place_words words() const
		{
			return media::place_words{.alt_text = alt_text, .credit = credit, .decorative = decorative};
		}

		bool operator==(const placement&) const = default;
	};

	struct album_change
	{
		std::string album;
		std::string key;
		bool        add{true};
		std::string caption;

		bool operator==(const album_change&) const = default;
	};

	struct draft_payload
	{
		std::string                snapshot_json;
		std::vector<placement>     placements;
		std::vector<album_change>  album_changes;
	};

	std::string                placements_to_json(const std::vector<placement>&);
	// Empty for anything malformed; never throws.
	std::vector<placement>     placements_from_json(const std::string&);
	std::string                album_changes_to_json(const std::vector<album_change>&);
	std::vector<album_change>  album_changes_from_json(const std::string&);
} // namespace admin
