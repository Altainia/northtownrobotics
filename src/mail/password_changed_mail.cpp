#include "mail/password_changed_mail.hpp"

#include <format>

namespace mail
{
	message compose_password_changed(const std::string& to,
	                                 const std::string& when_text,
	                                 const std::string& site_url)
	{
		message m;
		m.to      = to;
		m.kind    = message_kind::immediate;
		m.subject = "Your Northtown Robotics password was changed";
		m.body    = std::format("The password for your Northtown Robotics account was changed on {}.\n\n"
		                        "Every other device that was signed in has been signed out.\n\n"
		                        "If this was you, there is nothing to do. If it was not, open "
		                        "{}/members and choose \"Forgot your password?\" to set a new one, "
		                        "or contact a coach.\n",
		                        when_text,
		                        site_url);
		return m;
	}
} // namespace mail
