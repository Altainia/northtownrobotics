#pragma once

#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <string_view>

#include "media/media_store.hpp"
#include "media/tray_db.hpp"

namespace media
{
	// Neutral key "photo.<date>-<n>", n the lowest positive integer unused by
	// `taken` (the union of the manifest's keys, the tray's and every draft's
	// placements). Never derived from an uploaded name.
	std::string next_tray_key(std::string_view yyyy_mm_dd, const std::set<std::string>& taken);

	// Sniff, strip_metadata (the gate and the SVG cleaner), shrink_image on
	// the ORIGINAL bytes for a raster, then write media/tray/<date>-<n>.<ext>
	// by temp file and rename, then the row. No alt text is asked for. `date`
	// is the local date in the team's zone, YYYY-MM-DD. "" on success, else
	// the refusal sentence; a refusal leaves no file and no row.
	std::string accept_tray_upload(tray_db&                      tray,
	                               const std::filesystem::path&  media_dir,
	                               const std::set<std::string>&  taken_keys,
	                               const std::string&            bytes,
	                               const std::string&            original_name,
	                               long long                     uploader,
	                               std::string_view              date,
	                               tray_photo*                   out = nullptr);

	// Takes the tray's write lock, then asks `in_use` (when given), then
	// removes the file (contained by resolve_within), then the row, and
	// commits. "" on success, else a sentence; a sentence from `in_use` keeps
	// the file and the row and is answered as it is. `in_use` runs under the
	// lock, which is the database file's: drafts and working copies live in
	// the same file, so none can start using the photo between its answer and
	// the delete. A database failure never throws: a lock not had within the
	// busy timeout says to try again and has touched neither the file nor the
	// row; any other failure before the file went says nothing was removed;
	// one after it says the file went and the photo is still listed.
	std::string delete_tray_photo(tray_db& tray, const std::filesystem::path& media_dir, long long id,
	                              const std::function<std::string(const tray_photo&)>& in_use = {});
} // namespace media
