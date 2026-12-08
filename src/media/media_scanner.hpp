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
		int                      places_upserted{0};
		int                      assets_removed{0};
		int                      media_items_removed{0};
		int                      alumni_removed{0};
		int                      staff_removed{0};
		int                      places_removed{0};
		std::vector<std::string> errors;

		// True when errors prevented reconciliation from running. Pruning is
		// deliberately all-or-nothing: any error disables it for every category, so
		// a malformed manifest cannot be mistaken for "everything was removed".
		// The caller must say so out loud — a takedown that silently did not apply
		// is the worst failure this store has.
		bool reconciliation_skipped{false};
	};

	// Read <media_dir>/manifest.json and upsert its contents into db. Never
	// throws: a malformed manifest, a missing file, or a malformed place is
	// reported through scan_result::errors so startup can log and continue.
	// A content place's words (the manifest's "places") are mirrored and
	// reconciled like every other category.
	//
	// Parsing and field-level validation live in manifest_document.hpp, so this
	// is a thin composition: parse, validate, upsert what validated, then
	// reconcile. That split is what lets the CMS run the identical validator
	// against a candidate document before it writes one.
	//
	// The manifest is the source of truth: on a CLEAN scan (errors.empty()),
	// any tier-2 row whose identity is no longer present in the manifest is
	// removed — this is how a takedown request (a mentor or alumnus asking to
	// be removed) actually takes effect. A scan that reported ANY error skips
	// reconciliation entirely, so a typo or partial parse failure can never be
	// mistaken for "everything was removed" and wipe the store.
	scan_result scan(media_db& db, const std::filesystem::path& media_dir);

	// Referenced keys with no asset in the store, sorted. Backs the
	// unresolved-key gate: assets are absent at build time by design, so this
	// check runs at startup and in the end-to-end suite instead.
	std::vector<std::string> find_unresolved(media_db& db, const std::vector<std::string>& referenced_keys);
} // namespace media
