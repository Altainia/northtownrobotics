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

	// ── The dashboard's review actions (admin/media_review.hpp) ────────────
	//
	// Each re-reads the manifest when it runs, never trusting what the
	// dashboard showed when it rendered: a row someone else resolved since is
	// refused with a sentence saying so, and nothing else is touched. Each
	// returns an error message, empty on success, accept_upload-style.
	//
	// None of them is recorded in the admin history: a key, alt text or
	// filename can name a person (tier 2), and the manifest backups are the
	// record, as for every other media edit.

	// Deletes an image file no image-list entry names: `relative_path` is
	// "img/<...>" or "pending/<...>" as media::unlisted_file gives it. Refused
	// when the manifest cannot be read (whether it is listed cannot then be
	// told), when the file is outside img/ or pending/ after its symlinks are
	// resolved (media::resolve_within), when an entry now names it, and when
	// it is already gone. The name itself is deleted, so a symlink is removed
	// rather than the file it points at.
	std::string delete_unlisted_file(const render_context& ctx, const std::string& relative_path);

	// Enters an unlisted file into the image list as `key`. The file's bytes
	// go through accept_upload's rules (alt text required, JPEG/PNG by their
	// bytes, 8 MB, metadata stripped) and are rewritten stripped, by rename,
	// before the entry is saved. A file in img/ keeps its name; one in
	// pending/ is entered naming pending/ and then finished into img/ by
	// media::finish_pending_upload, exactly as an upload's last steps are,
	// and is refused when its img/ name is already taken. A key already in
	// the image list is refused, naming it. The same refusals as
	// delete_unlisted_file apply first.
	std::string adopt_unlisted_file(const render_context& ctx,
	                                const std::string&    relative_path,
	                                const std::string&    key,
	                                const std::string&    alt_text,
	                                const std::string&    credit);

	// Why the file at `relative_path` could never be adopted — too large, not
	// a JPEG or PNG by its bytes, or a temporary an upload in progress is
	// writing — or "" when it might be. The review popup asks this when it
	// opens, so a file that can only be deleted says so before anyone fills
	// in a form; adopt_unlisted_file applies the same rules again itself.
	std::string adoption_refusal(const render_context& ctx, const std::string& relative_path);

	// Removes an image nothing uses: delete_asset_and_file, after checking
	// against the content and manifest as they are NOW that the entry still
	// exists and that nothing refers to it.
	std::string remove_unused_image(const render_context& ctx, const std::string& key);

	// Whether a dashboard row still belongs on its list, from a fresh read.
	// False only when someone else RESOLVED it: the file is gone or an entry
	// names it now; the image is gone from the list or something uses it now.
	// The review popup asks after a refusal, so such a row leaves the list
	// when the popup closes. A refusal that resolves nothing — the manifest
	// cannot be read, a link leads outside img/ — answers true: the row stays.
	bool is_still_unlisted(const render_context& ctx, const std::string& relative_path);
	bool is_still_unused(const render_context& ctx, const std::string& key);
} // namespace admin
