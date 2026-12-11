#pragma once

#include <Wt/WWidget.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "media/manifest_document.hpp"
#include "media/media_db.hpp"
#include "media/upload_guard.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// What /admin/media (admin/media_library_view.cpp) and the dashboard
	// ask of the image list, with no widget involved: uploads, deletes and
	// the review actions. The manifest stays authoritative: every save goes
	// through media::manifest_writer, which validates the candidate document
	// in memory, refuses if the file changed underneath, backs up, replaces
	// atomically and re-scans. Staff and alumni are the people screen's
	// (people_editor), because deleting a person is a takedown.

	// An asset's key as an element id part (letters, digits, '_' and '-').
	// Keys may hold '.', and the one-to-one rule keeps two keys from sharing
	// an id: every other character, and '_' itself, becomes '_' and its two
	// hex digits ("logo.site" is "logo_2esite").
	std::string asset_id_part(const std::string& key);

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
	//
	// No alt text is asked: an image carries none; each place it is shown
	// has its own words (media::place_words).
	//
	// A key already in the image list is a re-upload (existing_key::replace,
	// /admin/media's own form): the entry takes the new file. When the new file's name differs from the old one's (a JPEG
	// re-uploaded as a PNG, or an image adopted under its original name), the
	// old file is deleted once the new entry is finished — unless another
	// entry still names it — so it is never left in img/, unlisted and public.
	//
	// existing_key::refuse is the image picker's: its Add tab adds an image,
	// and a key another robot or sponsor already uses is refused rather than
	// silently replacing that image everywhere it appears.
	enum class existing_key
	{
		replace,
		refuse,
	};
	//
	// `notes_out`, when given, receives strip_result::notes on success: what
	// the SVG cleaner removed that a person would see is missing. Every
	// success announcement shows them, through notes_sentence.
	std::string accept_upload(const render_context& ctx, const std::string& asset_key, const std::string& file_bytes,
	                          existing_key              on_existing = existing_key::replace,
	                          std::vector<std::string>* notes_out   = nullptr);

	// What is wrong with `asset_key` as an upload's key, before any file is
	// read: blank, a photo tray key, one that makes no file name, or (for
	// existing_key::refuse) one already in the image list; empty when none
	// is. accept_upload asks the same again when the file arrives.
	std::string upload_key_refusal(const render_context& ctx, const std::string& asset_key,
	                               existing_key on_existing);

	// media::notes_sentence (upload_guard.hpp), which a task attachment's
	// announcement uses too.
	using media::notes_sentence;

	// Deletes the asset `key` from the image list, with the gallery entries
	// that use it, and then deletes the file it named. Returns an error
	// message, empty on success (including when the key was already gone).
	//
	// The manifest is written FIRST and the file deleted second: a failed file
	// delete then leaves a file nothing names, which the dashboard lists,
	// rather than an entry naming nothing, which fails validation and disables
	// every takedown. A file that another remaining entry still names is kept.
	std::string delete_asset_and_file(const render_context& ctx, const std::string& key);

	// The two halves of delete_asset_and_file, for a caller whose manifest
	// save carries more than the image's removal — the people screen's
	// takedown removes a person and their photo's entry in ONE save, so the
	// photo never outlives the person between two writes.
	//
	// detach_asset removes the asset `key`, every gallery entry naming it and
	// every place whose words were written for it, from `doc` in memory
	// (nothing is written). It returns the path the
	// removed entry named ("img/<...>" or "pending/<...>"), or nullopt when
	// `key` is not in the image list.
	std::optional<std::string> detach_asset(media::manifest_document& doc, const std::string& key);

	// Once a save has removed the image `key`: out of every working copy and
	// every draft that still names it (draft_db::strip_key_from_unsaved,
	// strip_key_from_drafts; an album base's removed photo, a copy's use
	// under a takedown), logged when it could not be.
	void strip_deleted_key(const render_context& ctx, const std::string& key);

	// What became of the file a detached entry named.
	enum class file_fate
	{
		none,    // the entry was already gone, so no file was known
		deleted, // removed, or already absent
		shared,  // kept: another remaining entry names it
		failed,  // the entry is gone and the file is still there
	};

	// The file `relative_path` named, deleted now that `doc` (as just
	// saved) no longer needs it — unless an entry other than `except_key`
	// still names it (media::path_named_by_other_entry, canonically), in
	// which case it is kept. Call it only AFTER the manifest write that
	// detached the entry, so a failure leaves a file nothing names (which the
	// dashboard lists), never an entry naming nothing.
	//
	// An unfinished upload interrupted after step 3 also has its published
	// copy in img/, which is served. It belonged to that entry alone (a
	// re-upload's previous image, or the upload's own copy), so it goes too
	// — unless, again, another entry names it.
	file_fate remove_unnamed_file(const render_context& ctx, const media::manifest_document& doc,
	                              const std::string& relative_path, const std::string& except_key);

	// delete_asset_and_file, with what a confirmation needs to say, counted
	// against the FRESHLY reloaded document rather than what a screen was
	// showing when it rendered. Refused, writing nothing, while a draft or
	// someone's working copy uses the image.
	struct asset_deletion
	{
		// Empty on success. Set alongside `saved` when the manifest write
		// happened and something after it did not.
		std::string error;
		bool        saved{false};
		int         gallery_entries{0};
		file_fate   file{file_fate::none};
	};
	asset_deletion delete_asset_entry(const render_context& ctx, const std::string& key);

	// ── The dashboard's review actions (admin/media_review.hpp) ────────────
	//
	// Each re-reads the manifest when it runs, never trusting what the
	// dashboard showed when it rendered: a row someone else resolved since is
	// refused with a sentence saying so, and nothing else is touched. Each
	// returns an error message, empty on success, accept_upload-style.
	//
	// None of them is recorded in the admin history: a key or filename can
	// name a person (tier 2), and the manifest backups are the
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
	// go through accept_upload's rules (JPEG, PNG, WebP or SVG by their
	// bytes, 8 MB, metadata stripped) and are rewritten stripped, by rename,
	// before the entry is saved. A file in img/ keeps its name; one in
	// pending/ is entered naming pending/ and then finished into img/ by
	// media::finish_pending_upload, exactly as an upload's last steps are,
	// and is refused when its img/ name is already taken. A key already in
	// the image list is refused, naming it. The same refusals as
	// delete_unlisted_file apply first.
	//
	// `notes_out` is accept_upload's: the strip's notes, on success.
	std::string adopt_unlisted_file(const render_context& ctx, const std::string& relative_path,
	                                const std::string& key, std::vector<std::string>* notes_out = nullptr);

	// Whether the file at `relative_path` could be adopted, asked when the
	// review popup opens, so a file that can only be deleted says so before
	// anyone fills in a form; adopt_unlisted_file applies the same rules again
	// itself. Three answers, because they call for three different popups:
	struct adoption_check
	{
		// Why not, as a whole sentence; empty when it might be adopted.
		std::string refusal;
		// The file is there and unlisted, but breaks the upload rules (too
		// large, not a JPEG, PNG, WebP or SVG by its bytes, or a temporary an
		// upload or adoption writes): it can only be deleted.
		bool only_delete{false};
		// Someone else resolved it: the file is gone, or an entry names it
		// now. Nothing is left to do but close.
		bool gone{false};
	};
	adoption_check check_adoption(const render_context& ctx, const std::string& relative_path);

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
