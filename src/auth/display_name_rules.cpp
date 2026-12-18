#include "auth/display_name_rules.hpp"

#include <string>

#include "text.hpp"

namespace auth
{
	namespace
	{
		// Unicode Cc: C0, DEL and C1.
		constexpr bool is_control(char32_t c)
		{
			return c <= 0x1F || (c >= 0x7F && c <= 0x9F);
		}
	} // namespace

	std::string normalize_display_name(std::string_view text)
	{
		std::string out;
		out.reserve(text.size());
		bool pending_space = false;
		for(std::size_t at = 0; at < text.size();)
		{
			const auto unit = text::decode_utf8(text, at);
			if(unit.valid && is_name_space(unit.code))
			{
				pending_space = !out.empty();
			}
			else
			{
				if(pending_space)
				{
					out.push_back(' ');
					pending_space = false;
				}
				out.append(text.substr(at, unit.length));
			}
			at += unit.length;
		}
		return out;
	}

	std::optional<std::string> display_name_refusal(std::string_view normalized)
	{
		if(normalized.empty())
		{
			return "Enter a name.";
		}
		std::size_t length     = 0;
		bool        has_at     = false;
		bool        has_unseen = false;
		for(std::size_t at = 0; at < normalized.size();)
		{
			const auto unit = text::decode_utf8(normalized, at);
			if(!unit.valid)
			{
				return "That name could not be read as text. Type it again.";
			}
			has_at     = has_at || unit.code == '@';
			has_unseen = has_unseen || is_control(unit.code) || draws_nothing(unit.code);
			++length;
			at += unit.length;
		}
		if(has_at)
		{
			return "A name cannot contain @.";
		}
		if(has_unseen)
		{
			return "A name cannot contain invisible or control characters.";
		}
		if(length > display_name_max_length)
		{
			return "A name can be at most " + std::to_string(display_name_max_length) + " characters.";
		}
		return std::nullopt;
	}

	std::string display_name_key(std::string_view normalized)
	{
		return text::to_lower(normalized);
	}
} // namespace auth
