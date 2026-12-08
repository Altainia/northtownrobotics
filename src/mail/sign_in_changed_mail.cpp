#include "mail/sign_in_changed_mail.hpp"

#include <format>

namespace mail
{
	message compose_sign_in_changed(const std::string& to, std::string_view what, const std::string& when_text)
	{
		message m;
		m.to      = to;
		m.kind    = message_kind::immediate;
		m.subject = "How you sign in to Northtown Robotics changed";
		m.body    = std::format("On {}, you {} on your Northtown Robotics account.\n\n"
		                        "If this was you, there is nothing to do. If it was not, sign in on the team "
		                        "website and check My account, choose \"Forgot your password?\" on its sign-in "
		                        "page, or contact a coach.\n",
		                        when_text, what);
		return m;
	}
} // namespace mail
