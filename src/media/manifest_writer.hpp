#pragma once

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "manifest_document.hpp"
#include "media_db.hpp"
#include "media_scanner.hpp"

namespace media
{
	struct loaded_manifest
	{
		manifest_document document;
		// The file's bytes exactly as they were read. Hand this back to save()
		// unchanged: it is what proves nothing changed underneath.
		std::string              on_disk_text;
		std::vector<std::string> errors;
		bool                     exists{false};
		// True when the file did not PARSE (parse_manifest's errors): `document`
		// is then missing whatever the parse dropped. False when the only
		// errors are validate_manifest's (an entry's file gone, empty alt
		// text): `document` is then the whole file, and only a save is
		// refused. A caller that works something out from `document` needs to
		// know which.
		bool                     parse_failed{false};
	};

	// Whether a place showing image `key` has an image to describe, so is
	// asked for words: the image list lists `key`, or could not be read (when
	// whether an image exists cannot be told, so every place is asked). A key
	// naming nothing is a missing image, and its place is not asked (the
	// Missing-descriptions worklist names it once the image arrives). The one
	// rule for Submit for review and Publish (admin::places_with_images, which adds
	// the tray) and a person's photo on People.
	inline bool has_image_to_describe(const loaded_manifest& loaded, std::string_view key)
	{
		return loaded.parse_failed ||
		       std::ranges::any_of(loaded.document.assets, [key](const asset_entry& a) { return a.key == key; });
	}

	struct save_result
	{
		bool ok{false};
		// True when the refusal was specifically "someone else edited this".
		// Separate from errors because the screen offers a reload for it and
		// nothing else.
		bool                     changed_on_disk{false};
		// True when the refusal was specifically "the file on disk cannot be
		// parsed at all". Distinct from changed_on_disk: a coach who loaded
		// this exact broken file has expected_on_disk_text == current, so the
		// byte comparison alone would pass it straight through to a write
		// that discards everything the parse error dropped. The remedy is
		// also different — there is nothing to reload to, the file itself
		// needs a hand fix first.
		bool                     unreadable_on_disk{false};
		// True when the refusal was specifically "this would write the first
		// \"places\" over an unmigrated manifest" (see save_mode). errors
		// holds the sentence for a person, unmigrated_sentence. The remedy is
		// a restart, which runs the migration.
		bool                     unmigrated_on_disk{false};
		// True when the refusal was specifically "this would write no
		// \"places\" over a manifest that has them" (save step 1c's reverse),
		// dropping every place's words. errors holds drops_places_sentence.
		// The remedy is a reload: the candidate was built from something
		// other than the file as loaded.
		bool                     drops_places{false};
		std::vector<std::string> errors;
		scan_result              rescan;
		// True when the write itself succeeded (ok is ALSO true when this is
		// true — the manifest on disk really does say what the caller asked
		// for) but the rescan that follows came back with
		// rescan.reconciliation_skipped: the file this save just wrote failed
		// scan()'s own validate_manifest, moments after this same save's
		// in-memory and round-trip checks both passed it. That gap is real,
		// not a bug to paper over — asset validation checks
		// std::filesystem::exists() on media/img/, which a concurrent
		// hand-edit or cleanup can change in the window between the write and
		// the rescan (see manifest_writer.cpp's save() for the exact
		// sequence). A caller that treats ok=true alone as "the site now
		// matches" is wrong when this is also true: the derived database was
		// NOT reconciled against what was just written, so a takedown's
		// "gone from the site" claim does not hold until the next successful
		// rescan (a server restart, or another save).
		bool rescan_incomplete{false};
		// Empty when there was nothing to back up.
		std::filesystem::path backup;
	};

