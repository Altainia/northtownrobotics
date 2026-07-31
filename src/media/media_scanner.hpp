#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "media_db.hpp"

namespace media
{
	inline constexpr const char* manifest_filename = "manifest.json";

	struct scan_result
	{
		int                      assets_upserted{0};
		int                      media_items_upserted{0};
		int                      alumni_upserted{0};
		int                      staff_upserted{0};
		std::vector<std::string> errors;
	};

	// Read <media_dir>/manifest.json and upsert its contents into db. Never
	// throws: a malformed manifest, a missing file, or missing alt text is
	// reported through scan_result::errors so startup can log and continue.
	scan_result scan(media_db& db, const std::filesystem::path& media_dir);

	// Referenced keys with no asset in the store, sorted. Backs the
	// unresolved-key gate: assets are absent at build time by design, so this
	// check runs at startup and in the end-to-end suite instead.
	std::vector<std::string> find_unresolved(media_db& db, const std::vector<std::string>& referenced_keys);
} // namespace media
