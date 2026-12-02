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
		// The image list's alt text the step was prefilled from, for a listed
		// image: Publish rewrites the image's alt text only when `alt_text`
		// differs from this — a change this person made — so an alt text
		// improved on /admin/media since the pick is not reverted. Empty for a
		// tray photo, and in a placement saved before this field existed
		// (whose differing alt text is then still applied, as it always was).
		std::string base_alt;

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
