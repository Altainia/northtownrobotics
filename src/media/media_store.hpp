#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "manifest_document.hpp"
#include "manifest_writer.hpp"
#include "resolve_within.hpp"

namespace media
{
	// media/pending/: where an upload waits until its manifest entry exists.
	//
	// media/img/ is served straight from disk (Caddy, and media_resource), so a
	// file there is public whether or not anything names it. pending/ is served
	// by nothing. An upload therefore runs in five steps, each leaving a
	// manifest that validate_manifest accepts, because the file each entry
	// names always exists:
	//   1. the stripped file is written to a temporary and renamed over
	//      pending/<file> (never written in place: see accept_upload);
	//   2. the entry is saved naming pending/<file>;
	//   3. the file is hard-linked (or copied) to img/<file>;
	//   4. the entry is saved again naming img/<file>;
	//   5. the pending/ copy is removed.
	// A failure at 1 or 2 removes the pending file. An entry still naming
	// pending/ after that is an UNFINISHED upload: steps 3 to 5 are what
	// finish_pending_upload runs, each skipped if it is already done.
	//
	// Created on first use, like media/tasks/, never provisioned up front.
	inline constexpr std::string_view pending_dirname = "pending";

	// The photo tray's files (drafts spec section 4): uploaded without a draft,
	// in no manifest entry, served only through /unlisted/tray/. Created on
	// first upload, outside git like the rest of media/.
	inline constexpr std::string_view tray_dirname = "tray";

	// "pending/<file>" names an unfinished upload.
	bool is_pending_path(std::string_view relative_path);

	// The file an asset's `path` names, under media_dir — or nullopt when
	// is_store_relative_path (manifest_document.hpp, the rule validate_manifest
	// applies too) refuses it. Everything here that copies, renames or deletes a file goes
	// through this first, so a hand-edited manifest cannot point a delete at
	// manifest.json or the database.
	std::optional<std::filesystem::path> store_file(const std::filesystem::path& media_dir,
	                                                const std::string&           relative_path);

	// Finishes ONE key's unfinished upload: steps 3 to 5 above. Returns "" on
	// success, and also when there is nothing to do (no such entry, or one
	// that already names img/). Every message is key-free and filename-free,
	// because a key or a filename can name a person and these reach a log.
	//
	// A failure at step 3 leaves the entry naming pending/, which is still a
	// valid manifest; it is tried again on the next call.
	std::string finish_pending_upload(manifest_writer&             writer,
	                                  const std::filesystem::path& media_dir,
	                                  const std::string&           key);

	// The smaller copy of the image at `relative` (small_copy.hpp), made to
	// match it: written beside it (a temporary in pending/, renamed into
	// img/, so it never appears half-written) for a raster larger than the
	// copy, and removed for anything else, so a smaller photo under the same
	// name never keeps a larger one's copy. Called once the image is in img/
	// and before the save that lists it there, whose rescan records it
	// (asset_entry::small_copy). Returns "" on success or when there is
	// nothing to do; otherwise a key-free sentence. A failure is never fatal
	// to its caller: the image is listed without a copy, none is offered,
	// and the startup fill-in tries again.
	//
	// A copy-shaped path another entry of `doc` names (an image listed as
	// img/x.800.jpg) is that image's file, never this one's copy: it is left
	// alone, so `doc` is the list as it will stand, and `except_key` the
	// image's own key.
	std::string refresh_small_copy(const std::filesystem::path& media_dir,
	                               const std::string&           relative,
	                               const manifest_document&     doc,
	                               const std::string&           except_key);

	// Removes the copy of the image at `relative`, if it has one on disk.
	// Every delete of an img/ file calls it, after the file itself.
	// Not when another entry of `doc` (but `except_key`) names the copy's path.
	void remove_small_copy(const std::filesystem::path& media_dir,
	                       const std::string&           relative,
	                       const manifest_document&     doc,
	                       const std::string&           except_key);

	// What fill_in_image_sizes did: how many entries it sized, how many
	// smaller copies it made, and why it could not, as key-free sentences for
	// the log.
	struct size_fill_in
	{
		int                      filled{0};
		int                      copies{0};
		std::vector<std::string> errors;
	};

