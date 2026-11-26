#pragma once

#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <memory>
#include <string>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "widgets/status_region.hpp"

namespace attendance
{
	class attendance_db;
}

// Account administration, rendered only for a session holding manage_users.
// The capability check lives in the caller (members_section); this widget
// assumes it has already passed, and user_db enforces every guard again
// regardless — a UI that hides a control is a courtesy, not a boundary.
class user_admin_widget: public Wt::WContainerWidget
{
public:
	// site_url is the site's own absolute base ("https://northtownrobotics.com"),
	// the same value main.cpp reads once from NORTHTOWN_SITE_URL and hands to
	// mail::service and members_section. This widget needs it because a claim
	// link now has to be readable off the screen AND scannable off a phone
	// camera, and neither works from the bare "/claim/<token>" path this used
	// to print: a path expects the coach to already know the host, and a QR
	// containing one opens nothing at all.
	//
	// attendance is the store the number field on student rows writes to.
	// Null shows no number field, as does a viewer without edit_attendance.
	user_admin_widget(auth::user_db&             users,
	                  auth::session_data&        session,
	                  const std::string&         site_url,
	                  attendance::attendance_db* attendance = nullptr);

private:
	void build();
	void build_create_form(Wt::WContainerWidget* parent);
	void build_user_list(Wt::WContainerWidget* parent);
	void build_number_field(Wt::WContainerWidget* row, const auth::user_entry& user);
	void report(const std::string& message);

	auth::user_db&        m_users;
	auth::session_data&   m_session;
	attendance::attendance_db* m_attendance{nullptr};
	// Copied, not held by reference: main.cpp's site_url outlives every
	// session, but members_section (this widget's only caller) holds its own
	// copy and this widget is rebuilt from it, so a copy keeps the ownership
	// story local rather than adding a fourth lifetime to reason about.
	std::string           m_site_url;
	Wt::WContainerWidget* m_body{nullptr};
	status_region         m_status;
	// The one place a raw claim token is ever visible, and the single source
	// of truth for both the link text and the QR beside it.
	//
	// Read on every build(), not cleared by it: a rebuild triggered by some
	// other control on this panel re-renders the link (and the QR) rather
	// than dropping them mid-task. What actually ends the display is a fresh
	// panel — this widget lives on /members, not /admin (members_section
	// appends it to the signed-in account panel), and a navigation away and
	// back constructs a new one with this empty — or a re-mint that failed,
	// which clears it here so a dead link cannot sit under a failure message.
	// Whatever the lifetime is, the link text and the QR share it exactly,
	// because both hang off this one member.
	std::string           m_last_claim_path;
};

std::unique_ptr<Wt::WWidget> make_user_admin_widget(auth::user_db& users, auth::session_data& session,
                                                    const std::string&         site_url,
                                                    attendance::attendance_db* attendance = nullptr);
