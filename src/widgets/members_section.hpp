#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WWidget.h>

#include <functional>
#include <memory>
#include <string>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_guard.hpp"
#include "content/page.hpp"
#include "mail/mail_service.hpp"
#include "tasks/task_db.hpp"

// The /members gate. Renders the sign-in form when signed out, the account
// panel when signed in, and delegates to the admin panel when the session
// holds manage_users.
//
// Dependencies are taken individually rather than as a render_context: that
// struct is a stack temporary owned by the page controller and is gone by the
// time any click handler here runs. The references below outlive the widget;
// source_ip and the callbacks are copied.
class members_section: public Wt::WContainerWidget
{
public:
	// site_url defaults for the same reason task_editor.hpp's media_dir
	// does: most of this file's call sites (every existing test) do not
	// exercise the confirmation link's exact host, so they need no change
	// for this parameter to exist. section_renderers.cpp, the one
	// production call site, passes ctx.site_url explicitly.
	members_section(const section_entry&                      section,
	                auth::user_db&                            users,
	                auth::session_data&                       session,
	                contact::rate_limiter&                    login_ip_limiter,
	                contact::rate_limiter&                    login_username_limiter,
	                std::string                               source_ip,
	                std::function<void(const std::string&)>   on_signed_in,
	                std::function<void()>                     on_signed_out,
	                tasks::task_db&                           tasks_store,
	                mail::service&                            mail_service,
	                std::string                               site_url = "https://northtownrobotics.com");

private:
	// Tears down and rebuilds the body, so signing in or out swaps the whole
	// panel without a page load — and renders identically on a fresh request.
	void rebuild();
	void build_signin_form();
	void build_account_panel();
	// The board-preference checkboxes, appended to the account panel only for
	// a session holding use_task_board — a real capability check, not a role
	// comparison, since parent holds the role but nothing else here does
	// either.
	void build_task_preferences(Wt::WContainerWidget* panel);
	// The optional-address panel: add, confirm, remove. Reads and writes
	// through m_users' email_for/set_email/remove_email/mint_verification_token,
	// and sends the confirmation link through m_mail — never through
	// render_context, per this class's own header comment.
	void build_email_panel(Wt::WContainerWidget* panel);

	std::string                             m_heading;
	auth::user_db&                          m_users;
	auth::session_data&                     m_session;
	contact::rate_limiter&                  m_login_ip_limiter;
	contact::rate_limiter&                  m_login_username_limiter;
	std::string                             m_source_ip;
	std::function<void(const std::string&)> m_on_signed_in;
	std::function<void()>                   m_on_signed_out;
	tasks::task_db&                         m_tasks_store;
	// Taken and stored by reference, exactly as m_tasks_store is — never a
	// captured render_context, per this class's own header comment.
	mail::service&                          m_mail;
	std::string                             m_site_url;
	Wt::WContainerWidget*                   m_body{nullptr};
};

std::unique_ptr<Wt::WWidget> make_members_section(const section_entry&                    section,
                                                  auth::user_db&                          users,
                                                  auth::session_data&                     session,
                                                  contact::rate_limiter&                  login_ip_limiter,
                                                  contact::rate_limiter&                  login_username_limiter,
                                                  std::string                             source_ip,
                                                  std::function<void(const std::string&)> on_signed_in,
                                                  std::function<void()>                   on_signed_out,
                                                  tasks::task_db&                         tasks_store,
                                                  mail::service&                          mail_service,
                                                  std::string site_url = "https://northtownrobotics.com");
