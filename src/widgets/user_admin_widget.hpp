#pragma once

#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <memory>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"

// Account administration, rendered only for a session holding manage_users.
// The capability check lives in the caller (members_section); this widget
// assumes it has already passed, and user_db enforces every guard again
// regardless — a UI that hides a control is a courtesy, not a boundary.
class user_admin_widget: public Wt::WContainerWidget
{
public:
	user_admin_widget(auth::user_db& users, auth::session_data& session);

private:
	void build();
	void build_create_form(Wt::WContainerWidget* parent);
	void build_user_list(Wt::WContainerWidget* parent);
	void report(const std::string& message);

	auth::user_db&        m_users;
	auth::session_data&   m_session;
	Wt::WContainerWidget* m_body{nullptr};
	Wt::WText*            m_summary{nullptr};
	// The one place a raw claim token is ever visible. Cleared on any rebuild.
	std::string           m_last_claim_path;
};

std::unique_ptr<Wt::WWidget> make_user_admin_widget(auth::user_db& users, auth::session_data& session);
