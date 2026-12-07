#include "mentions.hpp"

#include <algorithm>
#include <ranges>

#include "text.hpp"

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
			// Case-insensitive: someone typing "@alex smith" means the member
			// whose display name is "Alex Smith".
			if(!text::iequals(body.substr(pos, name.size()), name))
			{
				return false;
			}
			// Word boundary: match must end at end of body or non-alphanumeric character.
			// Without this, "@Alex Smith" would match the prefix in "@Alex Smithsonian's project".
			const std::size_t end = pos + name.size();
			if(end < body.size() && text::is_ascii_alnum(body[end]))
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
				if(!std::ranges::contains(out, entry.id))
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

	std::string mention_names_json(const std::vector<roster_entry>& roster, long long viewer_id)
	{
		std::string out{"["};
		bool        first = true;
		for(const auto& entry: roster)
		{
			if(entry.id == viewer_id)
			{
				continue;
			}
			if(!first)
			{
				out += ',';
			}
			first = false;
			out += '"';
			for(const char c: entry.display_name)
			{
				const auto byte = static_cast<unsigned char>(c);
				if(c == '"' || c == '\\')
				{
					out += '\\';
					out += c;
				}
				else if(byte < 0x20)
				{
					// The name rules refuse these; a name stored before them
					// still cannot break the array.
					static constexpr char hex[] = "0123456789abcdef";
					out += "\\u00";
					out += hex[byte >> 4];
					out += hex[byte & 0x0f];
				}
				else
				{
					out += c; // UTF-8 passes through: JSON is UTF-8
				}
			}
			out += '"';
		}
		out += ']';
		return out;
	}
} // namespace tasks
