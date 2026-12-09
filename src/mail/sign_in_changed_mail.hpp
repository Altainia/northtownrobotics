#pragma once

#include <string>
#include <string_view>

#include "mail/message.hpp"

namespace mail
{
	// The notice sent after a member changes how they sign in: linking or
	// unlinking Google, setting a password or removing it (spec
	// 2026-12-08-google-sign-in, "Notice mail").
	//
	// Pure, like compose_password_changed. `what` names the change as the
	// member did it ("linked a Google account", auth::sign_in_change_words);
	// `when_text` is formatted by the caller (display::date_time in the
	// member's own setting). It carries no link, no Google address and no
	// Google account id: it says what and when, and what to do if it was not
	// them.
	message compose_sign_in_changed(const std::string& to, std::string_view what, const std::string& when_text);
} // namespace mail
