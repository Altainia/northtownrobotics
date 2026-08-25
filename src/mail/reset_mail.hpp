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
	// It never names the account. The recipient knows which account is theirs,
	// and a username is half of a credential — putting it in mail hands it to
	// whoever reads over their shoulder or receives a forwarded copy.
	message compose_password_reset(const std::string& to, const std::string& raw_token,
	                               const std::string& site_url);
} // namespace mail
