#include "members_section.hpp"

#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <chrono>
#include <iostream>
#include <utility>

#include "form_field.hpp"
#include "user_admin_widget.hpp"

namespace
{
	long long now_ms()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(
		         std::chrono::system_clock::now().time_since_epoch())
		  .count();
	}

	// One message for every sign-in failure, and — because every path below
	// that reaches it has just paid the same ~300ms bcrypt cost, including
	// the rate-limited one via user_db::pay_authentication_cost() — one
	// timing profile too. Distinguishing "no such user" from "wrong
	// password" would hand out a list of real usernames; a fast response on
	// the rate-limited path would hand out the exact moment the window
	// reopens. Both are the same kind of leak, so both are closed the same
	// way: pay the cost, then say the same thing.
	constexpr auto signin_failure_message =
	  "We could not sign you in. Check your username and password and try again.";
} // namespace

members_section::members_section(const section_entry&                    section,
                                 auth::user_db&                          users,
                                 auth::session_data&                     session,
                                 contact::rate_limiter&                  login_ip_limiter,
                                 contact::rate_limiter&                  login_username_limiter,
                                 std::string                             source_ip,
                                 std::function<void(const std::string&)> on_signed_in,
                                 std::function<void()>                   on_signed_out):
  m_heading{section.heading},
  m_users{users},
  m_session{session},
  m_login_ip_limiter{login_ip_limiter},
  m_login_username_limiter{login_username_limiter},
  m_source_ip{std::move(source_ip)},
  m_on_signed_in{std::move(on_signed_in)},
  m_on_signed_out{std::move(on_signed_out)}
{
	setHtmlTagName("section");
	setStyleClass("section section-members");

	if(!m_heading.empty())
	{
		auto* const heading = addNew<Wt::WText>(m_heading);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

	m_body = addNew<Wt::WContainerWidget>();
	rebuild();
}

void members_section::rebuild()
{
	m_body->clear();

	if(m_session.logged_in)
	{
		build_account_panel();
	}
	else
	{
		build_signin_form();
	}
}

void members_section::build_signin_form()
{
	// Deliberately NOT a <form> element: Wt's progressive-bootstrap fallback
	// already wraps the page body in one, and HTML forbids nesting them. See
	// the long comment in contact_form_section.cpp for what breaks.
	auto* const form = m_body->addNew<Wt::WContainerWidget>();
	form->setStyleClass("members-form");

	auto* const summary = add_error_summary(form, "signin-summary");

	const auto username =
	  add_form_field(form, "signin-username", "Username", std::make_unique<Wt::WLineEdit>(), true);
	const auto password =
	  add_form_field(form, "signin-password", "Password", std::make_unique<Wt::WLineEdit>(), true);

	username.control->setAttributeValue("autocomplete", "username");
	// Password echo off, and named so a password manager offers the right
	// credential rather than treating it as a new one.
	dynamic_cast<Wt::WLineEdit*>(password.control)->setEchoMode(Wt::EchoMode::Password);
	password.control->setAttributeValue("autocomplete", "current-password");

	auto* const submit = form->addNew<Wt::WPushButton>("Sign in");
	submit->setStyleClass("button button-primary");

	submit->clicked().connect([this, summary, username, password] {
		clear_field_error(username);
		clear_field_error(password);
		summary->hide();

		const auto typed_username = username.control->valueText().toUTF8();
		const auto typed_password = password.control->valueText().toUTF8();

		const auto fail = [&] {
			summary->setText(signin_failure_message);
			summary->show();
			// Focus moves here so a screen-reader user learns the attempt
			// failed rather than silently re-reading the fields.
			summary->setFocus();
		};

		// A blank field is invalid on its face — whoever submitted it already
		// knows that, so failing fast here leaks nothing a timing attack could
		// use. It also means a click with nothing typed does not spend either
		// limiter's budget: contact_form_section.cpp establishes the house
		// pattern of validating before consulting the limiter, for the same
		// reason — a mistake should not cost someone their remaining attempts.
		if(typed_username.empty() || typed_password.empty())
		{
			fail();
			return;
		}

		// Two limiter instances with two different caps (see
		// render_context.hpp), so guessing one account from many addresses is
		// limited as well as many accounts from one address.
		const auto now = now_ms();
		if(!m_login_ip_limiter.allow(m_source_ip, now) || !m_login_username_limiter.allow(typed_username, now))
		{
			// Logged with the reason; shown without it. Still pays
			// authenticate()'s bcrypt cost via pay_authentication_cost() —
			// see the comment on signin_failure_message for why an early
			// return here would be its own kind of leak.
			std::cerr << "auth: sign-in rate limit reached for " << m_source_ip << "\n";
			m_users.pay_authentication_cost(typed_username, typed_password);
			fail();
			return;
		}

		auth::session_data candidate;
		if(!m_users.authenticate(typed_username, typed_password, candidate))
		{
			fail();
			return;
		}

		m_session = candidate;
		m_on_signed_in(m_users.create_session_token(candidate.user_id));
		rebuild();
	});
}

void members_section::build_account_panel()
{
	auto* const panel = m_body->addNew<Wt::WContainerWidget>();
	panel->setStyleClass("account-panel");

	auto* const who = panel->addNew<Wt::WText>();
	who->setInline(false);
	who->setStyleClass("account-identity");
	// Plain text, not XHTML: a display name is set by whoever provisioned the
	// account and is the one string here that a person typed. Format must be
	// set BEFORE text: setText() sanitises as XHTML while the format is still
	// the default, so calling it first stores a markup-containing name rewritten.
	who->setTextFormat(Wt::TextFormat::Plain);
	who->setText(Wt::WString::fromUTF8(m_session.display_name.empty() ? m_session.username
	                                                                 : m_session.display_name));

	auto* const role_text = panel->addNew<Wt::WText>();
	role_text->setInline(false);
	role_text->setStyleClass("account-role");
	role_text->setText(Wt::WString::fromUTF8(std::string{auth::role_label(m_session.user_role)}));

	// A list of exactly one row today. It is a list because that is where
	// "Remove password" and "Link Google account" go later — so that work adds
	// a row rather than redesigning this panel.
	auto* const methods_heading = panel->addNew<Wt::WText>("Sign-in methods");
	methods_heading->setInline(false);
	// h2, not h3: the members_gate section's own heading is always empty (see
	// content/pages.json — the page's h1 "Members" already says this), so
	// nothing renders an h2 above this. An h3 here would skip a level, which
	// axe only ever caught once Task 17 started scanning the signed-in state;
	// the signed-out gate has no heading below h1 at all, so this was
	// invisible to every axe run before that.
	methods_heading->setHtmlTagName("h2");

	auto* const methods = panel->addNew<Wt::WContainerWidget>();
	methods->setStyleClass("signin-methods");
	methods->setHtmlTagName("ul");

	auto* const password_row = methods->addNew<Wt::WContainerWidget>();
	password_row->setHtmlTagName("li");
	password_row->addNew<Wt::WText>("Password — set");

	// Removal is offered only when it would leave the account another way to
	// sign in. can_remove_credential() answers that, and today it always says
	// no — so no button renders, and the call site does not have to know why.
	if(m_users.can_remove_credential(m_session.user_id))
	{
		auto* const remove = password_row->addNew<Wt::WPushButton>("Remove password");
		remove->setStyleClass("button remove-credential");
	}

	auto* const sign_out = panel->addNew<Wt::WPushButton>("Sign out");
	sign_out->setStyleClass("button button-secondary");
	sign_out->clicked().connect([this] {
		m_on_signed_out();
		m_session = auth::session_data{};
		rebuild();
	});

	if(auth::can(m_session.capabilities, auth::capability::manage_users))
	{
		panel->addWidget(make_user_admin_widget(m_users, m_session));
	}
}

std::unique_ptr<Wt::WWidget> make_members_section(const section_entry&                    section,
                                                  auth::user_db&                          users,
                                                  auth::session_data&                     session,
                                                  contact::rate_limiter&                  login_ip_limiter,
                                                  contact::rate_limiter&                  login_username_limiter,
                                                  std::string                             source_ip,
                                                  std::function<void(const std::string&)> on_signed_in,
                                                  std::function<void()>                   on_signed_out)
{
	return std::make_unique<members_section>(section,
	                                         users,
	                                         session,
	                                         login_ip_limiter,
	                                         login_username_limiter,
	                                         std::move(source_ip),
	                                         std::move(on_signed_in),
	                                         std::move(on_signed_out));
}
