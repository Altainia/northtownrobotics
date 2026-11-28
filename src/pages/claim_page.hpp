#pragma once

#include <Wt/WContainerWidget.h>

#include <functional>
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
	// on_redeemed runs after a successful redeem_claim, before the done state is
	// built: the app signs this tab out of whatever account it shows, since the
	// claimed account's other sign-ins have just been ended.
	claim_page(const std::string& raw_token, auth::user_db& users, std::function<void()> on_redeemed);

private:
	// Every one of the three states below opens with this and nothing else
	// may. The page rebuilds itself in place — clear() then build_X() — so a
	// heading added once in the constructor survives only until the first
	// rebuild, which is how the invalid-token branch came to render a page
	// with no <h1> at all. Making the heading each state's own first line
	// removes the possibility rather than the instance.
	void add_heading();
	void build_invalid();
	void build_form(long long user_id);
	void build_done();

	std::string    m_raw_token;
	auth::user_db& m_users;
	std::function<void()> m_on_redeemed;
};
