#include "members_section.hpp"

#include <Wt/WCheckBox.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <chrono>
#include <iostream>
#include <utility>

#include "form_field.hpp"
#include "paths.hpp"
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
                                 std::function<void()>                   on_signed_out,
                                 tasks::task_db&                         tasks_store,
                                 mail::service&                          mail_service,
                                 std::string                             site_url):
  m_heading{section.heading},
  m_users{users},
  m_session{session},
  m_login_ip_limiter{login_ip_limiter},
  m_login_username_limiter{login_username_limiter},
  m_source_ip{std::move(source_ip)},
  m_on_signed_in{std::move(on_signed_in)},
  m_on_signed_out{std::move(on_signed_out)},
  m_tasks_store{tasks_store},
  m_mail{mail_service},
  m_site_url{std::move(site_url)}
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

	// Named, so the button and both fields' Enter key run the SAME handler
	// rather than two copies free to drift apart.
	const auto attempt_signin = [this, summary, username, password] {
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
	};

	submit->clicked().connect(attempt_signin);

	// Enter submits, from either field. This site's house pattern is that a
	// form is submitted by its button (contact_form_section.cpp does not do
	// this), and sign-in diverges from it deliberately: it is the most-used
	// interaction here and the one place habit makes Enter the expected way
	// through. Without these, typing a password and pressing Enter did
	// NOTHING — no error, no attempt, no hint that the button was the only
	// path.
	//
	// Both fields, not just the password: a member who corrects their
	// username and presses Enter there expects the same thing, and a form
	// where the key works in one field and not its neighbour is worse than
	// one where it never works at all.
	username.control->enterPressed().connect(attempt_signin);
	password.control->enterPressed().connect(attempt_signin);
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

	build_task_preferences(panel);
	build_email_panel(panel);

	if(auth::can(m_session.capabilities, auth::capability::manage_users))
	{
		panel->addWidget(make_user_admin_widget(m_users, m_session));
	}
}

void members_section::build_task_preferences(Wt::WContainerWidget* panel)
{
	// m_session.capabilities, not a captured snapshot: build_signin_form()
	// assigns m_session and calls rebuild() in place, without reconstructing
	// this widget, so a snapshot taken at construction would still read the
	// signed-out capabilities (0) on the very same render that just signed
	// someone in — exactly the manage_users check two lines above this
	// method needs the live reference for, and for the same reason. Also a
	// real capability check, not a role comparison: parent holds the role
	// but not use_task_board, and nothing here special-cases roles by name.
	if(!auth::can(m_session.capabilities, auth::capability::use_task_board))
	{
		return;
	}

	auto* const section = panel->addNew<Wt::WContainerWidget>();
	section->setStyleClass("task-preferences");

	auto* const heading = section->addNew<Wt::WText>();
	heading->setInline(false);
	// Plain before setText: see the class comment on why every WText here
	// carrying anything but a fixed string sets format first.
	heading->setTextFormat(Wt::TextFormat::Plain);
	heading->setText("Task board notifications");
	// h2, a sibling of "Sign-in methods" above: the members_gate section's
	// own heading is always empty (see that heading's comment), so nothing
	// renders an h2 above either one.
	heading->setHtmlTagName("h2");

	auto* const live = add_live_region(section);

	const auto prefs = m_tasks_store.prefs_for(m_session.user_id);

	auto* const assign_row = section->addNew<Wt::WContainerWidget>();
	assign_row->setStyleClass("task-preference-row");
	auto* const assign_box = assign_row->addWidget(std::make_unique<Wt::WCheckBox>());
	assign_box->setId("task-pref-watch-on-assign");
	assign_box->setChecked(prefs.watch_on_assign);
	auto* const assign_label = assign_row->addNew<Wt::WLabel>();
	assign_label->setTextFormat(Wt::TextFormat::Plain);
	assign_label->setText("Notify me when I am assigned to a task");
	assign_label->setBuddy(assign_box);

	auto* const create_row = section->addNew<Wt::WContainerWidget>();
	create_row->setStyleClass("task-preference-row");
	auto* const create_box = create_row->addWidget(std::make_unique<Wt::WCheckBox>());
	create_box->setId("task-pref-watch-on-create");
	create_box->setChecked(prefs.watch_on_create);
	auto* const create_label = create_row->addNew<Wt::WLabel>();
	create_label->setTextFormat(Wt::TextFormat::Plain);
	create_label->setText("Notify me when I create a task");
	create_label->setBuddy(create_box);

	auto* const save = section->addNew<Wt::WPushButton>("Save");
	save->setStyleClass("button task-preferences-save");
	save->clicked().connect([this, assign_box, create_box, live] {
		tasks::user_prefs_entry next;
		next.watch_on_assign = assign_box->isChecked();
		next.watch_on_create = create_box->isChecked();
		m_tasks_store.set_prefs(m_session.user_id, next);
		live->setText("Preferences saved.");
	});
}

