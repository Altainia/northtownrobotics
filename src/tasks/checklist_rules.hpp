#pragma once

// A task's checklists, as rules: the limits, what a typed name or item becomes,
// a pasted list, the card's mark and every refusal's sentence. Pure: no Wt, no
// database, so the panel, the data layer and the tests read one copy.

#include <cstddef>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

#include "checklist_total.hpp"

namespace tasks
{
	// In code points, after trimming.
	inline constexpr std::size_t checklist_name_max      = 80;
	inline constexpr std::size_t checklist_item_max      = 200;
	inline constexpr std::size_t checklists_per_task_max = 20;
	inline constexpr std::size_t items_per_checklist_max = 200;

	enum class checklist_error
	{
		// The task (or the checklist's task) is gone.
		not_found,
		// The item or checklist changed or went since it was drawn.
		stale,
		archived,
		// A review task has no checklists.
		review_locked,
		blank_name,
		name_too_long,
		blank_item,
		item_too_long,
		too_many_checklists,
		too_many_items,
		nested_transaction,
		failed,
	};

	inline constexpr std::string_view checklist_stale_sentence = "This checklist changed since it was shown.";

	// The sentence for a refusal. `room` is too_many_items' room left in the
	// checklist (0: full); every other error ignores it.
	std::string checklist_refusal(checklist_error e, std::size_t room = 0);

	// Every tab and line or page break (LF, VT, FF, CR, U+0085, U+2028,
	// U+2029) becomes a space, then the text is trimmed: blank (nothing but
	// whitespace, the Unicode spaces included, and characters that draw
	// nothing, as pasted_lines judges it) is
	// blank_name / blank_item, over the maximum in code points (each
	// text::decode_utf8 unit counting one) name_too_long / item_too_long.
	std::expected<std::string, checklist_error> checklist_name_from(std::string_view typed);
	std::expected<std::string, checklist_error> checklist_item_from(std::string_view typed);

	// One entry per line (LF, CR LF or CR) whose trimmed text is not blank
	// (blank: nothing but whitespace, the Unicode spaces included, and
	// characters that draw nothing, auth::display_name_rules' tables), each
	// trimmed, in order, with its line number as typed (from 1, every line
	// counted, blank or not). Each is still to be checked by checklist_item_from.
	struct pasted_line
	{
		std::string text;
		std::size_t line{0};
	};
	std::vector<pasted_line> pasted_lines(std::string_view typed);
	// pasted_lines' texts alone.
	std::vector<std::string> pasted_items(std::string_view typed);

	// "3 of 8".
	std::string checklist_count_text(int done, int total);
	// "☑ 3/8", or "" for a task with no item.
	std::string checklist_card_mark(const checklist_total& t);
	// "Checklist: 3 of 8 done", the mark's accessible words; "" with the mark.
	std::string checklist_card_label(const checklist_total& t);
} // namespace tasks