	// Who is saving. Writing "places" (even an empty one) marks a manifest
	// migrated to alt text per use, and from then on serialise_manifest
	// writes no image's own alt or credit. So while the manifest on disk has
	// no "places", only the migration (media::migrate_alt_to_places, which
	// first copies those words onto every place) may write the first one;
	// any other save that would is refused (save_result::unmigrated_on_disk),
	// or every other image's words would be dropped and the migration, seeing
	// "places", would never run to copy them.
	//
	// The migration's save also accepts a validation error the file on disk
	// already has (an image's file gone, a duplicated row), refusing only one
	// it would add: otherwise one bad entry keeps the manifest unmigrated, and
	// so every image undrawn, at every start. An ordinary save refuses any.
	enum class save_mode
	{
		ordinary,
		alt_migration,
	};

	// Whether a save mirrors the file into the database at once (step 6
	// below). `skip` is only for a save another follows straight away: an
	// upload's or a listing's entry naming pending/ (media_store.hpp's step
	// 2), which nothing serves and whose flip (step 4) rescans. Skipped,
	// the database still holds the list as it was before this save.
	enum class rescan_after
	{
		rescan,
		skip,
	};

	// The sentence for an unmigrated_on_disk refusal.
	inline constexpr std::string_view unmigrated_sentence =
	  "The image list has not been updated to per-place descriptions yet. Restart the site to update it, then "
	  "try again.";

	// The sentence for a save refused because it would write no "places" over
	// a manifest that has them, dropping every place's words (save step 1c).
	inline constexpr std::string_view drops_places_sentence =
	  "This change would remove every image's per-place descriptions from the image list, so nothing was "
	  "written. Reload this screen and try again.";

	// The ONLY thing that writes media/manifest.json.
	//
	// This matters more than it first sounds. A single error anywhere in the
	// manifest disables reconciliation for EVERY category — so a CMS capable of
	// writing a broken manifest would be a CMS capable of silently disabling
	// takedowns. A save therefore runs the full scan validation against the
	// candidate document IN MEMORY and refuses if it would not come back clean.
	// The file is never where a bad document is discovered.
	//
	// Writes are serialised by a mutex. The deployment is single-process,
	// matching the existing rate limiters' assumption.
	class manifest_writer
	{
	public:
		manifest_writer(media_db& db, std::filesystem::path media_dir);

		// Declared because after_write_before_rescan() below is virtual: this
		// class is not otherwise used polymorphically in production, but a
		// class with a virtual function should not have a non-virtual
		// destructor sitting there as a trap for whoever adds the next one.
		virtual ~manifest_writer() = default;

		manifest_writer(const manifest_writer&)            = delete;
		manifest_writer& operator=(const manifest_writer&) = delete;

		// Read what is on disk now. `errors` non-empty means the file is
		// already broken — an editor should say so rather than present its
		// contents as though they were the site's state.
		loaded_manifest load();

		// The write sequence, in order:
		//   1. Re-read what is on disk now. If it fails to parse, refuse with
		//      unreadable_on_disk: parse_manifest DROPS what it cannot parse,
		//      so a stale byte-identical copy of the same broken file would
		//      otherwise sail past step 2 and get overwritten with a document
		//      missing everything the parse error silently dropped.
		//   2. Compare against expected_on_disk_text. Hand-editing is
		//      documented, so a change underneath is expected rather than
		//      exotic. Refuse and offer a reload; never clobber an edit made
		//      outside the CMS.
		//   3. Validate the candidate in memory. Refuse with field-level errors.
		//   4. Back up the current file to backups/manifest-<timestamp>.json.
		//   5. Write atomically: temp file in the same directory, fsync,
		//      rename over the target. A crash mid-write leaves the old
		//      manifest, never a truncated one.
		//   6. Re-scan, so the derived database and the editor agree before the
		//      screen redraws. The write from step 5 already happened by
		//      this point and is never undone — if THIS step's own
		//      validate_manifest disagrees with what steps 2/3 above already
		//      accepted (media/img/ changed in the narrow window between the
		//      write and this rescan), ok comes back true — the write is a
		//      fact — but so does rescan_incomplete, and the caller must
		//      treat that as "written, not yet reflected on the site" rather
		//      than as an ordinary success.
		//   Step 6 is left out when `rescan` is rescan_after::skip.
		//   (1c, between 1b and 2: a candidate that would write "places" over
		//   an unmigrated manifest is refused unless `mode` is alt_migration;
		//   see save_mode. One that would write no "places" over a migrated
		//   manifest is refused in every mode: drops_places_sentence.)
		save_result save(const manifest_document& candidate,
		                 const std::string&       expected_on_disk_text,
		                 save_mode                mode   = save_mode::ordinary,
		                 rescan_after             rescan = rescan_after::rescan);