void members_section::build_email_panel(Wt::WContainerWidget* panel)
{
	auto* const section = panel->addNew<Wt::WContainerWidget>();
	section->setStyleClass("account-email");

	auto* const heading = section->addNew<Wt::WText>();
	heading->setInline(false);
	heading->setTextFormat(Wt::TextFormat::Plain);
	heading->setText("Email address (optional)");
	// h2, a sibling of "Sign-in methods" and "Task board notifications"
	// above, for the identical reason build_task_preferences' own comment
	// gives: the members_gate section's own heading is always empty in
	// production, so nothing renders an h2 above this one either. An h3
	// here would skip a level exactly the way the original regression did
	// — see "the account panel's sign-in methods heading is an h2, not an
	// h3" in tests/test_members_section.cpp, which pins that no <h3>
	// appears anywhere in the signed-in render at all.
	heading->setHtmlTagName("h2");

	auto* const explain = section->addNew<Wt::WText>();
	explain->setInline(false);
	explain->setStyleClass("field-help");
	explain->setTextFormat(Wt::TextFormat::Plain);
	// Says what it is FOR and that it is a choice. A screen that implies an
	// address is required is exactly what this design refuses — most members
	// of this team are minors and most will never set one.
	explain->setText("You do not need one. If you add an address and confirm it, the site can send "
	                 "you a password reset link, and task notifications if you turn them on. "
	                 "You can remove it at any time.");

	auto* const summary = add_error_summary(section, "email-summary");

	const auto state = m_users.email_for(m_session.user_id);

	auto* const status = section->addNew<Wt::WText>();
	status->setInline(false);
	status->setId("email-status");
	status->setStyleClass("email-status");
	status->setTextFormat(Wt::TextFormat::Plain);
	if(state.address.empty())
	{
		status->setText("No address on this account.");
	}
	else if(state.verified)
	{
		status->setText("Your address is confirmed.");
	}
	else if(!m_email_notification_failed && m_mail.configured())
	{
		// Never implies the address is usable. Unverified is treated exactly
		// as absent by every sender, and the screen must say the same thing
		// the code does.
		status->setText("Your address is not confirmed yet. Check your inbox for the link.");
	}
	else
	{
		// Reached whenever this address's confirmation link is NOT actually
		// on its way: mail is unconfigured (production today, and every
		// development machine — the site's most common state), or this
		// instance's own last save attempt minted no token to send. Saying
		// "check your inbox" here would be a lie the code itself already
		// knows is false — nothing was ever handed to m_mail. Never tells
		// them to check anything; tells them who can actually help.
		status->setText("Your address is saved but not confirmed — the site could not send a "
		                "confirmation link. Ask a coach.");
	}

	const auto field =
	  add_form_field(section, "email-address", "Email address", std::make_unique<Wt::WLineEdit>(), false);
	field.control->setValueText(Wt::WString::fromUTF8(state.address));
	field.control->setAttributeValue("autocomplete", "email");

	auto* const save = section->addNew<Wt::WPushButton>("Save and send a confirmation link");
	save->setId("email-save");
	save->setStyleClass("button button-primary");
	save->clicked().connect([this, summary, field] {
		clear_field_error(field);
		summary->hide();

		const auto typed = field.control->valueText().toUTF8();

		// Both limiters, as sign-in uses them: this button sends mail to an
		// address the person typed, so without a limit it is a way to have the
		// site mail-bomb anyone.
		const auto now = now_ms();
		if(!m_login_ip_limiter.allow(m_source_ip, now) ||
		   !m_login_username_limiter.allow(m_session.username, now))
		{
			summary->setText("Too many attempts. Wait a while and try again.");
			summary->show();
			summary->setFocus();
			return;
		}

		if(m_users.set_email(m_session.user_id, typed, m_session.user_id) != auth::email_error::none)
		{
			set_field_error(field, "That does not look like an email address.");
			summary->setText("Your address was not saved.");
			summary->show();
			summary->setFocus();
			return;
		}

		const auto token = m_users.mint_verification_token(m_session.user_id, m_session.user_id);
		if(token.has_value())
		{
			// A real link exists to send, whether or not m_mail can actually
			// carry it right now — send_now() is itself a no-op when
			// unconfigured, so THIS flag tracks only whether minting
			// succeeded, and the unconfigured case is read straight off
			// m_mail.configured() in build_email_panel instead of being
			// duplicated here.
			m_email_notification_failed = false;

			mail::message m;
			m.to      = typed;
			m.subject = "Confirm your Northtown Robotics email address";
			m.body    = "Somebody added this address to a Northtown Robotics account.\n\n"
			            "Confirm it by opening this link:\n\n  " +
			            m_site_url + std::string{paths::verify_prefix} + *token +
			            "\n\nIf that was not you, ignore this message — nothing will be sent here "
			            "unless the link is opened.\n";
			m.kind = mail::message_kind::immediate;
			m_mail.send_now(m);
		}
		else
		{
			// A real failure, not the supported "mail unconfigured" state —
			// mint_verification_token() only returns nothing when something
			// actually went wrong minting the token itself, so this is worth
			// an operator's attention the way every other unexpected failure
			// in this file is. Logged here, not inside mint_verification_token:
			// that function has no way to know whether its caller was about
			// to route the result to a person waiting on a screen.
			std::cerr << "auth: minting a verification token failed for user " << m_session.user_id << "\n";
			m_email_notification_failed = true;
		}

		rebuild();
	});

	if(!state.address.empty())
	{
		auto* const remove = section->addNew<Wt::WPushButton>("Remove my address");
		remove->setId("email-remove");
		remove->setStyleClass("button");
		remove->clicked().connect([this] {
			m_users.remove_email(m_session.user_id, m_session.user_id);
			rebuild();
		});
	}
}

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
                                                  std::string                             site_url)
{
	return std::make_unique<members_section>(section,
	                                         users,
	                                         session,
	                                         login_ip_limiter,
	                                         login_username_limiter,
	                                         std::move(source_ip),
	                                         std::move(on_signed_in),
	                                         std::move(on_signed_out),
	                                         tasks_store,
	                                         mail_service,
	                                         std::move(site_url));
}
