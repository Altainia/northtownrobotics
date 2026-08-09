#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "content/content_db.hpp"

namespace admin
{
	// What one export did, or why it did nothing.
	//
	// Counts rather than a bare bool because the number is the answer to the
	// question an operator actually has ("did it get everything?"), and an
	// export that quietly wrote three of four collections would otherwise
	// look exactly like one that worked.
	struct export_result
	{
		int                      pages{0};
		int                      robots{0};
		int                      sponsors{0};
		int                      events{0};
		std::vector<std::string> errors;
	};

	// One fixture file: the name seed_from_directory looks for, its text, the
	// key its collection sits under, and how many rows that collection holds.
	//
	// The key and the count are here rather than derived at the call site
	// because export_content's no-clobber guard has to ask the same question of
	// all four files ("is this collection empty in the source but populated in
	// the destination?"), and a guard that hard-coded "pages" is exactly the
	// guard that shipped first — it closed the reproduction it was written for
	// and left robots, sponsors and events open to the identical loss.
	struct content_document
	{
		std::string name;
		std::string key;
		std::string text;
		int         rows{0};
	};

	// Every tier-1 fixture as text, without touching the filesystem.
	//
	// Split out from export_content for two reasons. It makes the
	// serialisation testable without a writable directory, and it lets the
	// dashboard count NEEDS-INPUT markers over exactly the bytes an export
	// would produce rather than over a second, separately-drifting definition
	// of "tier-1 text" — README.md and docs/known-issues.md both carry a
	// grep-based count of those markers, and a dashboard that disagreed with
	// `grep -c` on the export would be the less trustworthy of the two.
	struct serialised_content
	{
		// In the order export_content writes them: pages, robots, sponsors,
		// events.
		std::vector<content_document> files;

		int pages{0};
		int robots{0};
		int sponsors{0};
		int events{0};
	};

	serialised_content serialise_content(content_db& db);

	// Write the four fixture files `dir` needs to seed a fresh database back
	// into the state `db` is in now.
	//
	// This is what closes the round trip — fixtures seed the database, the CMS
	// edits it, export produces fixtures again — and what retires "delete
	// northtown.db to re-seed", an instruction that also destroyed every
	// contact submission.
	//
	// Row order is deterministic at every level, because byte equality across
	// export -> seed -> export is the property that makes the round trip
	// trustworthy and SQLite's natural order is not a guarantee.
	//
	// Each file is written to a temp path in `dir` and renamed into place, so
	// a failure part-way leaves the previous export's files intact rather than
	// a truncated one. A destination that does not exist and cannot be created
	// produces an error naming the path and writes nothing at all.
	export_result export_content(content_db& db, const std::filesystem::path& dir);
} // namespace admin
