#include "tasks/task_search.hpp"

#include <algorithm>
#include <span>

#include "text.hpp"

namespace tasks
{
	namespace
	{
		bool ends_with(std::string_view s, std::string_view suffix)
		{
			return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
		}

		void add_form(std::vector<std::string>& forms, std::string form)
		{
			if(form.size() < 3 || std::ranges::find(forms, form) != forms.end())
			{
				return;
			}
			forms.push_back(std::move(form));
		}
	}

	std::string search_text(std::string_view text)
	{
		std::string out;
		out.reserve(text.size());
		for(const char c: text)
		{
			const auto u = static_cast<unsigned char>(c);
			if(u >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z'))
			{
				out += c;
			}
			else if(c >= 'A' && c <= 'Z')
			{
				out += static_cast<char>(c - 'A' + 'a');
			}
			else
			{
				out += ' ';
			}
		}
		return out;
	}

	std::vector<std::string> word_forms(std::string_view word)
	{
		std::vector<std::string> forms{std::string{word}};
		if(ends_with(word, "ies"))
		{
			add_form(forms, std::string{word.substr(0, word.size() - 3)} + "y");
			add_form(forms, std::string{word.substr(0, word.size() - 1)});
		}
		else if(ends_with(word, "es"))
		{
			add_form(forms, std::string{word.substr(0, word.size() - 2)});
			add_form(forms, std::string{word.substr(0, word.size() - 1)});
		}
		else if(ends_with(word, "s") && !ends_with(word, "ss"))
		{
			add_form(forms, std::string{word.substr(0, word.size() - 1)});
		}
		else if(ends_with(word, "y"))
		{
			add_form(forms, std::string{word.substr(0, word.size() - 1)} + "ies");
		}
		return forms;
	}

	search_query parse_query(std::string_view typed)
	{
		search_query             query;
		const std::string        normalised = search_text(typed);
		std::vector<std::string> seen;
		std::size_t              pos = 0;
		while(pos < normalised.size())
		{
			if(normalised[pos] == ' ')
			{
				++pos;
				continue;
			}
			const std::size_t end  = normalised.find(' ', pos);
			std::string       word = normalised.substr(pos, end == std::string::npos ? end : end - pos);
			pos                    = end == std::string::npos ? normalised.size() : end;
			if(std::ranges::find(seen, word) != seen.end())
			{
				continue;
			}
			seen.push_back(word);
			query.words.push_back(word_forms(word));
		}
		return query;
	}

	search_hit match_task(const search_query& query, std::string_view title, std::string_view description,
	                      std::string_view checklists)
	{
		search_hit hit;
		if(query.empty())
		{
			hit.matched = true;
			return hit;
		}
		const std::string t     = search_text(title);
		const std::string d     = search_text(description);
		const std::string c     = search_text(checklists);
		const auto        found = [](const std::string& haystack, const std::vector<std::string>& forms) {
      return std::ranges::any_of(
        forms, [&](const std::string& form) { return haystack.find(form) != std::string::npos; });
		};
		for(const auto& forms: query.words)
		{
			const bool in_t = found(t, forms);
			const bool in_d = found(d, forms);
			const bool in_c = found(c, forms);
			if(!in_t && !in_d && !in_c)
			{
				return {};
			}
			hit.score += in_t ? 3 : 1;
			hit.in_title       = hit.in_title || in_t;
			hit.in_description = hit.in_description || in_d;
			hit.in_checklist   = hit.in_checklist || in_c;
		}
		hit.matched = true;
		return hit;
	}

	std::string found_in_text(const search_hit& hit)
	{
		std::vector<std::string> places;
		if(hit.in_title)
		{
			places.emplace_back("the title");
		}
		if(hit.in_description)
		{
			places.emplace_back("the description");
		}
		if(hit.in_checklist)
		{
			places.emplace_back("a checklist");
		}
		if(places.empty())
		{
			return {};
		}
		return "Found in " + text::join_and(std::span<const std::string>{places}) + ".";
	}

	std::string found_count_text(std::size_t n)
	{
		return n == 1 ? "1 task found." : std::to_string(n) + " tasks found.";
	}

	std::string no_match_text(std::string_view query)
	{
		return "No tasks match \xE2\x80\x9C" + std::string{query} + "\xE2\x80\x9D.";
	}
}
