#include "mail/sign_in_changed_mail.hpp"

#include <format>
#include <string_view>

namespace mail
{
	namespace
	{
		std::string_view if_not_you(auth::sign_in_change change)
		{
			if(change == auth::sign_in_change::password_removed)
			{
				return "If this was you, there is nothing to do. If it was not, contact a coach: your account now "
				       "signs in only with Google, and a coach can send you a new link to set up a password.\n";
			}
			return "If this was you, there is nothing to do. If it was not, sign in on the team website and check "
			       "My account, choose \"Forgot your password?\" on its sign-in page, or contact a coach.\n";
		}
	} // namespace

	message compose_sign_in_changed(const std::string& to, auth::sign_in_change change, const std::string& when_text)
	{
		message m;
		m.to      = to;
		m.kind    = message_kind::immediate;
		m.subject = "How you sign in to Northtown Robotics changed";
		m.body    = std::format("On {}, you {} on your Northtown Robotics account.\n\n{}", when_text,
		                        auth::sign_in_change_words(change), if_not_you(change));
		return m;
	}
} // namespace mail
