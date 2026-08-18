#include "mentions.hpp"

#include <algorithm>
#include <cctype>

namespace tasks
{
	namespace
	{
		bool matches_at(std::string_view body, std::size_t pos, std::string_view name)
		{
			if(name.empty() || pos + name.size() > body.size())
			{
				return false;
			}
			for(std::size_t i = 0; i < name.size(); ++i)
			{
				const auto a = std::tolower(static_cast<unsigned char>(body[pos + i]));
				const auto b = std::tolower(static_cast<unsigned char>(name[i]));
				if(a != b)
				{
					return false;
				}
			}
			// Word boundary: match must end at end of body or non-alphanumeric character.
			// Without this, "@Alex Smith" would match the prefix in "@Alex Smithsonian's project".
			const std::size_t end = pos + name.size();
			if(end < body.size() && std::isalnum(static_cast<unsigned char>(body[end])))
			{
				return false;
			}
			return true;
		}
	} // namespace

	std::vector<long long> parse_mentions(std::string_view                 body,
	                                      const std::vector<roster_entry>& roster,
	                                      long long                        author_id)
	{
		std::vector<long long> out;

		for(std::size_t i = 0; i < body.size(); ++i)
		{
			if(body[i] != '@')
			{
				continue;
			}
			const std::size_t start = i + 1;

			// Rule 1: the longest display name that matches here.
			std::size_t best = 0;
			for(const auto& entry: roster)
			{
				if(entry.display_name.size() > best && matches_at(body, start, entry.display_name))
				{
					best = entry.display_name.size();
				}
			}
			if(best == 0)
			{
				continue;
			}

			// Rule 2: EVERY account whose name is that match, not the first.
			for(const auto& entry: roster)
			{
				if(entry.display_name.size() != best || !matches_at(body, start, entry.display_name))
				{
					continue;
				}
				if(entry.id == author_id)
				{
					continue; // a self-mention is not a notification
				}
				if(std::find(out.begin(), out.end(), entry.id) == out.end())
				{
					out.push_back(entry.id);
				}
			}

			// Skip the matched name, so a name containing '@' cannot match
			// a second time from inside itself. The loop's ++i does the last
			// step.
			i = start + best - 1;
		}

		return out;
	}
} // namespace tasks
