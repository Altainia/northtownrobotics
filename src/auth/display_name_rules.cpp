#include "auth/display_name_rules.hpp"

#include <string>

#include "text.hpp"

namespace auth
{
	namespace
	{
		// Whitespace a name is normalized over: ASCII's, U+0085 NEXT LINE, and
		// every Unicode space separator (Zs) and the line and paragraph
		// separators. Each looks like a space, or like nothing, so each becomes
		// one ASCII space or goes.
		constexpr bool is_name_space(char32_t c)
		{
			return c == ' ' || (c >= 0x09 && c <= 0x0D) || c == 0x85 || c == 0xA0 || c == 0x1680 ||
			       (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F ||
			       c == 0x3000;
		}

		// Unicode Cc: C0, DEL and C1.
		constexpr bool is_control(char32_t c) { return c <= 0x1F || (c >= 0x7F && c <= 0x9F); }

		// The Unicode Cf characters that draw nothing or reorder what is drawn:
		// the soft hyphen, the Arabic letter mark, the Mongolian vowel
		// separator, the zero-width space, non-joiner and joiner and the
		// directional marks, the embeddings and overrides, the invisible
		// operators, the isolates and the deprecated format characters, the
		// byte order mark, and the interlinear annotation characters. Our own
		// table, since there is no ICU here; a Cf character outside it (an
		// Arabic number sign, say) draws something and is left alone.
		constexpr bool is_invisible_format(char32_t c)
		{
			return c == 0x00AD || c == 0x061C || c == 0x180E || (c >= 0x200B && c <= 0x200F) ||
			       (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x2064) || (c >= 0x2066 && c <= 0x206F) ||
			       c == 0xFEFF || (c >= 0xFFF9 && c <= 0xFFFB);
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
			has_unseen = has_unseen || is_control(unit.code) || is_invisible_format(unit.code);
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

	std::string display_name_key(std::string_view normalized) { return text::to_lower(normalized); }
} // namespace auth
