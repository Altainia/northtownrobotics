#pragma once

#include <string>

#include "auth/sign_in_change.hpp"
#include "mail/message.hpp"

namespace mail
{
	// The notice sent after a member changes how they sign in: linking or
	// unlinking Google, or removing their password (spec
	// 2026-12-08-google-sign-in, "Notice mail"). There is no "set a password"
	// notice: a Google-only account gains a password only through a new claim
	// link from a coach, as the Remove password notice says.
	//
	// Pure, like compose_password_changed. `change` is the change made, named
	// in the mail as the member did it (auth::sign_in_change_words);
	// `when_text` is formatted by the caller (display::date_time in the
	// member's own setting). It carries no link, no Google address and no
	// Google account id: it says what and when, and what to do if it was not
	// them. After a removed password the account signs in only with Google,
	// where "Forgot your password?" cannot help, so that mail sends them to a
	// coach for a new link instead.
	message compose_sign_in_changed(const std::string& to, auth::sign_in_change change,
	                                const std::string& when_text);
} // namespace mail
