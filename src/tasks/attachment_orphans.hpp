#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include "tasks/task_db.hpp"

namespace tasks
{
	// Reconciling <media_dir>/tasks/ against the task_attachment table.
	//
	// ── WHY THIS IS NOT media::scan ──────────────────────────────────────
	//
	// media::scan (media/media_scanner.hpp) reconciles the manifest store and,
	// on a clean scan, REMOVES database rows the manifest no longer names.
	// That is correct there because media/manifest.json IS the source of
	// truth: the file is edited (by hand or by the CMS), the rows are derived
	// from it, and a takedown means deleting a person from the manifest and
	// expecting the row to follow.
	//
	// Task attachments run in the opposite direction. The task_attachment ROW
	// is authoritative and the file under <media_dir>/tasks/ is derived from
	// it — add_attachment writes the row and comment_thread then writes the
	// bytes at the name the row's id and kind dictate. So the media
	// precedent's instinct, "reconcile means delete the side that disagrees",
	// is exactly backwards here, and acting on it would be destructive in a
	// way nothing could undo:
	//
	//   * media/ is not in git and has no other copy. A deleted attachment
	//     file is gone, and there is no soft delete anywhere in this store.
	//   * A database restored from a backup legitimately names files that its
	//     (newer) rows have not caught up with, and a media/ tree restored
	//     from a backup legitimately holds files whose rows are newer still.
	//     Automatic deletion would turn either restore into data loss, and the
	//     restore is precisely the moment somebody reaches for this screen.
	//   * The worst orphan of the three docs/known-issues.md records is a
	//     file whose row went during a FAILED takedown. Deleting it
	//     automatically would be the right outcome by luck and the wrong
	//     mechanism: nobody asked, nothing recorded it, and the same code
	//     path would silently delete the restore case above.
	//
	// So: DETECT AND REPORT, NEVER DELETE. Nothing in this header, in
	// attachment_orphans.cpp, or in the screen that renders this report
	// removes a file or a row. If the team wants a cleanup control later it is
	// its own decision, with its own confirm step, on the model of
	// attachment_review.cpp's takedown — not a side effect of looking.

	// A file under <media_dir>/tasks/ with no task_attachment row behind it.
	struct orphan_file
	{
		// The file name as it sits on disk, e.g. "42.jpeg".
		std::string stored_name;
		// The full path, so an operator can act on it by hand — which is the
		// only way anything here is ever acted on.
		std::filesystem::path path;
		// 0 if the size could not be read; the file is still reported.
		long long byte_size{0};
	};

	// A task_attachment row whose file is not on disk.
	struct orphan_row
	{
		long long id{0};
		long long task_id{0};
		// The uploader's own filename, as the review screen lists it. Person-
		// typed text: every renderer of it must be plain-text formatted.
		std::string           display_name;
		std::string           stored_name;
		std::filesystem::path expected_path;
	};

	// What find_attachment_orphans found. Empty in all four lists is the
	// ordinary, expected state.
	struct attachment_orphan_report
	{
		// Files the SERVING ROUTE would hand to any use_task_board holder --
		// their names satisfy attachment_resource::parse_attachment_kind --
		// with no row behind them. This is the severe direction: /attachment/
		// <id>.<kind> resolves straight off disk and never reads the row (see
		// attachment_resource.cpp), so these bytes are live to the whole
		// board with nothing in the database recording that they exist.
		// Sorted by stored_name.
		std::vector<orphan_file> files_without_rows;

		// Rows whose file is missing. Harmless to serve -- the route 404s --
		// but the thumbnail on /admin/media/tasks and the download link in the
		// task's thread are both broken, and a takedown of one of these will
		// report success having removed nothing from disk. In all_attachments'
		// order, newest first, matching the review screen's own listing.
		std::vector<orphan_row> rows_without_files;

		// Names under <media_dir>/tasks/ that are not "<id>.<kind>" at all, or
		// that are not regular files: a partial upload, an editor backup, a
		// subdirectory, a file whose kind is not one this store can hold.
		// parse_attachment_kind refuses these, so attachment_resource will not
		// serve them -- they are inert, not live -- but they are reported
		// rather than skipped, because "the directory holds something nothing
		// in this codebase wrote" is the same drift by a different route, and
		// silently ignoring it is how the hand edit in docs/known-issues.md
		// went unnoticed in the first place. Sorted.
		std::vector<std::string> unrecognised_files;

		// True when <media_dir>/tasks/ does not exist. NOT an error: nothing
		// has ever been uploaded on this deployment, which is the normal state
		// of a fresh install and of every deployment that does not use
		// attachments. Every row is still reported in rows_without_files,
		// because with no directory there is genuinely no file behind any of
		// them.
		bool directory_absent{false};

		// True when the directory could not be listed -- a permissions
		// problem, an I/O error, or a non-directory sitting at that path. Both
		// lists are then left EMPTY rather than partially filled, following
		// media::scan_result::reconciliation_skipped's all-or-nothing rule and
		// for the same reason: a half-read directory would report every row as
		// missing its file, which is indistinguishable from a store that
		// really had lost every file. errors says what went wrong.
		bool listing_failed{false};

		std::vector<std::string> errors;

		// Nothing to report. directory_absent alone does not disturb this: an
		// empty board with no directory is in perfect agreement.
		bool in_agreement() const
		{
			return files_without_rows.empty() && rows_without_files.empty() && unrecognised_files.empty()
			       && !listing_failed;
		}

		std::size_t disagreement_count() const
		{
			return files_without_rows.size() + rows_without_files.size() + unrecognised_files.size();
		}
	};

	// Reconcile the two, in both directions. Read-only: this opens a
	// directory and runs one query, and writes nothing to either side.
	//
	// A free function in its own module rather than a task_db method, for the
	// reason task_db.hpp gives above add_attachment for why that class holds
	// no media_dir MEMBER: the store deliberately does not own the media
	// directory, and taking one per call is what keeps it that way.
	// tasks/digest_source.hpp is the same shape for the same reason -- a free
	// function composing task_db with something task_db has no business
	// holding.
	//
	// Never throws: every filesystem call uses the error_code overload, and a
	// failure comes back in the report.
	attachment_orphan_report find_attachment_orphans(task_db& db, const std::filesystem::path& media_dir);
} // namespace tasks
