#pragma once

#include <atomic>
#include <cstdint>

namespace auth
{
	// The accounts revision (spec 2026-12-15-dynamic-updates-design.md,
	// "Accounts, updating in place"): one number for the whole process,
	// raised after every write that changes what /admin/accounts' list or an
	// open Manage shows has committed (an account created or deleted, a role,
	// a claim with a password or with Google, a Google link or unlink, a
	// password removed, a new claim or reset link, a display name, an email
	// address or its confirmation, an attendance number, each per-person
	// grant), and never by a sign-in or a token refresh. The list reads it
	// before it loads and draws again only when it moved.
	//
	// Held in memory, as tasks::board_revision_now is and for the same
	// reasons: every session that draws the list lives in this process, and
	// every such write goes through user_db or attendance_db. Raised after
	// the commit, so a list that reads the raised value finds the write in its
	// load; an extra raise costs only a reload that finds nothing to redraw.
	// Header-only, so attendance_db raises it without linking the auth store.
	namespace detail
	{
		inline std::atomic<std::int64_t> accounts_revision_counter{1};
	} // namespace detail

	inline std::int64_t accounts_revision_now() noexcept
	{
		return detail::accounts_revision_counter.load();
	}

	inline void raise_accounts_revision() noexcept
	{
		detail::accounts_revision_counter.fetch_add(1);
	}

	// Raises the revision when it goes out of scope. Declared before a
	// write's transaction, so it is destroyed after it: the raise follows the
	// commit (or the rollback, which only costs a reload).
	struct raise_accounts_revision_on_exit
	{
		raise_accounts_revision_on_exit()                                                  = default;
		raise_accounts_revision_on_exit(const raise_accounts_revision_on_exit&)            = delete;
		raise_accounts_revision_on_exit& operator=(const raise_accounts_revision_on_exit&) = delete;
		~raise_accounts_revision_on_exit() { raise_accounts_revision(); }
	};
} // namespace auth
