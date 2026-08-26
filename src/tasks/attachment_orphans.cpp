#include "tasks/attachment_orphans.hpp"

#include <algorithm>
#include <set>
#include <system_error>
#include <utility>

#include "tasks/attachment_resource.hpp"

namespace tasks
{
	namespace
	{
		// The one subdirectory of media_dir this store writes into. Spelled
		// the same way comment_thread.cpp's store_attachment writes it,
		// task_db::remove_attachment unlinks it, and
		// attachment_resource::safe_resolve serves it from -- all four of
		// which hard-code "tasks" today. A named constant here rather than a
		// shared one because moving that string is a change to the SERVED
		// path, and it should have to be made in the place that serves.
		constexpr const char* attachments_subdir = "tasks";

		std::string describe(const std::filesystem::path& path, const std::string& what, const std::error_code& ec)
		{
			return what + " " + path.string() + ": " + ec.message();
		}
	} // namespace

	attachment_orphan_report find_attachment_orphans(task_db& db, const std::filesystem::path& media_dir)
	{
		attachment_orphan_report report;
		const auto               dir = media_dir / attachments_subdir;

		// The names of the files the SERVING route would actually hand out:
		// parse_attachment_kind accepted the name AND it is a regular file, so
		// attachment_resource::safe_resolve would resolve it. NOT every
		// directory entry -- see the insert below for the misreport that
		// produced. Filled only if the directory can be listed at all; see
		// listing_failed's contract.
		std::set<std::string> names_on_disk;
		// The same set, carrying the detail a report line needs. Everything
		// the two checks refuse is inert and goes to unrecognised_files.
		std::vector<orphan_file> servable;

		std::error_code ec;
		const auto      dir_status = std::filesystem::status(dir, ec);

		// The not_found arm is tested FIRST, before ec, and that order is
		// load-bearing rather than stylistic. A naive reading of status(p, ec)
		// says a nonexistent path is not an error and leaves ec clear;
		// libstdc++ does not do that -- it returns file_type::not_found AND
		// sets ec to ENOENT. Checking ec first therefore reports the ordinary,
		// expected "nothing has ever been uploaded here" as a hard failure,
		// which is how the first version of this function behaved. The STATUS
		// is the answer; ec only distinguishes a real failure from it.
		if(dir_status.type() == std::filesystem::file_type::not_found)
		{
			// NORMAL. CLAUDE.md records that media/tasks/ is created on first
			// upload rather than provisioned, so a deployment that has never
			// had an attachment has no directory -- and neither does a media/
			// tree copied from elsewhere. Fall through with an empty
			// names_on_disk: every row is then correctly reported as having
			// lost its file, which is the truth when there is no directory at
			// all and there are rows.
			report.directory_absent = true;
		}
		else if(ec || dir_status.type() == std::filesystem::file_type::none)
		{
			// Something worse than absent: a permissions problem on a parent
			// directory, an I/O error, a broken mount. file_type::none is what
			// status() returns when it could not determine the type at all.
			report.listing_failed = true;
			report.errors.push_back(describe(dir, "Could not read", ec));
			return report;
		}
		else if(!std::filesystem::is_directory(dir_status))
		{
			report.listing_failed = true;
			report.errors.push_back(dir.string() + " is not a directory, so the attachment store cannot be read.");
			return report;
		}
		else
		{
			for(auto it = std::filesystem::directory_iterator{dir, ec};
			    !ec && it != std::filesystem::directory_iterator{}; it.increment(ec))
			{
				const auto& entry = *it;
				const auto  name  = entry.path().filename().string();

				std::error_code entry_ec;
				const bool      regular = entry.is_regular_file(entry_ec);
				// A name the route refuses, or something that is not a plain
				// file (a subdirectory, a dangling symlink, a socket): not
				// servable, and not silently skipped either.
				if(entry_ec || !regular || !attachment_resource::parse_attachment_kind(name).has_value())
				{
					report.unrecognised_files.push_back(name);
					continue;
				}

				orphan_file file;
				file.stored_name = name;
				file.path        = entry.path();

				std::error_code size_ec;
				const auto      size = std::filesystem::file_size(entry.path(), size_ec);
				// Reported at zero rather than dropped: a file whose size
				// cannot be read is still a file being served.
				file.byte_size = size_ec ? 0 : static_cast<long long>(size);

				// Recorded as "on disk" ONLY here, after the entry has passed
				// both checks -- never for every directory entry, which is
				// what the first version of this loop did and which produced
				// a misreport in the one feature whose whole job is accurate
				// reporting. A DIRECTORY (or a dangling symlink, or a socket)
				// named "<id>.<kind>" took the name, so the row matching it
				// came back healthy; but safe_resolve requires a regular
				// file, so that attachment serves nothing and is exactly as
				// broken as one with no file at all. The coach was shown one
				// confusing "nothing here recognises this" line instead of
				// "this attachment's file is missing".
				//
				// The question this set answers is "is the row's file THERE",
				// and a name is not a file. So the set is the SERVABLE
				// entries and nothing else -- the same set `servable` is.
				names_on_disk.insert(name);
				servable.push_back(std::move(file));
			}

			if(ec)
			{
				// All-or-nothing, following media::scan_result::
				// reconciliation_skipped: a half-read directory would report
				// every row it never reached as having lost its file, which is
				// indistinguishable from a store that really had lost them.
				return attachment_orphan_report{.listing_failed = true,
				                                .errors = {describe(dir, "Could not finish reading", ec)}};
			}
		}

		// The rows, in all_attachments()' own newest-first order so the screen
		// lists a broken row where it would have listed the attachment.
		const auto rows = db.all_attachments();

		std::set<std::string> names_expected;
		for(const auto& row: rows)
		{
			// Built from the row's id AND kind by the SAME function the
			// serving route uses. A row recorded as jpeg beside a file named
			// ".png" is therefore two orphans, not one match -- which is
			// correct: nothing can reach that file, and that row's bytes are
			// gone.
			auto name = attachment_resource::stored_name_for(row.id, row.kind);

			if(!names_on_disk.contains(name))
			{
				orphan_row missing;
				missing.id            = row.id;
				missing.task_id       = row.task_id;
				missing.display_name  = row.display_name;
				missing.expected_path = dir / name;
				missing.stored_name   = name;
				report.rows_without_files.push_back(std::move(missing));
			}

			names_expected.insert(std::move(name));
		}

		for(auto& file: servable)
		{
			if(!names_expected.contains(file.stored_name))
			{
				report.files_without_rows.push_back(std::move(file));
			}
		}

		// Directory iteration order is unspecified, so both disk-derived lists
		// are sorted: without this the screen would reorder itself between
		// rebuilds, which reads as though something changed.
		std::sort(report.files_without_rows.begin(), report.files_without_rows.end(),
		          [](const orphan_file& a, const orphan_file& b) { return a.stored_name < b.stored_name; });
		std::sort(report.unrecognised_files.begin(), report.unrecognised_files.end());

		// Nothing above deletes, renames, or writes anything. Read-only is the
		// whole position of this module -- see attachment_orphans.hpp for why
		// the media::scan precedent's pruning must not be copied here.
		return report;
	}
} // namespace tasks
