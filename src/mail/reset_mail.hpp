#pragma once

#include <string>

#include "mail/message.hpp"

namespace mail
{
	// The message behind a self-service password reset.
	//
	// A pure function for the reason compose_contact_digest is one: what a
	// message SAYS is the part most worth testing and the part a live SMTP
	// server cannot help you check.
	//
	// The body names no username, and does not repeat the address it is sent
	// to. That keeps the plaintext itself uninformative to a shoulder-reader
	// or a forwarded copy — but it is NOT a protection against whoever holds
	// the message, and must not be read as one: the link it carries opens
	// /claim/<token>, which renders "Choose a password for the account
	// '<name>'" without consuming the token. Anyone who can read this mail
	// can read the username from one click, and already holds a complete
	// takeover token for that account anyway, so the username is the smaller
	// of the two things they have. Omitting it is tidiness, not a boundary.
	message compose_password_reset(const std::string& to, const std::string& raw_token,
	                               const std::string& site_url);
} // namespace mail