		// The rescan alone (save's step 6), under the write lock: for a
		// change on disk the database records that is no manifest change (the
		// startup fill-in's smaller copies).
		scan_result rescan();

		// Hold this from a change's load() to its save(), so no other CMS save
		// lands in between. Every CMS change is load-fresh, mutate, save, and
		// save()'s step 2 compares against what that load read — so without
		// this, a second coach's save in that window refuses the first as
		// "changed on disk", although neither was working from a stale screen
		// and nothing was hand-edited. That refusal is for a hand edit, which
		// this cannot prevent and still gets. Re-entrant: save(), and
		// purge_backups() and finish_pending_upload() after it, may run while
		// it is held on the same thread. Every other writer waits while it is
		// held, so hold it for the change itself and nothing more (no network,
		// no waiting on another session).
		[[nodiscard]] std::unique_lock<std::recursive_mutex> hold_writes();

		// Every file in backups/, removed; returns how many.
		//
		// Called when a person is deleted — and it purges ALL of them, not only
		// the ones naming that person. A selective scrub is one missed field
		// away from an incomplete takedown with nothing to make the failure
		// visible, whereas a whole-directory purge cannot fail partially. The
		// cost is real: rollback for unrelated recent edits is discarded too,
		// and the confirmation dialog says exactly that before the delete
		// proceeds.
		int purge_backups();

		// True when backups/ holds no regular file — including when the
		// directory does not exist at all — and false both when it holds one
		// or more AND when that cannot be determined. The takedown flow calls
		// this after purge_backups() to confirm the claim the whole-directory
		// design rests on ("a whole-directory purge cannot fail partially"):
		// purge_backups() returning a count is not proof of that on its own,
		// since a failed remove() or an unreadable directory both produce a
		// smaller-than-expected count indistinguishable from "there were
		// fewer backups than that". Failing closed matters here — "I could
		// not tell" and "there is still a backup" must give the same answer
		// — because a leftover backup is a full copy of every staff contact
		// and alumni entry, including the person who just asked to be
		// removed, and the takedown flow must err toward telling the coach
		// the purge is incomplete rather than toward silence.
		bool backups_dir_is_empty() const;

		std::filesystem::path backups_dir() const;
		std::filesystem::path manifest_path() const;

	protected:
		// Test-only seam. save() calls this after the manifest is durably on
		// disk (step 4) and before the rescan that re-validates it (step 5).
		// Production code never overrides it — the default implementation
		// does nothing, and save()'s own behaviour does not depend on this
		// existing. It exists so a test can DETERMINISTICALLY reproduce "a
		// concurrent hand-edit or cleanup touched media/img/ in the exact
		// window between the write and the rescan" (see save_result's
		// rescan_incomplete) — the real cause, not a fabricated one — by
		// overriding this in a small test-only subclass, rather than racing
		// a genuine thread against this synchronous, single-threaded call.
		virtual void after_write_before_rescan() {}

	private:
		media_db&             m_db;
		std::filesystem::path m_media_dir;
		// mutable: backups_dir_is_empty() is logically read-only but still
		// takes this lock, so it can be const while staying serialised
		// against a concurrent save()/purge_backups(). Recursive, for
		// hold_writes(): a change holding it calls save() itself.
		mutable std::recursive_mutex m_write_lock;
	};
} // namespace media
