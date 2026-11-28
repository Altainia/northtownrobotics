#pragma once

#include <string>

#include "mail/message.hpp"

namespace mail
{
	// The notice sent after a member changes their own password.
	//
	// Pure, like compose_password_reset. `when_text` is formatted by the
	// caller (display::date_time in the member's own setting). The body carries
	// no password and no token: it says when, and what to do if it was not them.
	message compose_password_changed(const std::string& to,
	                                 const std::string& when_text,
	                                 const std::string& site_url);
} // namespace mail
