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
	// Returns an error message, empty on success. The ORDER matters: the file is
	// written to media/pending/ (served by nothing) BEFORE the manifest entry,
	// so a failure never leaves an entry pointing at a missing file, and it
	// reaches media/img/ (served straight from disk) only AFTER an entry names
	// it. The five steps are in media/media_store.hpp. A failure before the
	// entry is saved removes the staged file; one after leaves an unfinished
	// upload, which is still a valid manifest and is finished at startup.
	std::string accept_upload(const render_context& ctx,
	                          const std::string&    asset_key,
	                          const std::string&    alt_text,
	                          const std::string&    file_bytes);

	// Deletes the asset `key` from the image list, with the gallery entries
	// that use it, and then deletes the file it named. Returns an error
	// message, empty on success (including when the key was already gone).
	//
	// The manifest is written FIRST and the file deleted second: a failed file
	// delete then leaves a file nothing names, which the dashboard lists,
	// rather than an entry naming nothing, which fails validation and disables
	// every takedown. A file that another remaining entry still names is kept.
	std::string delete_asset_and_file(const render_context& ctx, const std::string& key);

	// Files under <media_dir>/img/ that no asset names, sorted, relative to the
	// media directory.
	std::vector<std::string> find_orphan_files(media_db& db, const std::filesystem::path& media_dir);
} // namespace admin
