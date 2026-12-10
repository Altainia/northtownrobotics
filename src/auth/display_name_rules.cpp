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
		constexpr bool is_control(char32_t c)
		{
			return c <= 0x1F || (c >= 0x7F && c <= 0x9F);
		}

		// Every character that draws nothing, whatever its category, so that two
		// names cannot differ only by one of them, and no name is made of them
		// alone. Our own table, since there is no ICU here:
		// - Cf that draws nothing or reorders what is drawn: the soft hyphen,
		//   the Arabic letter mark, the Mongolian vowel separator, the zero-width
		//   space, non-joiner and joiner and the directional marks, the
		//   embeddings and overrides, the invisible operators, the isolates and
		//   the deprecated format characters, the byte order mark, the
		//   interlinear annotation characters, the Egyptian hieroglyph format
		//   controls, the shorthand format controls, the musical symbol
		//   beam and phrase controls, and the tag characters;
		// - Mn that draws nothing: the combining grapheme joiner, the Mongolian
		//   free variation selectors, the Khmer inherent vowels and both blocks
		//   of variation selectors (so an emoji's presentation selector is
		//   refused too: a name with one and a name without look the same);
		// - letters and symbols that draw nothing: the four Hangul fillers and
		//   the blank Braille pattern.
		// A Cf character outside it (an Arabic number sign, say) draws
		// something and is left alone.
		constexpr bool draws_nothing(char32_t c)
		{
			return c == 0x00AD || c == 0x034F || c == 0x061C || c == 0x115F || c == 0x1160 ||
			       (c >= 0x17B4 && c <= 0x17B5) || (c >= 0x180B && c <= 0x180F) || (c >= 0x200B && c <= 0x200F) ||
			       (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x2064) || (c >= 0x2066 && c <= 0x206F) ||
			       c == 0x2800 || c == 0x3164 || (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF || c == 0xFFA0 ||
			       (c >= 0xFFF9 && c <= 0xFFFB) || (c >= 0x13430 && c <= 0x1343F) || (c >= 0x1BCA0 && c <= 0x1BCA3) ||
			       (c >= 0x1D173 && c <= 0x1D17A) || c == 0xE0001 || (c >= 0xE0020 && c <= 0xE007F) ||
			       (c >= 0xE0100 && c <= 0xE01EF);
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
