#pragma once

#include <atomic>
#include <cstdint>

namespace tasks
{
	// The board's revision (spec 2026-12-15-dynamic-updates-design.md, "The
	// board"): one number for the whole process, raised after every write
	// that changes what a card or a column shows has committed (a create, an
	// edit of the title, type, end date or assignees, a move, an archive or
	// unarchive, a blocker added or removed, a type created, renamed,
	// recolored or deleted, an assignment purged with its account), and by
	// nothing else (a comment, a watch, a description or start date, a
	// notification read). A board reads it before it loads and draws again
	// only when it moved.
	//
	// Held in memory, not stored: every session that draws a board lives in
	// this process and ends with it, and every task write goes through it.
	// Raised after the commit, so a board that reads the raised value always
	// finds the write in its load; an extra raise only costs a reload that
	// finds nothing to redraw. Header-only, so a screen that writes tasks
	// through another domain's session (an account's removal) raises it
	// without linking the task store.
	namespace detail
	{
		inline std::atomic<std::int64_t> board_revision_counter{1};
	} // namespace detail

	inline std::int64_t board_revision_now() noexcept
	{
		return detail::board_revision_counter.load();
	}

	inline void raise_board_revision() noexcept
	{
		detail::board_revision_counter.fetch_add(1);
	}
} // namespace tasks
