#pragma once

#include <string>
#include <vector>

// What changed in /admin/accounts' table between what a tab drew and a fresh
// load (spec 2026-12-15-dynamic-updates-design.md, "Accounts, updating in
// place"). Pure: no widget, no database read.
namespace admin
{
	// A row as the table drew it, in the table's order: everything it draws
	// (the name, the username, the role, the number, the attendance grant,
	// Set up) as one string, so a change the row does not draw is no change.
	struct drawn_account_row
	{
		long long   id{0};
		std::string fingerprint;

		bool operator==(const drawn_account_row&) const = default;
	};

	// Each list in the list's own order: `added` and `changed` as the fresh
	// load has them, `removed` as the drawing had them.
	//   added    in the fresh load only (created, now matching the filter);
	//   removed  in the drawing only (deleted, no longer matching);
	//   changed  in both, with a different fingerprint, or out of order among
	//            the rows that stayed (the list is by username, which never
	//            changes, so only in principle), so it is drawn again at its
	//            new place.
	struct account_changes
	{
		std::vector<long long> added;
		std::vector<long long> removed;
		std::vector<long long> changed;
	};

	account_changes diff_accounts(const std::vector<drawn_account_row>& before,
	                              const std::vector<drawn_account_row>& after);
} // namespace admin