	// Startup, once the alt-text migration, the scan and the unfinished
	// uploads are done (main): every listed raster image whose width or
	// height is 0 gets both, read from its file's header (image_size), in one
	// save through `writer` (so backed up, and mirrored into the database).
	// Uploads and adoptions record them since the browser-shrink work; this
	// sizes what came before, and a hand-provisioned manifest. An SVG, an
	// unfinished pending/ entry and a file that does not read keep 0 ("not
	// known": no width or height is drawn). Nothing to size is no save; a
	// manifest with errors is left alone and said once. It also makes the
	// smaller copy (refresh_small_copy) of every listed img/ raster larger
	// than the copy that has none on disk, and removes the stale copy beside
	// one that is not (never a path another entry names), before that save,
	// whose rescan records them; with copies made or removed and nothing
	// sized, or the save refused, it rescans alone.
	// Kept after the upgrade paths go: a hand-provisioned image has neither.
	size_fill_in fill_in_image_sizes(manifest_writer& writer, const std::filesystem::path& media_dir);

	// resolve_within, the containment rule, is in resolve_within.hpp.

	// The key of the image-list entry that names `relative`, compared by
	// spelling and as the canonical file each resolves to — so neither a
	// symlink to a listed image, nor an entry spelling its path oddly, makes
	// a listed file look unlisted. Every entry counts, valid or not, an
	// unfinished pending/ upload included — and an entry naming
	// pending/<file> also names img/<file>, its published copy, which exists
	// between steps 3 and 4. nullopt when none does.
	std::optional<std::string> entry_naming(const manifest_document&     doc,
	                                        const std::filesystem::path& media_dir,
	                                        const std::string&           relative);

	// finish_pending_upload for every entry whose path names pending/. Returns
	// one message per distinct reason an upload could not be finished — the
	// messages are key-free, so several uploads blocked by one obstacle give
	// one sentence, not one each — or one if the manifest could not be read
	// at all; empty when everything is finished.
	std::vector<std::string> finish_pending_uploads(manifest_writer& writer, const std::filesystem::path& media_dir);

	// True when an asset other than `except_key` names `relative_path`, by
	// entry_naming's comparison (spelling, an unfinished upload's published
	// copy, or the same canonical file — so an entry naming a symlink to the
	// file counts). A file still named by a remaining entry is never deleted:
	// the entry would then name nothing, which is a manifest error, which
	// disables every takedown. An empty `except_key` excepts nothing.
	bool path_named_by_other_entry(const manifest_document&     doc,
	                               const std::filesystem::path& media_dir,
	                               const std::string&           relative_path,
	                               const std::string&           except_key);
	// A file under img/ or pending/ that no image-list entry names.
	//
	// One under img/ is PUBLIC: Caddy and media_resource serve img/ from disk
	// without consulting the manifest, so it is reachable by anyone who knows
	// its address until it is deleted or added to the list. One under
	// pending/ is served by nothing; it is what a failed or crashed upload
	// or adoption leaves (a stray staged file, or a `.uploading`,
	// `.publishing` or `.adopting` temporary). A pending/ file an entry DOES
	// name is an unfinished upload, not an unlisted file, and is never
	// offered for deletion — nor is its published img/ copy.
	struct unlisted_file
	{
		// Relative to the media directory, with forward slashes: the form an
		// asset's `path` takes, so it can be compared with one.
		std::string                     relative_path;
		std::uintmax_t                  size{0};
		std::filesystem::file_time_type modified{};
		// True when media::sniff recognises its first bytes (JPEG, PNG, WebP or
		// SVG) — the only files the admin-only preview (unlisted_resource) will
		// send, so the only rows the dashboard draws a picture for. The name
		// is never consulted. False for anything else, and for a file that
		// could not be read.
		bool is_image{false};
	};

	// Every regular file under <media_dir>/img/ and <media_dir>/pending/
	// (recursively) whose relative path no entry in `doc.assets` names —
	// counting img/<file> as named by an entry naming pending/<file>, its
	// unfinished upload's published copy —
	// sorted by path. Missing directories are not an error. Never throws: a
	// traversal that fails partway returns what it found, because the
	// dashboard that calls this would otherwise blank every other count over
	// a transient read error in one directory.
	std::vector<unlisted_file> find_unlisted_files(const manifest_document&     doc,
	                                               const std::filesystem::path& media_dir);
} // namespace media
