#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "text.hpp"

// How this site names an actor it can no longer look up.
//
// Deliberately a header of its own rather than a corner of user_db.hpp, and
// the reason is tasks::settings_view: that widget takes an INJECTED resolver
// (std::function<std::optional<std::string>(long long)>) instead of a
// user_db&, specifically so it can be unit-tested without a database. Making
// it include user_db.hpp to learn one string would undo that. So the
// vocabulary lives here, where anything can reach it, and the lookup that
// needs a database — auth::display_name_for — stays in user_db.hpp.
namespace auth
{
	// One spelling, because there used to be two.
	//
	// Seven widgets each carried their own `user.has_value() ?
	// user->display_name : "a removed member"`, and an eighth — the admin
	// history screen — said "(deleted user)" instead. Same rule, same
	// situation, different words: the History screen called a departed coach
	// something the five task screens did not.
	inline constexpr std::string_view removed_member_name = "a removed member";

	// The display half of the ids-not-names discipline that auth_event,
	// revision_record and task_settings_event all state: those tables keep
	// actor_id and never a name, deliberately, so a removed account leaves
	// legible history without leaving a person's name in the database.
	//
	// The absence is spelled out rather than left blank — a blank cell reads
	// as a bug rather than as a departure.
	// The name to show for an account that does exist: its display name,
	// or its username when the display name is blank. One rule, because the
	// attendance store's person lookup and the attendance screens each wrote
	// it out separately, through different lookups.
	inline std::string name_or_username(std::string_view display_name, std::string_view username)
	{
		return std::string{text::is_blank(display_name) ? username : display_name};
	}

	inline std::string display_name_or_removed(const std::optional<std::string>& resolved)
	{
		return resolved.value_or(std::string{removed_member_name});
	}
} // namespace auth
