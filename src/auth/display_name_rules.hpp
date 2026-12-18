#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "text.hpp"

// What a display name is (accounts names and task grant spec, "The name
// rules"). Every path that sets one goes through these: My account, a coach's
// override in Manage, the claim page, account creation and --create-admin
// (user_db::create_user and user_db::set_display_name call them, so a caller
// cannot skip them).
//
// Pure, no Wt. No ICU either: the refused characters are our own small table
// (Unicode Cc, and the Cf characters that are invisible), and composition is
// not normalized, so a composed and a decomposed "Zoë" are two names -- an
// accepted gap, like lookalike letters from two scripts.
namespace auth
{
	// The two character tables are public so that other text a person types
	// and others read (a checklist's items and names) judges "blank" the same
	// way; a second table is the copy that drifts.

	// Whitespace a name is normalized over: ASCII's, U+0085 NEXT LINE, and
	// every Unicode space separator (Zs) and the line and paragraph
	// separators. Each looks like a space, or like nothing, so each becomes
	// one ASCII space or goes.
	inline constexpr bool is_name_space(char32_t c)
	{
		return c == ' ' || (c >= 0x09 && c <= 0x0D) || c == 0x85 || c == 0xA0 || c == 0x1680 ||
		       (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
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
	inline constexpr bool draws_nothing(char32_t c)
	{
		return c == 0x00AD || c == 0x034F || c == 0x061C || c == 0x115F || c == 0x1160 ||
		       (c >= 0x17B4 && c <= 0x17B5) || (c >= 0x180B && c <= 0x180F) || (c >= 0x200B && c <= 0x200F) ||
		       (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x2064) || (c >= 0x2066 && c <= 0x206F) ||
		       c == 0x2800 || c == 0x3164 || (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF || c == 0xFFA0 ||
		       (c >= 0xFFF9 && c <= 0xFFFB) || (c >= 0x13430 && c <= 0x1343F) || (c >= 0x1BCA0 && c <= 0x1BCA3) ||
		       (c >= 0x1D173 && c <= 0x1D17A) || c == 0xE0001 || (c >= 0xE0020 && c <= 0xE007F) ||
		       (c >= 0xE0100 && c <= 0xE01EF);
	}

	// Unicode Cc: C0, DEL and C1.
	inline constexpr bool is_control(char32_t c)
	{
		return c <= 0x1F || (c >= 0x7F && c <= 0x9F);
	}

	// Text a reader would see as nothing: only whitespace (is_name_space),
	// control characters and characters that draw nothing (draws_nothing),
	// or empty. Bytes that are not valid UTF-8 are something. A checklist's
	// name and items and a schedule's name are blank when this holds; a
	// second loop over the tables is the copy that drifts.
	inline constexpr bool draws_no_text(std::string_view text)
	{
		for(std::size_t at = 0; at < text.size();)
		{
			const auto unit = text::decode_utf8(text, at);
			if(!unit.valid || !(is_name_space(unit.code) || is_control(unit.code) || draws_nothing(unit.code)))
			{
				return false;
			}
			at += unit.length;
		}
		return true;
	}

	// Counted in code points after normalizing.
	inline constexpr std::size_t display_name_max_length = 40;

	// The refusal for a name whose key another account holds. It never says
	// whose: a name is not a way to find out who is on the roster.
	inline constexpr std::string_view display_name_taken_sentence = "That name is already in use. Choose another.";

	// The refusal, and the note in place of a form, for an account whose own
	// name only a coach may change (no change_own_name).
	inline constexpr std::string_view display_name_by_coach_sentence = "Your name can be changed by a coach.";

	// Leading and trailing whitespace removed, and every inner run of it one
	// ASCII space. Whitespace is ASCII's, and the Unicode spaces that look
	// like one (no-break, em, ideographic and the rest), so "Sam<NBSP>Lee"
	// cannot pass for "Sam Lee" under another key. Bytes that are not valid
	// UTF-8 are kept as they are, for display_name_refusal to refuse.
	std::string normalize_display_name(std::string_view text);

	// What is wrong with a normalized name, as a sentence to show, or nullopt
	// for a name that may be stored: refused when empty, not valid UTF-8,
	// containing @, containing a control (Cc) character or one that draws
	// nothing (whatever its category), or longer than display_name_max_length code points.
	std::optional<std::string> display_name_refusal(std::string_view normalized);

	// The normalized name with ASCII letters folded to lower case, and
	// nothing else changed. Stored as auth_user.display_name_key under a
	// unique index: two names are the same exactly when their keys are.
	std::string display_name_key(std::string_view normalized);
} // namespace auth
