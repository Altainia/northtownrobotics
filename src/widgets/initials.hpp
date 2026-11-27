#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// The letters drawn in a person's round badge: the board's cards and the
// header card on My account. One copy, because a display name is whatever
// whoever provisioned the account typed, and the rule for turning that into
// one or two letters is the part that drifts.
//
// Pure, no Wt, and header-only for ui_text.hpp's reason: tests/CMakeLists.txt
// lists each target's sources by hand.
//
// The letters are decorative wherever they are shown (aria-hidden), with the
// name in text beside them. An empty result means "no letter to draw", and the
// caller shows the person icon (ui::icon::person) instead -- never "(" or an
// emoji cut in half.
namespace ui
{
	namespace initials_detail
	{
		// One decoded code point and how many bytes it took. Malformed UTF-8
		// decodes to U+FFFD over one byte, which is not a letter, so a broken
		// name skips the bad byte rather than emitting it.
		struct decoded
		{
			char32_t    code{0};
			std::size_t length{1};
		};

		inline decoded decode(std::string_view text, std::size_t at)
		{
			const auto lead = static_cast<unsigned char>(text[at]);
			if(lead < 0x80)
			{
				return {lead, 1};
			}
			std::size_t length = 0;
			char32_t    code   = 0;
			if((lead >> 5) == 0x6)
			{
				length = 2;
				code   = lead & 0x1FU;
			}
			else if((lead >> 4) == 0xE)
			{
				length = 3;
				code   = lead & 0x0FU;
			}
			else if((lead >> 3) == 0x1E)
			{
				length = 4;
				code   = lead & 0x07U;
			}
			else
			{
				return {0xFFFD, 1};
			}
			if(at + length > text.size())
			{
				return {0xFFFD, 1};
			}
			for(std::size_t i = 1; i < length; ++i)
			{
				const auto next = static_cast<unsigned char>(text[at + i]);
				if((next >> 6) != 0x2)
				{
					return {0xFFFD, 1};
				}
				code = (code << 6) | (next & 0x3FU);
			}
			return {code, length};
		}

		inline bool is_space(char32_t c)
		{
			return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0xA0 || c == 0x3000 ||
			       (c >= 0x2000 && c <= 0x200A);
		}

		// A mark that belongs to the character before it: combining accents,
		// variation selectors, the zero-width joiner. Kept with their letter so
		// "e" + U+0301 stays "é", never a bare "e" with the accent dropped onto
		// whatever follows.
		inline bool is_extending(char32_t c)
		{
			return (c >= 0x0300 && c <= 0x036F) || (c >= 0x1AB0 && c <= 0x1AFF) ||
			       (c >= 0x1DC0 && c <= 0x1DFF) || (c >= 0x20D0 && c <= 0x20FF) ||
			       (c >= 0xFE20 && c <= 0xFE2F) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x200D ||
			       (c >= 0x0483 && c <= 0x0489) || (c >= 0x0591 && c <= 0x05BD) ||
			       (c >= 0x064B && c <= 0x065F) || (c >= 0x3099 && c <= 0x309A);
		}

		// Our own partial table, as display::date_order_for is: the scripts a
		// name on this team's roster is plausibly written in. Anything outside
		// it -- punctuation, digits, symbols, every emoji -- is not a letter,
		// and is skipped rather than drawn.
		inline bool is_letter(char32_t c)
		{
			if((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))
			{
				return true;
			}
			if(c < 0xC0)
			{
				return false;
			}
			if(c == 0xD7 || c == 0xF7)
			{
				return false; // multiplication and division signs
			}
			return (c <= 0x024F) ||                   // Latin-1 letters, Latin Extended-A and -B
			       (c >= 0x0370 && c <= 0x03FF) ||    // Greek
			       (c >= 0x0400 && c <= 0x052F) ||    // Cyrillic
			       (c >= 0x0531 && c <= 0x0587) ||    // Armenian
			       (c >= 0x05D0 && c <= 0x05EA) ||    // Hebrew
			       (c >= 0x0620 && c <= 0x064A) ||    // Arabic
			       (c >= 0x0900 && c <= 0x0DFF) ||    // the Indic scripts
			       (c >= 0x0E01 && c <= 0x0E30) ||    // Thai
			       (c >= 0x10A0 && c <= 0x10FF) ||    // Georgian
			       (c >= 0x1100 && c <= 0x11FF) ||    // Hangul Jamo
			       (c >= 0x1E00 && c <= 0x1FFF) ||    // Latin Extended Additional, Greek Extended
			       (c >= 0x3041 && c <= 0x3096) ||    // Hiragana
			       (c >= 0x30A1 && c <= 0x30FA) ||    // Katakana
			       (c >= 0x3400 && c <= 0x4DBF) ||    // CJK Extension A
			       (c >= 0x4E00 && c <= 0x9FFF) ||    // CJK Unified Ideographs
			       (c >= 0xAC00 && c <= 0xD7A3);      // Hangul syllables
		}

		inline bool opens_aside(char32_t c)
		{
			return c == '(' || c == '[' || c == '{';
		}

		inline bool closes_aside(char32_t c)
		{
			return c == ')' || c == ']' || c == '}';
		}

		// The initials, taking at most `wanted` letters. With skip_asides, a
		// bracketed aside -- "(Coach)", "[TA]" -- is not part of the name.
		inline std::string collect(std::string_view name, int wanted, bool skip_asides)
		{
			std::string out;
			int         taken      = 0;
			int         aside      = 0;
			bool        word_taken = false;
			std::size_t i          = 0;
			while(i < name.size() && taken < wanted)
			{
				const auto d = decode(name, i);
				if(is_space(d.code))
				{
					word_taken = false;
					i += d.length;
					continue;
				}
				if(skip_asides && opens_aside(d.code))
				{
					++aside;
					i += d.length;
					continue;
				}
				if(skip_asides && closes_aside(d.code))
				{
					if(aside > 0)
					{
						--aside;
					}
					i += d.length;
					continue;
				}
				if(aside > 0 || word_taken || !is_letter(d.code))
				{
					i += d.length;
					continue;
				}

				// A letter: it, and every mark that extends it.
				std::size_t end = i + d.length;
				while(end < name.size())
				{
					const auto mark = decode(name, end);
					if(!is_extending(mark.code))
					{
						break;
					}
					end += mark.length;
				}
				std::string letter{name.substr(i, end - i)};
				// Only ASCII lower case is raised (text.hpp's rule: no locale);
				// anything else is kept as it is.
				if(letter[0] >= 'a' && letter[0] <= 'z')
				{
					letter[0] = static_cast<char>(letter[0] - 'a' + 'A');
				}
				out += letter;
				++taken;
				word_taken = true;
				i          = end;
			}
			return out;
		}
	} // namespace initials_detail

	// The first letter of each of the first two words that have one, upper
	// case: "Ava Quill" -> "AQ", "Jun" -> "J", "Dr. Sam Okafor" -> "DS". A
	// word's leading punctuation is skipped ("'Kai' Moss" -> "KM"), a
	// bracketed aside is not part of the name ("(Coach) Rivera" -> "R", unless
	// the aside is all there is), and a letter is a whole user-perceived
	// character, its combining accents included. Empty when no letter is
	// found at all: an emoji-only name, whitespace, nothing.
	inline std::string initials_of(std::string_view display_name)
	{
		auto out = initials_detail::collect(display_name, 2, true);
		if(out.empty())
		{
			out = initials_detail::collect(display_name, 2, false);
		}
		return out;
	}
} // namespace ui
