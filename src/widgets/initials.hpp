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
		// One decoded code point and how many bytes it took. Decoding is
		// strict: an overlong form, a surrogate, anything above U+10FFFF, a
		// bad continuation byte or a truncated sequence is `valid == false`
		// over one byte. An invalid unit is never a letter and never joins a
		// cluster, so a broken name skips the bad byte and the badge is always
		// valid UTF-8.
		struct decoded
		{
			char32_t    code{0};
			std::size_t length{1};
			bool        valid{true};
		};

		inline decoded decode(std::string_view text, std::size_t at)
		{
			constexpr decoded invalid{0xFFFD, 1, false};
			const auto        lead = static_cast<unsigned char>(text[at]);
			if(lead < 0x80)
			{
				return {lead, 1, true};
			}
			std::size_t length   = 0;
			char32_t    code     = 0;
			char32_t    smallest = 0;
			if((lead >> 5) == 0x6)
			{
				length   = 2;
				code     = lead & 0x1FU;
				smallest = 0x80;
			}
			else if((lead >> 4) == 0xE)
			{
				length   = 3;
				code     = lead & 0x0FU;
				smallest = 0x800;
			}
			else if((lead >> 3) == 0x1E)
			{
				length   = 4;
				code     = lead & 0x07U;
				smallest = 0x10000;
			}
			else
			{
				return invalid;
			}
			if(at + length > text.size())
			{
				return invalid;
			}
			for(std::size_t i = 1; i < length; ++i)
			{
				const auto next = static_cast<unsigned char>(text[at + i]);
				if((next >> 6) != 0x2)
				{
					return invalid;
				}
				code = (code << 6) | (next & 0x3FU);
			}
			if(code < smallest || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF))
			{
				return invalid;
			}
			return {code, length, true};
		}

		inline bool is_space(char32_t c)
		{
			return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0xA0 || c == 0x3000 ||
			       (c >= 0x2000 && c <= 0x200A);
		}

		// ── Grapheme clusters, for the scripts is_letter accepts ──────────
		//
		// No ICU in this tree (and no new dependency for one badge), so this
		// is the subset of UAX #29 those scripts need, from compact tables: a
		// base character plus every combining mark (Mn, Mc, Me), variation
		// selector, emoji modifier and tag after it; ZWJ and the emoji or
		// pictograph after it (anything else after a ZWJ ends the cluster,
		// and the ZWJ is skipped); a regional-indicator pair; a Hangul L+V+T jamo sequence;
		// and an Indic conjunct (consonant + virama + consonant) kept whole,
		// as Unicode 15.1's rule does. A script whose clusters this cannot
		// find reliably (Sinhala, say) is left out of is_letter rather than
		// cut.

		// The nine regular Indic blocks, U+0900 to U+0D7F, share one layout:
		// the offset within the 128-point block says what a code point is.
		inline bool in_indic(char32_t c)
		{
			return c >= 0x0900 && c <= 0x0D7F;
		}

		inline bool is_indic_mark(char32_t c)
		{
			if(!in_indic(c))
			{
				return false;
			}
			const auto o = c & 0x7FU;
			return o <= 0x03 || (o >= 0x3A && o <= 0x3C) || (o >= 0x3E && o <= 0x4F) || (o >= 0x51 && o <= 0x57) ||
			       o == 0x62 || o == 0x63;
		}

		inline bool is_indic_letter(char32_t c)
		{
			if(!in_indic(c))
			{
				return false;
			}
			const auto o = c & 0x7FU;
			return (o >= 0x04 && o <= 0x39) || o == 0x3D || o == 0x50 || (o >= 0x58 && o <= 0x61) || o >= 0x72;
		}

		inline bool is_indic_consonant(char32_t c)
		{
			const auto o = c & 0x7FU;
			return in_indic(c) && ((o >= 0x15 && o <= 0x39) || (o >= 0x58 && o <= 0x5F));
		}

		inline bool is_indic_virama(char32_t c)
		{
			return in_indic(c) && (c & 0x7FU) == 0x4D;
		}

		// Everything that extends the character before it, whatever it is.
		inline bool is_extending(char32_t c)
		{
			return (c >= 0x0300 && c <= 0x036F) || (c >= 0x0483 && c <= 0x0489) ||  // Latin, Greek, Cyrillic marks
			       (c >= 0x0591 && c <= 0x05BD) || c == 0x05BF || c == 0x05C1 || c == 0x05C2 || c == 0x05C4 ||
			       c == 0x05C5 || c == 0x05C7 ||                                     // Hebrew points
			       (c >= 0x0610 && c <= 0x061A) || (c >= 0x064B && c <= 0x065F) || c == 0x0670 ||
			       (c >= 0x06D6 && c <= 0x06DC) || (c >= 0x06DF && c <= 0x06E4) || c == 0x06E7 || c == 0x06E8 ||
			       (c >= 0x06EA && c <= 0x06ED) ||                                   // Arabic marks
			       is_indic_mark(c) ||                                               // Indic vowel signs, viramas
			       c == 0x0E31 || (c >= 0x0E34 && c <= 0x0E3A) || (c >= 0x0E47 && c <= 0x0E4E) || // Thai marks
			       (c >= 0x1AB0 && c <= 0x1AFF) || (c >= 0x1DC0 && c <= 0x1DFF) || (c >= 0x20D0 && c <= 0x20FF) ||
			       (c >= 0x3099 && c <= 0x309A) || (c >= 0xFE20 && c <= 0xFE2F) ||  // more combining marks
			       (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xE0100 && c <= 0xE01EF) || // variation selectors
			       (c >= 0x1F3FB && c <= 0x1F3FF) ||                                 // emoji modifiers
			       (c >= 0xE0020 && c <= 0xE007F);                                   // emoji tags
		}

		inline bool is_regional_indicator(char32_t c)
		{
			return c >= 0x1F1E6 && c <= 0x1F1FF;
		}

		enum class jamo
		{
			none,
			l,
			v,
			t,
			lv,
			lvt
		};

		inline jamo jamo_of(char32_t c)
		{
			if((c >= 0x1100 && c <= 0x115F) || (c >= 0xA960 && c <= 0xA97C))
			{
				return jamo::l;
			}
			if((c >= 0x1160 && c <= 0x11A7) || (c >= 0xD7B0 && c <= 0xD7C6))
			{
				return jamo::v;
			}
			if((c >= 0x11A8 && c <= 0x11FF) || (c >= 0xD7CB && c <= 0xD7FB))
			{
				return jamo::t;
			}
			if(c >= 0xAC00 && c <= 0xD7A3)
			{
				return (c - 0xAC00) % 28 == 0 ? jamo::lv : jamo::lvt;
			}
			return jamo::none;
		}

		// UAX #29 GB6-GB8: what may follow each kind of Hangul piece.
		inline bool jamo_continues(jamo before, jamo next)
		{
			switch(before)
			{
				case jamo::l:
					return next == jamo::l || next == jamo::v || next == jamo::lv || next == jamo::lvt;
				case jamo::v:
				case jamo::lv:
					return next == jamo::v || next == jamo::t;
				case jamo::t:
				case jamo::lvt:
					return next == jamo::t;
				case jamo::none:
					return false;
			}
			return false;
		}

		// What a ZWJ may join: an emoji or pictograph (an approximation of
		// Extended_Pictographic from its blocks), and nothing else -- never a
		// letter, a space, a control or an invalid byte.
		inline bool is_pictographic(char32_t c)
		{
			return c == 0x00A9 || c == 0x00AE || c == 0x203C || c == 0x2049 || c == 0x2122 || c == 0x2139 ||
			       (c >= 0x2194 && c <= 0x21AA) || (c >= 0x231A && c <= 0x23FF) || (c >= 0x24C2 && c <= 0x25FF) ||
			       (c >= 0x2600 && c <= 0x27BF) || (c >= 0x2934 && c <= 0x2935) || (c >= 0x2B05 && c <= 0x2B55) ||
			       c == 0x3030 || c == 0x303D || c == 0x3297 || c == 0x3299 || (c >= 0x1F000 && c <= 0x1FAFF);
		}

		// Where the grapheme cluster starting at `at` ends.
		inline std::size_t cluster_end(std::string_view text, std::size_t at)
		{
			const auto  base   = decode(text, at);
			std::size_t end    = at + base.length;
			char32_t    prev   = base.code;
			jamo        hangul = jamo_of(base.code);

			if(is_regional_indicator(base.code) && end < text.size())
			{
				const auto pair = decode(text, end);
				if(is_regional_indicator(pair.code))
				{
					end += pair.length;
					prev = pair.code;
				}
			}

			while(end < text.size())
			{
				const auto next = decode(text, end);
				if(!next.valid)
				{
					break; // an invalid byte never joins
				}
				// ZWJ, and the emoji after it, join together or not at all: a
				// ZWJ followed by anything else ends the cluster before it, and
				// is then skipped on its own as a non-letter.
				if(next.code == 0x200D)
				{
					if(end + next.length >= text.size())
					{
						break;
					}
					const auto joined = decode(text, end + next.length);
					if(!joined.valid || !is_pictographic(joined.code))
					{
						break;
					}
					end += next.length + joined.length;
					prev   = joined.code;
					hangul = jamo::none;
					continue;
				}
				const auto next_jamo = jamo_of(next.code);
				const bool joins     = is_extending(next.code) ||
				                   (is_indic_virama(prev) && is_indic_consonant(next.code) &&
				                    (prev & ~0x7FU) == (next.code & ~0x7FU)) ||
				                   jamo_continues(hangul, next_jamo);
				if(!joins)
				{
					break;
				}
				if(next_jamo != jamo::none)
				{
					hangul = next_jamo;
				}
				else if(!is_extending(next.code))
				{
					hangul = jamo::none;
				}
				prev = next.code;
				end += next.length;
			}
			return end;
		}

		// Our own partial table, as display::date_order_for is: the scripts a
		// name on this team's roster is plausibly written in, each one whose
		// clusters cluster_end can find. Anything outside it -- punctuation,
		// digits, symbols, every emoji -- is not a letter, and is skipped
		// rather than drawn.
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
			       (c >= 0x0400 && c <= 0x0482) || (c >= 0x048A && c <= 0x052F) || // Cyrillic, not its marks
			       (c >= 0x0531 && c <= 0x0587) ||    // Armenian
			       (c >= 0x05D0 && c <= 0x05EA) ||    // Hebrew
			       (c >= 0x0620 && c <= 0x064A) ||    // Arabic
			       is_indic_letter(c) ||              // Devanagari to Malayalam, never a mark
			       (c >= 0x0E01 && c <= 0x0E2E) ||    // Thai consonants
			       (c >= 0x10A0 && c <= 0x10FF) ||    // Georgian
			       jamo_of(c) == jamo::l ||           // a leading Hangul jamo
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
				// One whole grapheme cluster at a time, skipped or taken: a
				// skipped emoji is never split, and a taken letter keeps every
				// mark, vowel sign or jamo that belongs to it.
				const auto d   = decode(name, i);
				const auto end = cluster_end(name, i);
				if(is_space(d.code))
				{
					word_taken = false;
					i          = end;
					continue;
				}
				if(skip_asides && opens_aside(d.code))
				{
					++aside;
					i = end;
					continue;
				}
				if(skip_asides && closes_aside(d.code))
				{
					if(aside > 0)
					{
						--aside;
					}
					i = end;
					continue;
				}
				if(aside > 0 || word_taken || !d.valid || !is_letter(d.code))
				{
					i = end;
					continue;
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
	// the aside is all there is), and a letter is a whole grapheme cluster:
	// its combining accents, Indic vowel signs and conjunct, Thai marks or
	// Hangul jamo included. Empty when no letter is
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
