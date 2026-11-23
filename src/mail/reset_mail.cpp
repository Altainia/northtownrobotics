#include "mail/reset_mail.hpp"

#include <format>

#include "paths.hpp"

namespace mail
{
	message compose_password_reset(const std::string& to, const std::string& raw_token,
	                               const std::string& site_url)
	{
		message m;
		m.to      = to;
		m.kind    = message_kind::immediate;
		m.subject = "Set a new password for Northtown Robotics";

		// No username, and the address is not repeated into the body — see the
		// header comment for what that does and does not buy (the link itself
		// shows the username to whoever opens it). The link, what it does, how
		// long it lasts, and what to do if you did not ask for it.
		m.body = std::format("Somebody asked to set a new password for a Northtown Robotics account "
		                     "using this address.\n\n"
		                     "Open this link to choose a new password:\n\n  {}{}{}\n\n"
		                     "The link works once and expires in 7 days.\n\n"
		                     "If you did not ask for this, ignore this message. Nothing changes unless "
		                     "the link is opened, and your current password still works.\n",
		                     site_url,
		                     paths::claim_prefix,
		                     raw_token);

		return m;
	}
} // namespace mail
