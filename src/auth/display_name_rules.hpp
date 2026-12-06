#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// What a display name is (accounts names and task grant spec, "The name
// rules"). Every path that sets one goes through these: My account, a coach's
// override in Manage, the claim page, account creation and --create-admin
// (user_db::create_user and user_db::set_display_name call them, so a caller
// cannot skip them), and auth migration version 7 over the names already
// stored.
//
// Pure, no Wt. No ICU either: the refused characters are our own small table
// (Unicode Cc, and the Cf characters that are invisible), and composition is
// not normalized, so a composed and a decomposed "Zoë" are two names -- an
// accepted gap, like lookalike letters from two scripts.
namespace auth
{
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
