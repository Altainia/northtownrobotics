#pragma once

#include <string>
#include <vector>

namespace admin
{
	// One placed image, its alt text kept with its use (a draft keeps the
	// alt text and credit a person typed against the place the image is used,
	// not against the file).
	struct placement
	{
		// "section:<id>" or "section:new-<n>", later "robot-hero",
		// "sponsor-logo", "album:<name>".
		std::string where;
		std::string key;
		std::string alt_text;
		std::string credit;
		std::string caption; // album placements only
		bool        from_tray{false};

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
