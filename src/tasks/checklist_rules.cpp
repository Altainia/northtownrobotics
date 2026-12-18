#include "checklist_rules.hpp"

#include "auth/display_name_rules.hpp"
#include "text.hpp"

namespace tasks
{
	namespace
	{
		const std::string not_saved = "The checklist could not be saved. Try again in a moment.";

		std::size_t code_points(std::string_view text)
		{
			std::size_t count = 0;
			for(std::size_t at = 0; at < text.size(); at += text::decode_utf8(text, at).length)
			{
				++count;
			}
			return count;
		}

		// Nothing a reader would see: only whitespace (ASCII's and the Unicode
		// spaces) and characters that draw nothing, display names' own tables.
		bool draws_no_text(std::string_view text)
		{
			for(std::size_t at = 0; at < text.size();)
			{
				const auto unit = text::decode_utf8(text, at);
				if(!unit.valid || !(auth::is_name_space(unit.code) || auth::draws_nothing(unit.code)))
				{
					return false;
				}
				at += unit.length;
			}
			return true;
		}

		std::expected<std::string, checklist_error> one_line(std::string_view typed, std::size_t max,
		                                                     checklist_error blank, checklist_error too_long)
		{
			// Every line or page break, and a tab, becomes one space: ASCII's
			// tab, LF, VT, FF and CR, and U+0085, U+2028 and U+2029.
			std::string line;
			line.reserve(typed.size());
			for(std::size_t at = 0; at < typed.size();)
			{
				const auto unit = text::decode_utf8(typed, at);
				const bool space =
				  unit.valid && (unit.code == '\t' || unit.code == '\n' || unit.code == '\v' || unit.code == '\f' ||
				                 unit.code == '\r' || unit.code == 0x85 || unit.code == 0x2028 || unit.code == 0x2029);
				if(space)
				{
					line += ' ';
				}
				else
				{
					line.append(typed.substr(at, unit.length));
				}
				at += unit.length;
			}
			auto trimmed = text::trim_copy(line);
			if(draws_no_text(trimmed))
			{
				return std::unexpected(blank);
			}
			if(code_points(trimmed) > max)
			{
				return std::unexpected(too_long);
			}
			return trimmed;
		}
	} // namespace

	std::string checklist_refusal(checklist_error e, std::size_t room)
	{
		switch(e)
		{
		case checklist_error::not_found:
			return "That task no longer exists.";
		case checklist_error::stale:
			return std::string{checklist_stale_sentence};
		case checklist_error::archived:
			return "This task is archived, so its checklists are read-only.";
		case checklist_error::review_locked:
			return "A review task has no checklists.";
		case checklist_error::blank_name:
			return "Enter a name for the checklist.";
		case checklist_error::name_too_long:
			return "A checklist's name can be at most 80 characters.";
		case checklist_error::blank_item:
			return "Enter the item's text.";
		case checklist_error::item_too_long:
			return "An item can be at most 200 characters.";
		case checklist_error::too_many_checklists:
			return "A task can have at most 20 checklists.";
		case checklist_error::too_many_items:
			return room == 0 ? std::string{"A checklist can have at most 200 items; this one is full."}
			                 : "A checklist can have at most 200 items; this one has room for " + std::to_string(room) +
			                     " more.";
		case checklist_error::nested_transaction:
		case checklist_error::failed:
			return not_saved;
		}
		return not_saved;
	}

	std::expected<std::string, checklist_error> checklist_name_from(std::string_view typed)
	{
		return one_line(typed, checklist_name_max, checklist_error::blank_name, checklist_error::name_too_long);
	}

	std::expected<std::string, checklist_error> checklist_item_from(std::string_view typed)
	{
		return one_line(typed, checklist_item_max, checklist_error::blank_item, checklist_error::item_too_long);
	}

	std::vector<pasted_line> pasted_lines(std::string_view typed)
	{
		std::vector<pasted_line> out;
		std::size_t              start  = 0;
		std::size_t              number = 1;
		const auto               take   = [&](std::size_t end) {
      const auto line = text::trim(typed.substr(start, end - start));
      if(!draws_no_text(line))
      {
        out.push_back({.text = std::string{line}, .line = number});
      }
		};
		for(std::size_t at = 0; at < typed.size(); ++at)
		{
			if(typed[at] == '\n' || typed[at] == '\r')
			{
				take(at);
				if(typed[at] == '\r' && at + 1 < typed.size() && typed[at + 1] == '\n')
				{
					++at;
				}
				start = at + 1;
				++number;
			}
		}
		if(start < typed.size())
		{
			take(typed.size());
		}
		return out;
	}

	std::vector<std::string> pasted_items(std::string_view typed)
	{
		std::vector<std::string> out;
		for(auto& line: pasted_lines(typed))
		{
			out.push_back(std::move(line.text));
		}
		return out;
	}

	std::string checklist_count_text(int done, int total)
	{
		return std::to_string(done) + " of " + std::to_string(total);
	}

	std::string checklist_card_mark(const checklist_total& t)
	{
		if(t.total == 0)
		{
			return {};
		}
		return "☑ " + std::to_string(t.done) + "/" + std::to_string(t.total);
	}

	std::string checklist_card_label(const checklist_total& t)
	{
		if(t.total == 0)
		{
			return {};
		}
		return "Checklist: " + checklist_count_text(t.done, t.total) + " done";
	}
} // namespace tasks
