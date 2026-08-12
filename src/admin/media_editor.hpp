#pragma once

#include <Wt/WWidget.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "media/media_db.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/media — the assets and media items in media/manifest.json.
	//
	// The manifest stays authoritative. Every save goes through
	// media::manifest_writer, which validates the candidate document in memory,
	// refuses if the file changed underneath, backs up, replaces atomically and
	// re-scans. Nothing here writes the file or the tier-2 tables directly.
	//
	// Staff and alumni are NOT here: people_editor owns them, because deleting
	// a person is a takedown that purges the backup directory and deleting an
	// asset is an edit. Two screens, because they are two operations.
	std::unique_ptr<Wt::WWidget> make_media_editor(const render_context& ctx);

	// Everything an upload does, with no widget involved, so the rules are
	// testable without driving a WFileUpload — which spools to a temp file and
	// cannot be exercised under Wt::Test.
	//
	// Returns an error message, empty on success. The ORDER matters and is the
	// opposite of the intuitive one: the file is written BEFORE the manifest
	// entry, so a failure never leaves an entry pointing at a missing file. An
	// orphaned file with no entry is harmless and is surfaced on the dashboard.
	std::string accept_upload(const render_context& ctx,
	                          const std::string&    asset_key,
	                          const std::string&    alt_text,
	                          const std::string&    file_bytes);

	// Files under <media_dir>/img/ that no asset names, sorted, relative to the
	// media directory.
	std::vector<std::string> find_orphan_files(media_db& db, const std::filesystem::path& media_dir);
} // namespace admin
