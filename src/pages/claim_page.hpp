#pragma once

#include <Wt/WContainerWidget.h>

#include <string>

#include "auth/user_db.hpp"

// Redeem a claim link and establish a credential.
//
// The page's job is "finish setting up this account", and it is done when
// user_db::has_usable_credential() becomes true — not when a password is set.
// That framing is what makes adding "Sign in with Google instead" later a
// second button rather than a restructuring of this flow.
class claim_page: public Wt::WContainerWidget
{
public:
	claim_page(const std::string& raw_token, auth::user_db& users);

private:
	void build_invalid();
	void build_form(long long user_id);
	void build_done();

	std::string    m_raw_token;
	auth::user_db& m_users;
};
