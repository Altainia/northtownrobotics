#include "members_section.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WComboBox.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WText.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <ranges>
#include <thread>
#include <utility>
#include <vector>

#include "admin/admin_routes.hpp"
#include "auth/display_name.hpp"
#include "auth/display_name_rules.hpp"
#include "display/date_format.hpp"
#include "form_field.hpp"
#include "mail/reset_mail.hpp"
#include "paths.hpp"
#include "widgets/button.hpp"
#include "widgets/change_name_page.hpp"
#include "widgets/change_password_form.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_checkbox.hpp"
#include "widgets/icons.hpp"
#include "widgets/initials.hpp"
#include "widgets/name_form.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/sign_in_methods.hpp"
#include "widgets/ui_text.hpp"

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

	// One sentence, every outcome of a password-reset request: sent, unknown
	// username, no address on file, address present but unconfirmed, rate
	// limited. It lives out here, beside signin_failure_message and for the
	// identical reason — the moment the success and refusal paths say
	// different things, this form answers "does this username exist?" and
	// "does this member have a confirmed address?" for anybody who asks, and
	// most members of this team are minors.
	constexpr auto reset_response =
	  "If that account has a confirmed email address, a link is on its way. "
	  "It works once and expires in 7 days.";

	// The same sentence is not enough on its own: the WORK behind it differs
	// enormously. An account that exists and has a confirmed address runs a
	// write transaction (replace the prior claim token, insert the new one,
	// insert an audit row, commit — an fsync) and then opens a SECOND SQLite
	// file to enqueue the message. Every refusal returns after a single
	// SELECT, or, for the blank and rate-limited paths, after no database
	// work at all. That is a millisecond-scale difference, and a difference
	// in the MEAN is recoverable by averaging however small it is: production
	// allows 100 requests an hour from one address, which is enough to walk a
	// team-sized roster of minors and learn which names exist.
	//
	// The sign-in form above closes its own version of this with
	// pay_authentication_cost(), which works there because the expensive
	// thing (a bcrypt verify) can be performed for an account that does not
	// exist, against a dummy hash. That trick is not available here: the
	// expensive thing is a WRITE, and there is no account to write against
	// when the username is unknown. Faking it by minting tokens and audit
	// rows for accounts nobody asked about would pollute the audit trail this
	// project treats as evidence — and adding some other constant cost to
	// both paths would not help at all, because it shifts both means by the
	// same amount and leaves the gap between them exactly where it was.
	//
	// So this closes the channel from the other end: every path answers at
	// the same instant rather than after the same amount of work. 250ms is
	// far above any single-row write and fsync on this database, and lands in
	// the same neighbourhood as the ~300ms every sign-in attempt on this same
	// page already costs, so it is not a new kind of delay for this screen.
	//
	// What a floor COSTS, in this deployment's real numbers, because it is
	// not a detail: a floored request holds a request thread, and this site
	// runs on Wt's default pool of 10 — wt_config.template.xml sets no
	// <num-threads>, and neither the Dockerfile nor the README passes
	// --threads. That is one WIOService serving accepts, socket reads, static
	// files and every page on the site, not a pool belonging to this form. So
	// 10 / 250ms = 40 floored requests per second starves the WHOLE site, and
	// 4/s costs a tenth of its capacity. That arithmetic is why the per-IP
	// refusal below does NOT pay the floor: with it paying, one address could
	// hold threads for as long as it cared to and the limiter bounded
	// nothing. Without it, the per-IP cap of 100/hour is also a cap on how
	// much of the pool one address can consume — 100 x 250ms = 25 seconds of
	// thread time per hour, so starving the pool needs on the order of 1,440
	// addresses rather than one.
	//
	// Residual, stated plainly: a floor only holds while the real work fits
	// under it. If a request ever overruns 250ms — a badly contended disk, a
	// database far larger than this team will ever have — that request is
	// late, and only the paths that do real work can be late. It bounds the
	// leak rather than removing it.
	constexpr auto reset_response_floor = std::chrono::milliseconds{250};

	// A card's way to save: with JavaScript, the sentence "Saved as you
	// change it." (each control's changed() saves); without, a Save button
	// running the same handler. scripted_slot builds the sentence on the Ajax
	// upgrade, so a scripted visitor never has a Save that does nothing extra,
	// and the button carries .script-needed so the moment between the
	// plain-HTML response and the upgrade does not show it either.
	void add_card_save(Wt::WContainerWidget* card, const std::string& button_id, const std::string& button_class,
	                   std::function<void()> save)
	{
		card->addNew<ui::scripted_slot>(
		  [](Wt::WContainerWidget* slot) { ui::add_paragraph(slot, "Saved as you change it.", "field-help card-saved-note"); },
		  [button_id, button_class, save](Wt::WContainerWidget* slot) {
			  auto* const button = ui::add_button(slot, "Save", ui::button_kind::secondary, button_id);
			  button->addStyleClass(button_class);
			  button->addStyleClass("script-needed");
			  button->clicked().connect(save);
		  });
	}

	// "username · Role · password set · no email address": who this account
	// is, in one line under the name. The address is the member's own, on
	// their own page. A Student holds none and can add none, so their line
	// says nothing about one.
	std::string account_summary(const auth::session_data& session, bool password_set,
	                            const auth::email_state& email)
	{
		auto line = session.username + " · " + std::string{auth::role_label(session.user_role)} + " · " +
		            (password_set ? "password set" : "password not set");
		if(session.user_role == auth::role::student)
		{
			return line;
		}
		std::string address = "no email address";
		if(!email.address.empty())
		{
			address = email.verified ? email.address : email.address + " (not confirmed)";
		}
		return line + " · " + address;
	}
} // namespace

members_section::members_section(const section_entry&                    section,
                                 auth::user_db&                          users,
                                 auth::session_data&                     session,
                                 contact::rate_limiter&                  login_ip_limiter,
                                 contact::rate_limiter&                  login_username_limiter,
                                 contact::rate_limiter&                  email_limiter,
                                 contact::rate_limiter&                  reset_limiter,
                                 std::string                             source_ip,
                                 std::function<void(const std::string&)> on_signed_in,
                                 std::function<void()>                   on_sign_out,
                                 tasks::task_db&                         tasks_store,
                                 mail::service&                          mail_service,
                                 std::string                             site_url,
                                 std::function<void()>                   on_display_prefs_saved,
                                 std::string                             sign_in_notice,
                                 std::function<void()>                   on_signed_out,
                                 const auth::google_sign_in*             google,
                                 std::function<auth::tab_return()>       google_return,
                                 std::string                             account_notice):
  m_heading{section.heading},
  m_users{users},
  m_session{session},
  m_login_ip_limiter{login_ip_limiter},
  m_login_username_limiter{login_username_limiter},
  m_email_limiter{email_limiter},
  m_reset_limiter{reset_limiter},
  m_source_ip{std::move(source_ip)},
  m_on_signed_in{std::move(on_signed_in)},
  m_on_sign_out{std::move(on_sign_out)},
  m_tasks_store{tasks_store},
  m_mail{mail_service},
  m_site_url{std::move(site_url)},
  m_on_display_prefs_saved{std::move(on_display_prefs_saved)},
  m_sign_in_notice{std::move(sign_in_notice)},
  m_check{ui::make_actor_check(users, session, std::move(on_signed_out))},
  m_google{google},
  m_google_return{std::move(google_return)},
  m_account_notice{std::move(account_notice)}
{
	setHtmlTagName("section");
	setStyleClass("section section-members");

	if(!m_heading.empty())
	{
		auto* const heading = addNew<Wt::WText>(m_heading);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

	// The browser's call back, a moment after a removal's update has put the
	// rebuilt card's status region on the page (focus_after_removal).
	m_email_removed.connect([this] {
		if(m_session.logged_in)
		{
			m_signin_status.announce("Email removed.");
		}
	});

	m_body    = addNew<Wt::WContainerWidget>();
	m_confirm = addNew<ui::confirm_popup>("account-page-confirm");
	// However it closes, nothing typed stays in the closed <dialog>'s markup,
	// and the next open starts from the name as it is.
	m_name_dialog = addNew<ui::modal_dialog>("change-name-dialog", "Change name");
	m_name_dialog->closed().connect([this] { m_name_dialog->content()->clear(); });
	m_methods_dialog = addNew<ui::modal_dialog>("signin-method-dialog", "Signing in");
	m_methods_dialog->closed().connect([this] { m_methods_dialog->content()->clear(); });
	m_link = std::make_unique<ui::google_link_runner>(methods_deps());
	rebuild();
}

namespace
{
	// Whether this session's browser runs scripts: a confirmation is the
	// popup then, and in place otherwise.
	bool scripted()
	{
		const auto* const app = Wt::WApplication::instance();
		return app != nullptr && app->environment().ajax();
	}
} // namespace

void members_section::keep_email_draft()
{
	if(m_email_input == nullptr)
	{
		return;
	}
	const auto typed = m_email_input->valueText().toUTF8();
	if(typed != m_users.email_for(m_session.user_id).address)
	{
		m_email_draft = typed;
	}
}

void members_section::focus_after_removal()
{
	// rebuild() made the card's live region anew, and text written into a
	// live region in the update that creates it is often not spoken. With
	// JavaScript the browser asks for the announcement once that update has
	// landed; without, the page this post returns simply shows it.
	if(Wt::WApplication::instance()->environment().ajax())
	{
		doJavaScript("setTimeout(function(){" + m_email_removed.createCall({}) + "},100);");
	}
	else
	{
		m_signin_status.announce("Email removed.");
	}
	ui::focus_in_place({"email-address"});
}

void members_section::bind_page_heading(Wt::WText* heading, std::string signed_out_title)
{
	m_page_heading     = heading;
	m_signed_out_title = std::move(signed_out_title);
	update_page_heading();
}

void members_section::update_page_heading()
{
	if(m_page_heading == nullptr)
	{
		return;
	}
	const std::string title = m_session.logged_in ? std::string{signed_in_title} : m_signed_out_title;
	// Plain: the signed-out title is the CMS page title, which an editor typed.
	ui::set_plain_text(m_page_heading, title);
	if(auto* const app = Wt::WApplication::instance(); app != nullptr && on_page(*app))
	{
		app->setTitle(Wt::WString::fromUTF8(title + " | Northtown Robotics"));
	}
}

bool members_section::on_page(const Wt::WApplication& app) const
{
	// A widget northtown_app has retired (moved out of the content area after
	// a sign-in navigated elsewhere) has no ancestor that is the
	// application's root.
	for(const Wt::WWidget* at = this; at != nullptr; at = at->parent())
	{
		if(at == app.root())
		{
			return true;
		}
	}
	return false;
}

void members_section::rebuild()
{
	// The select and the popup are about to be destroyed with the rest of the
	// body.
	m_digest_select       = nullptr;
	m_password_dialog     = nullptr;
	m_email_input         = nullptr;
	m_email_remove_button = nullptr;
	m_identity            = nullptr;
	m_badge               = nullptr;
	m_signin_name         = nullptr;
	m_methods             = nullptr;
	m_signin_heading      = nullptr;
	m_account_summary     = nullptr;
	// Its opener is about to go, and a sign-out or another account's
	// sign-in must not leave the last one's name open.
	if(m_name_dialog != nullptr && m_name_dialog->is_open())
	{
		m_name_dialog->close();
	}
	// Likewise a password typed into the ways-in popup.
	if(m_methods_dialog != nullptr && m_methods_dialog->is_open())
	{
		m_methods_dialog->close();
	}
	// Signed out (or another account signed in) with a question open: it
	// was not this session's, and its opener is about to go.
	if(m_confirm != nullptr && m_confirm->is_open() &&
	   (!m_session.logged_in || (m_remove_asked.has_value() && m_remove_asked->user_id != m_session.user_id)))
	{
		m_confirm->close();
	}
	m_digest_offered.clear();
	m_signin_summary = nullptr;
	// A Link Google press belongs to the sign-in that made it: a sign-in or
	// sign-out on this tab forgets it, so a later answer links nothing.
	if(m_link)
	{
		m_link->clear();
	}
	m_body->clear();
	update_page_heading();

	// Signed out, this is a form page (the 35rem centered column); My account
	// lays out its own wide cards.
	if(m_session.logged_in)
	{
		removeStyleClass("form-page");
	}
	else
	{
		addStyleClass("form-page");
	}

	if(m_session.logged_in)
	{
		build_account_panel();
	}
	else
	{
		build_signin_form();
		build_reset_form();
	}
}

void members_section::build_signin_form()
{
	// Why this tab is on the sign-in page, when the application says: its
	// sign-in ended elsewhere, or its account is gone. Above the form, in a
	// polite live region (status_region's announcement), so it is read
	// before the fields rather than interrupting them.
	if(!m_sign_in_notice.empty())
	{
		status_region notice;
		notice.attach(m_body, "signin-notice-summary");
		notice.announce(m_sign_in_notice);
	}

	// Sign in with Google, above the username and password (spec
	// 2026-12-08-google-sign-in, Goal 1), only while Google is on. Wt's
	// redirect flow, never its popup: the press leaves for Google with or
	// without JavaScript, this session waits suspended, and Google's answer
	// arrives in it (google_answered). formnovalidate for the Sign in
	// button's reason below: without JavaScript the press is a native
	// submit, which the empty required fields would otherwise block.
	if(m_google != nullptr)
	{
		auto* const google = m_body->addNew<Wt::WContainerWidget>();
		google->setStyleClass("signin-google");
		auto* const button = ui::add_button(google, "Sign in with Google", ui::button_kind::secondary, "signin-google");
		button->setAttributeValue("formnovalidate", "formnovalidate");
		button->clicked().connect([this] {
			// A fresh process per press: a person who came back without
			// finishing (Back from Google) and presses again starts over.
			m_google_attempt = std::make_unique<auth::google_attempt>(
			  *m_google, [this](const auth::google_answer& answer) { google_answered(answer); });
		});
	}

	// Deliberately NOT a <form> element: Wt's progressive-bootstrap fallback
	// already wraps the page body in one, and HTML forbids nesting them. See
	// the long comment in contact_form_section.cpp for what breaks.
	auto* const form = m_body->addNew<Wt::WContainerWidget>();
	form->setStyleClass("members-form");

	auto* const summary = add_error_summary(form, "signin-summary");
	m_signin_summary    = summary;

	const auto username =
	  add_form_field(form, "signin-username", "Username", std::make_unique<Wt::WLineEdit>(), true);
	// Named so a password manager offers the right credential rather than
	// treating it as a new one.
	const auto password = add_password_field(form, "signin-password", "Password", "current-password", true);

	username.control->setAttributeValue("autocomplete", "username");
	// The sign-in form is the signed-out page's task. Set once at build; a
	// failed attempt does not rebuild the form, and fail() below moves focus
	// to the error summary afterwards, so this never steals it back.
	username.control->setFocus(true);

	auto* const submit = ui::add_button(form, "Sign in", ui::button_kind::primary);
	// formnovalidate, and it is load-bearing on exactly one path.
	//
	// Wt's progressive-bootstrap fallback wraps the ENTIRE page body in one
	// <form id="Wt-form">, so every control on this page belongs to a single
	// HTML form however many logical forms are rendered. add_form_field()
	// puts a real `required` attribute on each required control. With
	// scripting ON that costs nothing: Wt intercepts the click and never
	// performs a native submit, so the browser's constraint validation never
	// runs at all. With scripting OFF the click IS a native submit — and the
	// browser refuses it while ANY required control in the form is empty,
	// including one belonging to a different logical form entirely.
	//
	// Once mail is configured, build_reset_form() below adds a second
	// required username to this same page. Without this attribute a no-JS
	// visitor could then submit NEITHER form: Sign in blocked by the empty
	// reset field, "Email me a link" blocked by the empty sign-in fields,
	// with Chrome silently focusing the offending control and nothing
	// reaching the server. That defeats the documented reason the no-JS path
	// exists (README: "a school-managed browser with scripting restricted").
	//
	// Nothing is lost by skipping validation for this submission: the handler
	// below fails fast on an empty username or password before consulting
	// either limiter, so a blank submit is refused server-side and costs
	// nobody their remaining attempts. `required` STAYS on the fields — it is
	// what conveys required-ness to assistive technology, and this attribute
	// does not remove it.
	submit->setAttributeValue("formnovalidate", "formnovalidate");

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

		finish_sign_in(std::move(candidate));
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

void members_section::build_reset_form()
{
	// The same rule build_email_panel follows: with no mail server there is
	// no way to deliver a link, and offering the control anyway teaches
	// people that this site's buttons do not work. Production is in this
	// state today.
	if(!m_mail.configured())
	{
		return;
	}

	// Not a <form> element, for the reason build_signin_form gives above:
	// Wt's progressive-bootstrap fallback already wraps the page body in one.
	auto* const form = m_body->addNew<Wt::WContainerWidget>();
	form->setStyleClass("members-form reset-form");

	auto* const heading = form->addNew<Wt::WText>();
	heading->setInline(false);
	// h2, never h3. The members_gate section's own heading is empty in
	// production (content/pages.json — the page's <h1> already says
	// "Members"), so nothing renders an h2 above this one; an h3 skips a
	// level, and this is the page the e2e suite renders SIGNED OUT under axe
	// with zero exclusions.
	heading->setHtmlTagName("h2");
	ui::set_plain_text(heading, "Forgot your password?");

	auto* const explain = form->addNew<Wt::WText>();
	explain->setInline(false);
	explain->setStyleClass("field-help");
	explain->setTextFormat(Wt::TextFormat::Plain);
	// Says plainly that this only works with a confirmed address, so somebody
	// without one is not left waiting for mail that will never come. Saying
	// it here, before anything is typed, is not a leak: it is true of the
	// form, not of any particular account.
	explain->setText("If you have confirmed an email address on your account, we can send you a "
	                 "link to set a new password. If you have not, ask a coach for a new link "
	                 "instead.");
	// A Student account never holds an address (students-no-email spec), so
	// this form can never help one. True of every student, never of a
	// particular account, so it leaks nothing.
	ui::add_paragraph(form, "Students: ask a coach for a new link.", "field-help")->setId("reset-student-note");

	auto* const summary = add_error_summary(form, "reset-summary");

	const auto username =
	  add_form_field(form, "reset-username", "Username", std::make_unique<Wt::WLineEdit>(), true);
	username.control->setAttributeValue("autocomplete", "username");

	auto* const submit = ui::add_button(form, "Email me a link", ui::button_kind::secondary, "reset-request");
	// The other half of the pair — see build_signin_form's own comment above
	// for the mechanism. Without this, a no-JS visitor pressing this button
	// is refused by the browser over the empty sign-in fields, which have
	// nothing to do with requesting a reset. The handler below already
	// answers a blank username with the same sentence as every other outcome,
	// so skipping client-side validation changes no observable behaviour.
	submit->setAttributeValue("formnovalidate", "formnovalidate");

	// Named, so the button and the field's Enter key run the SAME handler
	// rather than two copies free to drift apart — build_signin_form's own
	// convention.
	const auto request_reset = [this, summary, username] {
		// Measured from the first statement of the handler, so everything
		// below — including the limiter checks — is inside the window.
		const auto started = std::chrono::steady_clock::now();

		const auto typed = username.control->valueText().toUTF8();

		// The ONE place the sentence is set. Every exit below goes through it,
		// including the per-IP one that deliberately skips the floor, so
		// splitting the timing did not split the wording: there is still
		// exactly one setText in this function, and a branch cannot say
		// something different without first growing its own copy of it.
		const auto say = [summary] {
			summary->setText(reset_response);
			summary->show();
			// Focus moves here so a screen-reader user hears the answer rather
			// than silently re-reading the field.
			summary->setFocus();
		};

		// say(), held back to the floor. Everything that has looked at an
		// account — or refused to say whether it looked — answers through
		// this one, so the paths whose duration is a fact ABOUT AN ACCOUNT
		// all share a single instant.
		const auto respond = [say, started] {
			const auto spent = std::chrono::steady_clock::now() - started;
			if(spent < reset_response_floor)
			{
				std::this_thread::sleep_for(reset_response_floor - spent);
			}

			say();
		};

		// Blank spends no BUDGET: validate before spending, the convention
		// build_signin_form and build_email_panel both follow. A mistake must
		// not cost somebody their remaining attempts — and here it would cost
		// them somebody else's too. The per-username bucket a blank click
		// would charge is keyed on the empty string, which is nobody's, so
		// the real damage is the per-IP bucket: one mis-click burning a slot
		// shared by every member behind a single school NAT.
		//
		// It still pays the floor, because respond() is the only way out. No
		// separate reasoning was needed to decide that: a blank submission
		// tells an attacker nothing they did not already know (they typed
		// it), so it need not be indistinguishable from anything — it just
		// costs nothing to include, and including it is one fewer exception
		// for a later reader to check.
		if(typed.empty())
		{
			respond();
			return;
		}

		// Both budgets: per username and per source. This button sends mail to
		// an address the visitor does not control and cannot see, so without a
		// limit it is a way to have the site repeatedly mail somebody else.
		//
		// This form's OWN per-username budget — not the sign-in one, and not
		// the address panel's either. Not the sign-in one because a member
		// who asks for a reset must not thereby be locked out of signing in,
		// and the person hitting that has already forgotten their password.
		// Not the panel's because the two key the same limiter on different
		// things: this name was typed by an unauthenticated stranger, the
		// panel's is the name of whoever is signed in. Sharing one instance
		// let five submissions naming a member — five slots of the sender's
		// own per-IP budget — shut that member's address panel for the hour,
		// and hourly repetition kept them from ever confirming an address,
		// which is the only way anyone gains self-service reset at all.
		const auto now = now_ms();

		// Per SOURCE first, and the order is load-bearing rather than
		// stylistic. These were one short-circuited condition, which meant a
		// visitor who kept submitting the SAME username spent that name's
		// budget, was refused by it from then on, and never reached the
		// per-IP check at all — so the per-IP cap was never consumed, never
		// tripped, and bounded nothing. Checking the source first makes every
		// request that gets this far cost a slot from the cap that is
		// actually meant to stop a flood.
		if(!m_login_ip_limiter.allow(m_source_ip, now))
		{
			// NO floor, and this is the one exit that skips it. The reasoning
			// is the blank-input reasoning above, word for word: how fast
			// this address has been submitting is a fact about the submitter,
			// who already knows it, and not a fact about any account. Nothing
			// here has looked at an account, or even at the username — the
			// answer would be the same for a name that exists, a name that
			// does not, and no name at all.
			//
			// Making it pay would be strictly worse than useless: see the
			// arithmetic on reset_response_floor. A floored refusal lets one
			// address hold threads from a pool of 10 indefinitely, which
			// leaves the per-IP limiter bounding the mail but not the cost of
			// asking. Returning immediately is what turns the cap into a real
			// bound on both.
			std::cerr << "auth: password-reset per-address rate limit reached for " << m_source_ip << "\n";
			say();
			return;
		}

		// Per USERNAME, and this one keeps the floor. Its budget is keyed on
		// the typed name and shared across every source, so a fast refusal
		// here would say "somebody has recently asked for a reset for this
		// name" — a fact about an ACCOUNT, reachable by an attacker who has
		// spent none of their own budget on it. That is the same shape of
		// leak the sign-in form's rate-limited path already pays to close
		// (see the comment on signin_failure_message). It is bounded by the
		// per-IP cap checked immediately above, which every request has now
		// paid into before it can get here.
		if(!m_reset_limiter.allow(typed, now))
		{
			// Logged with the reason, and without the name: this is an
			// unauthenticated form and a username is half a credential.
			// Shown without the reason too — a distinct "too many attempts"
			// on screen would tell a visitor they had found a real account.
			std::cerr << "auth: password-reset per-account rate limit reached from " << m_source_ip << "\n";
			respond();
			return;
		}

		// nullopt for every refusal — unknown username, no address, address
		// unverified — and deliberately indistinguishable. Nothing here tries
		// to tell them apart, and the raw token goes into the composed message
		// and nowhere else: never a log line, never the rendered page.
		try
		{
			if(const auto request = m_users.begin_password_reset(typed); request.has_value())
			{
				m_mail.send_now(
				  mail::compose_password_reset(request->address, request->raw_token, m_site_url));
			}
		}
		catch(const std::exception& e)
		{
			// Caught so that the answer stays the same one. A throw is
			// reachable only from the HIT path — a locked database in the
			// mint, a failure opening the outbox — so letting it escape would
			// make the loudest possible distinction between "this account
			// exists with a confirmed address" and everything else: an error
			// page, or a killed session, exactly where every other outcome is
			// a quiet sentence. Falling through to respond() below means a
			// failure looks like a success, which is the same thing this
			// whole handler already does for every refusal.
			//
			// e.what() is safe to log here despite the rule that the raw
			// token goes into the composed message and nowhere else: the
			// token only ever reaches the database as a BOUND PARAMETER, and
			// neither Wt::Dbo's nor SQLite's error strings carry bound
			// values — they carry the statement text. The username is kept
			// out deliberately, as above.
			std::cerr << "auth: password-reset request failed: " << e.what() << "\n";
		}

		// Outside the if, always. The response does not depend on what
		// happened, which is the entire security property of this form.
		respond();
	};

	submit->clicked().connect(request_reset);
	// Enter submits, as the sign-in form beside it does — same kind of form,
	// same habit.
	username.control->enterPressed().connect(request_reset);
}

void members_section::build_account_panel()
{
	auto* const panel = m_body->addNew<Wt::WContainerWidget>();
	panel->setStyleClass("account-panel");

	// Once, on the page the finish step of a claim set up with Google lands
	// on: what just happened, above everything else.
	if(!m_account_notice.empty())
	{
		auto* const notice = ui::add_paragraph(panel, std::exchange(m_account_notice, std::string{}), "form-success");
		notice->setId("account-notice");
		notice->setAttributeValue("role", "status");
	}

	build_header_card(panel);

	auto* const cards = panel->addNew<Wt::WContainerWidget>();
	cards->setStyleClass("account-cards");
	build_signin_card(cards);
	build_display_preferences(cards);
	build_task_preferences(cards);

	// Change password's popup: see m_password_dialog. Inside the panel, which
	// is itself new on every rebuild, so even a sign-in on this page writes
	// the <dialog> as part of a new subtree's HTML rather than creating it
	// on its own in an Ajax update. However it closes, nothing typed stays in
	// the closed <dialog>'s markup, and the next open starts empty.
	m_password_dialog = panel->addNew<ui::modal_dialog>("change-password-dialog", "Change password");
	m_password_dialog->closed().connect([this] { m_password_dialog->content()->clear(); });
}

void members_section::build_header_card(Wt::WContainerWidget* panel)
{
	auto* const card = panel->addNew<Wt::WContainerWidget>();
	card->setStyleClass("account-header");

	const auto name = auth::name_or_username(m_session.display_name, m_session.username);

	auto* const who = card->addNew<Wt::WContainerWidget>();
	who->setStyleClass("account-who");

	// For the eye only: the name is the heading beside it. A name with no
	// letter to draw gets the person icon rather than an empty circle.
	m_badge = who->addNew<Wt::WContainerWidget>();
	m_badge->setStyleClass("account-initials");
	m_badge->setAttributeValue("aria-hidden", "true");
	fill_badge(name);

	auto* const words = who->addNew<Wt::WContainerWidget>();
	words->setStyleClass("account-words");
	// Plain text, never XHTML: a display name is the one string here that a
	// person typed, and add_heading sets the format before the text.
	m_identity = ui::add_heading(words, "h2", name, "account-identity");
	// A password set, never has_password: a Google-only account has a way
	// in and no password.
	const auto stored = m_users.find_user_by_id(m_session.user_id);
	m_account_summary = ui::add_paragraph(
	  words, account_summary(m_session, stored.has_value() && stored->password_set, m_users.email_for(m_session.user_id)),
	  "account-summary");

	auto* const actions = card->addNew<Wt::WContainerWidget>();
	actions->setStyleClass("account-actions");

	// m_session.capabilities, live: signing in rebuilds in place without
	// reconstructing this widget. Capability checks, never role ones.
	// Anyone the admin opens for gets it (admin::access_of): administer_site
	// the whole admin, whose Accounts tab reaches the list too; a drafter the
	// overview and Pages; an uploader Photos, where /admin sends them.
	// Manage accounts is for a manage_users holder without administer_site,
	// so nobody gets two links to one place.
	if(admin::access_of(m_session) != admin::admin_access::none)
	{
		auto* const site =
		  actions->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::admin_path}), "Site admin");
		ui::style_as_button(site, ui::button_kind::secondary);
		site->addStyleClass("account-site-admin");
	}
	if(!auth::can(m_session.capabilities, auth::capability::administer_site) &&
	   auth::can(m_session.capabilities, auth::capability::manage_users))
	{
		auto* const manage =
		  actions->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::accounts_path}), "Manage accounts");
		ui::style_as_button(manage, ui::button_kind::secondary);
		manage->addStyleClass("account-manage");
	}

	// Apart from the links above, at the far end of the card: the two look
	// alike, and a slip from Site admin onto Sign out costs a sign-in.
	auto* const sign_out_group = card->addNew<Wt::WContainerWidget>();
	sign_out_group->setStyleClass("account-sign-out-group");
	auto* const sign_out = ui::add_button(sign_out_group, "Sign out", ui::button_kind::secondary);
	sign_out->addStyleClass("account-sign-out");
	sign_out->clicked().connect([this] {
		// The re-check first, as every press: a tab whose sign-in another
		// browser (or a password change in a sibling tab) already ended must
		// not remove the cookie, which may by now hold a newer sign-in from
		// another tab of this browser. A nullopt here means end_sign_in has
		// run: it kept the cookie, said why on /members, and retired this
		// section, so nothing below may run.
		if(!m_check())
		{
			return;
		}
		m_on_sign_out();
		auth::clear_sign_in(m_session);
		rebuild();
	});
}

void members_section::fill_badge(const std::string& name)
{
	m_badge->clear();
	if(const auto letters = ui::initials_of(name); letters.empty())
	{
		ui::add_icon(m_badge, ui::icon::person);
	}
	else
	{
		ui::add_text(m_badge, letters);
	}
}

void members_section::build_signin_card(Wt::WContainerWidget* panel)
{
	auto* const card = panel->addNew<Wt::WContainerWidget>();
	card->setHtmlTagName("section");
	card->setStyleClass("account-card signin-card");
	card->setId("signin-card");
	auto* const heading = ui::add_heading(card, "h2", "Signing in");
	heading->setId("signin-card-heading");
	// Where focus goes when a change removes the control that opened it.
	heading->setAttributeValue("tabindex", "-1");
	m_signin_heading = heading;
	card->setAttributeValue("aria-labelledby", "signin-card-heading");

	// The card's status first, so a password change's confirmation is read
	// where the button that opened the popup is.
	m_signin_status.attach(card, "signin-card-summary");
	m_signin_status.live()->setId("signin-card-status");

	// The display name, and the way to change it: the popup with JavaScript,
	// /account/name without. Without the permission, who can.
	auto* const name_row = card->addNew<Wt::WContainerWidget>();
	name_row->setStyleClass("signin-name-row");
	auto* const name_line = name_row->addNew<Wt::WContainerWidget>();
	ui::add_text(name_line, "Display name: ");
	m_signin_name = ui::add_text(
	  name_line, auth::name_or_username(m_session.display_name, m_session.username));
	m_signin_name->setId("signin-name");
	if(auth::can(m_session.capabilities, auth::capability::change_own_name))
	{
		name_row->addNew<ui::scripted_slot>(
		          [this](Wt::WContainerWidget* slot) {
			          auto* const open =
			            ui::add_button(slot, "Change name…", ui::button_kind::secondary, "change-name-open");
			          open->clicked().connect(this, &members_section::open_change_name);
		          },
		          [](Wt::WContainerWidget* slot) {
			          auto* const link = slot->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::change_name_path}));
			          ui::set_plain_text(link, "Change name…");
			          link->setId("change-name-link");
			          ui::style_as_button(link, ui::button_kind::secondary);
			          link->addStyleClass("script-needed");
		          })
		  ->setStyleClass("change-name-slot");
	}
	else
	{
		ui::add_paragraph(name_row, auth::display_name_by_coach_sentence, "field-help")->setId("change-name-coach-note");
	}

	// The ways in, one row each: Password, then Google (spec
	// 2026-12-08-google-sign-in), each with what it offers now.
	m_methods = card->addNew<Wt::WContainerWidget>();
	m_methods->setStyleClass("signin-methods");
	m_methods->setHtmlTagName("ul");
	fill_methods();

	// A Student account cannot hold an email address (students-no-email
	// spec): no panel, and, whether or not mail is configured, who to ask
	// for the way back in that an address gives everyone else.
	if(m_session.user_role == auth::role::student)
	{
		ui::add_paragraph(card, "Ask a coach if you need a new link to sign in.", "field-help signin-student-note")
		  ->setId("signin-student-note");
		return;
	}
	build_email_panel(card);
}

void members_section::open_change_password()
{
	// Opening builds an empty form and fetches nothing, so it does not re-check
	// the sign-in (the spec's goal 4); the form's own press does.
	m_signin_status.clear();
	auto* const content = m_password_dialog->content();
	content->clear();
	// One new div, so everything below it is written as HTML.
	auto* const holder = content->addNew<Wt::WContainerWidget>();
	holder->addNew<ui::change_password_form>(
	  ui::change_password_deps{.users                  = m_users,
	                           .session                = m_session,
	                           .login_ip_limiter       = m_login_ip_limiter,
	                           .login_username_limiter = m_login_username_limiter,
	                           .source_ip              = m_source_ip,
	                           .mail                   = m_mail,
	                           .check                  = m_check},
	  ui::change_password_mode::popup, [this] {
		  // The form's press is still running: close() empties the content
		  // (closed(), above), so this is the press's last act. Focus goes
		  // back to Change password…, beside the confirmation.
		  m_password_dialog->close();
		  m_signin_status.announce(ui::change_password_form::success_message);
	  });
	m_password_dialog->open();
	if(auto* const first = holder->findById("change-password-current"))
	{
		first->setFocus();
	}
}

ui::sign_in_methods_deps members_section::methods_deps()
{
	return ui::sign_in_methods_deps{.users                  = m_users,
	                                .session                = m_session,
	                                .login_ip_limiter       = m_login_ip_limiter,
	                                .login_username_limiter = m_login_username_limiter,
	                                .source_ip              = m_source_ip,
	                                .mail                   = m_mail,
	                                .check                  = m_check,
	                                .google                 = m_google,
	                                .clock                  = {}};
}

void members_section::fill_methods()
{
	if(m_methods == nullptr)
	{
		return;
	}
	m_methods->clear();
	const auto offer = ui::offer_for(m_users, m_session.user_id, m_google != nullptr);
	if(!offer)
	{
		return;
	}
	ui::add_sign_in_rows(m_methods, *offer,
	                     {.change_password = [this] { open_change_password(); },
	                      .open            = [this](ui::method_change change) { open_method(change); }});
	if(m_account_summary != nullptr)
	{
		ui::set_plain_text(m_account_summary,
		                   account_summary(m_session, offer->password_set, m_users.email_for(m_session.user_id)));
	}
}

void members_section::open_method(ui::method_change change)
{
	// ui::actor_check's call-site rule: nothing after a sign-out.
	if(!m_check())
	{
		return;
	}
	m_signin_status.clear();
	auto* const content = m_methods_dialog->content();
	content->clear();
	switch(change)
	{
	case ui::method_change::link_google:
		m_methods_dialog->set_title(std::string{ui::link_google_label});
		break;
	case ui::method_change::unlink_google:
		m_methods_dialog->set_title("Unlink Google");
		break;
	case ui::method_change::remove_password:
		m_methods_dialog->set_title("Remove password");
		break;
	}
	// One new div, so everything below it is written as HTML.
	auto* const holder = content->addNew<Wt::WContainerWidget>();
	auto* const form   = holder->addNew<ui::method_change_form>(
    methods_deps(), change, ui::method_form_mode::popup, m_confirm,
    [this](ui::proved_mark mark) {
      // The form's press is still running: leave for Google, then close
      // the popup (emptying it destroys the form) as its last act. The
      // answer comes back to this session (link_answered).
      m_link->start(std::move(mark),
                    [this](bool linked, std::string_view sentence) { link_answered(linked, sentence); });
      m_methods_dialog->close();
    },
    [this](std::string_view sentence) { method_changed(sentence); });
	m_methods_dialog->open();
	form->password_field()->setFocus();
}

void members_section::method_changed(std::string_view sentence)
{
	// The opener went with the rows: focus goes to the card's heading, and
	// the card's live region (which outlives the rows) says what happened.
	fill_methods();
	m_signin_status.announce(sentence);
	if(m_signin_heading != nullptr)
	{
		m_confirm->focus_after(m_signin_status, m_signin_heading);
		m_methods_dialog->return_focus_to(*m_signin_heading);
	}
	// Last: emptying the popup destroys the form whose press is running.
	m_methods_dialog->close();
}

void members_section::link_answered(bool linked, std::string_view sentence)
{
	// The page came back from Google: the rows follow the account, and the
	// card says what happened (a refusal in its summary, focused).
	if(!m_session.logged_in)
	{
		return;
	}
	fill_methods();
	if(linked)
	{
		m_signin_status.announce(sentence);
	}
	else
	{
		m_signin_status.report(sentence);
	}
}

void members_section::open_change_name()
{
	// Opening fills the field from this session and fetches nothing, so it
	// does not re-check the sign-in; the form's Save does.
	m_signin_status.clear();
	auto* const content = m_name_dialog->content();
	content->clear();
	// One new div, so everything below it is written as HTML.
	auto* const holder = content->addNew<Wt::WContainerWidget>();
	ui::name_form_options options{
	  .id      = "change-name",
	  .current = auth::name_or_username(m_session.display_name, m_session.username),
	  .submit  = [this](std::string typed) {
		  return m_users.set_display_name(auth::actor::user(m_session.user_id), m_session.user_id, typed);
	  },
	  .stored = [this]() -> std::optional<std::string> {
		  const auto now = m_users.find_user_by_id(m_session.user_id);
		  return now.has_value() ? std::optional{auth::name_or_username(now->display_name, now->username)}
		                         : std::nullopt;
	  },
	  .signed_in = [this] { return m_check().has_value(); },
	  .cancel    = ui::name_form_cancel::close_dialog,
	};
	auto* const form = holder->addNew<ui::name_form>(std::move(options));
	form->saved().connect([this](const std::string& stored) {
		show_name(stored);
		// The form's press is still running: close() empties the content
		// (the constructor's closed()), so this is the press's last act.
		// Focus goes back to Change name…, beside the confirmation.
		m_name_dialog->close();
		m_signin_status.announce(ui::name_changed_message);
	});
	m_name_dialog->open();
	form->field()->setFocus();
}

void members_section::show_name(const std::string& stored)
{
	// The session first: every screen built after this, and the next press's
	// re-check (which reads the row again), agree with it.
	m_session.display_name = stored;
	const auto& name       = stored.empty() ? m_session.username : stored;
	if(m_identity != nullptr)
	{
		ui::set_plain_text(m_identity, name);
	}
	if(m_badge != nullptr)
	{
		fill_badge(name);
	}
	if(m_signin_name != nullptr)
	{
		ui::set_plain_text(m_signin_name, name);
	}
}

void members_section::build_task_preferences(Wt::WContainerWidget* panel)
{
	// m_session.capabilities, not a captured snapshot: build_signin_form()
	// assigns m_session and calls rebuild() in place, without reconstructing
	// this widget, so a snapshot taken at construction would still read the
	// signed-out capabilities (0) on the very same render that just signed
	// someone in. Also a real capability check, not a role comparison: parent
	// holds the role but not use_task_board, and nothing here special-cases
	// roles by name.
	if(!auth::can(m_session.capabilities, auth::capability::use_task_board))
	{
		return;
	}

	auto* const section = panel->addNew<Wt::WContainerWidget>();
	section->setHtmlTagName("section");
	section->setStyleClass("account-card task-preferences");
	section->setId("task-preferences");
	auto* const heading = ui::add_heading(section, "h2", "Task board notifications");
	heading->setId("task-preferences-heading");
	section->setAttributeValue("aria-labelledby", "task-preferences-heading");

	m_task_status.attach(section, "task-prefs-summary");

	const auto prefs = m_tasks_store.prefs_for(m_session.user_id);

	auto* const assign_row = section->addNew<Wt::WContainerWidget>();
	assign_row->setStyleClass("task-preference-row");
	auto* const assign_box = assign_row->addWidget(std::make_unique<ui::form_checkbox>());
	assign_box->setId("task-pref-watch-on-assign");
	assign_box->setChecked(prefs.watch_on_assign);
	auto* const assign_label = assign_row->addNew<Wt::WLabel>();
	ui::set_plain_text(assign_label, "Notify me when I am assigned to a task");
	assign_label->setWordWrap(true); // Wt otherwise inlines white-space:nowrap, which overflows a 320px viewport
	assign_label->setBuddy(assign_box);

	auto* const create_row = section->addNew<Wt::WContainerWidget>();
	create_row->setStyleClass("task-preference-row");
	auto* const create_box = create_row->addWidget(std::make_unique<ui::form_checkbox>());
	create_box->setId("task-pref-watch-on-create");
	create_box->setChecked(prefs.watch_on_create);
	auto* const create_label = create_row->addNew<Wt::WLabel>();
	ui::set_plain_text(create_label, "Notify me when I create a task");
	create_label->setWordWrap(true); // Wt otherwise inlines white-space:nowrap, which overflows a 320px viewport
	create_label->setBuddy(create_box);

	// The digest control, and the two ways it can be missing. The watch
	// checkboxes above are offered in every case: they drive the in-app
	// notification list and the badge, which need no mail at all.
	//
	// Mail unconfigured site-wide -- production today, and every development
	// machine -- renders NOTHING here, exactly as build_email_panel does and
	// for the same reason: no digest can ever be delivered, and an
	// explanation would only puzzle somebody who was never offered it.
	//
	// Mail configured but this member's address unconfirmed is the other
	// case: the control IS offered, with a note saying what it still needs.
	// The preference is stored faithfully either way and starts working the
	// moment the address is confirmed -- tasks::digest_recipients resolves
	// through verified_email() and treats unverified as absent.
	//
	// A Student is the third case: they hold no address (students-no-email
	// spec), so a daily summary could never reach them and is not offered.
	//
	// m_digest_select stays null when nothing is rendered; the save handler
	// below reads that and leaves the stored time alone.
	if(m_mail.configured() && m_session.user_role != auth::role::student)
	{
		auto* const digest_row = section->addNew<Wt::WContainerWidget>();
		digest_row->setStyleClass("task-preference-row");
		// Label first here, control second -- the reverse of the two
		// checkboxes above. A select reads as a sentence the other way round.
		auto* const digest_label = digest_row->addNew<Wt::WLabel>();
		ui::set_plain_text(digest_label, "Email me a daily summary at");
		digest_label->setWordWrap(true); // Wt otherwise inlines white-space:nowrap, which overflows a 320px viewport
		m_digest_select = digest_row->addWidget(std::make_unique<Wt::WComboBox>());
		m_digest_select->setId("task-pref-digest-at");
		digest_label->setBuddy(m_digest_select);

		// Quarter-hour steps, because the mail loop wakes every
		// mail::tick_minutes (15) minutes and matches the stored value against
		// the tick: a 07:03 offered here would be a time that silently never
		// arrives. The stored value is minutes past midnight; -1 is off, and it
		// is the FIRST option, so a member who has never touched this control
		// lands on "no mail".
		//
		// m_digest_offered is the index-to-value table: WComboBox has no
		// per-option value of its own, so the position in this vector is the
		// only thing tying the text a member reads to the number saved.
		m_digest_offered = {-1};
		for(int minutes = 0; minutes < 24 * 60; minutes += 15)
		{
			m_digest_offered.push_back(minutes);
		}
		label_digest_times();
		const auto current = std::ranges::find(m_digest_offered, prefs.digest_at_minutes);
		// An unrecognised stored value falls back to "off" rather than to some
		// arbitrary nearby time: mail nobody asked for is the worse failure.
		m_digest_select->setCurrentIndex(current == m_digest_offered.end()
		                                   ? 0
		                                   : static_cast<int>(std::ranges::distance(m_digest_offered.begin(), current)));

		if(!m_users.verified_email(m_session.user_id).has_value())
		{
			// A sibling of the row rather than a child of it: the row is a
			// flex line, and a note dropped inside would sit beside the select.
			// Tied to the control by aria-describedby, never left as a
			// floating sentence near it.
			auto* const note = ui::add_block(section,
			                                 "Daily summaries need a confirmed email address. You can add "
			                                 "one under Signing in.",
			                                 "field-help");
			note->setId("task-pref-digest-note");
			m_digest_select->setAttributeValue("aria-describedby", "task-pref-digest-note");
		}
	}

	// set_prefs() writes the WHOLE row, so every field of user_prefs_entry
	// must be filled in from the screen here. A field left at its struct
	// default is not "unchanged" -- it is silently reset. One handler for the
	// scripted saves (each control's changed()) and the no-JavaScript Save.
	const auto save = [this, assign_box, create_box, stored_digest_at = prefs.digest_at_minutes] {
		// ui::actor_check's call-site rule: nothing after a sign-out.
		if(!m_check())
		{
			return;
		}
		tasks::user_prefs_entry next;
		next.watch_on_assign = assign_box->isChecked();
		next.watch_on_create = create_box->isChecked();
		// When the control was never rendered (mail unconfigured), the stored
		// value is carried through unchanged rather than defaulted: set_prefs
		// writes the whole row, so ticking a watch checkbox on a mail-less
		// site would otherwise silently clear a digest time set while mail
		// was working.
		if(m_digest_select == nullptr)
		{
			next.digest_at_minutes = stored_digest_at;
		}
		else
		{
			// `chosen < 0 ? 0 : chosen`, and bounded above too:
			// WComboBox::setFormData takes whatever stoi() makes of the
			// posted value and only corrects some out-of-range indexes, so a
			// posted "-5" survives and would otherwise end the session with
			// an internal error. Index 0 is "Don't email me", the right
			// landing spot for a nonsense value.
			const auto chosen = m_digest_select->currentIndex();
			next.digest_at_minutes =
			  chosen > 0 && chosen < static_cast<int>(m_digest_offered.size())
			    ? m_digest_offered.at(static_cast<std::size_t>(chosen))
			    : -1;
		}
		// Only the three fields this card owns: "Show read notifications"
		// belongs to the notification list, and a whole-row set_prefs would
		// write back a copy read before a toggle made in another tab.
		m_tasks_store.set_digest_prefs(m_session.user_id, next.watch_on_assign,
		                               next.watch_on_create, next.digest_at_minutes);
		m_task_status.announce("Saved.");
	};

	assign_box->changed().connect(save);
	create_box->changed().connect(save);
	if(m_digest_select != nullptr)
	{
		m_digest_select->changed().connect(save);
	}
	add_card_save(section, "task-prefs-save", "task-preferences-save", save);
}

void members_section::label_digest_times()
{
	if(m_digest_select == nullptr)
	{
		return;
	}
	// The clock alone, which needs no browser language: it is the member's
	// own choice, or the 12-hour default.
	const display::date_format format{.clock_24h = m_session.prefs.clock_24h};
	const auto                 chosen = m_digest_select->currentIndex();
	m_digest_select->clear();
	for(const auto minutes: m_digest_offered)
	{
		m_digest_select->addItem(minutes < 0 ? std::string{"Don't email me"}
		                                     : display::clock(std::chrono::minutes{minutes}, format));
	}
	if(chosen >= 0)
	{
		m_digest_select->setCurrentIndex(chosen);
	}
}

void members_section::build_display_preferences(Wt::WContainerWidget* panel)
{
	// Every signed-in member, parents included: the setting is about how this
	// person reads a date, not about anything their role lets them do.
	auto* const section = panel->addNew<Wt::WContainerWidget>();
	section->setHtmlTagName("section");
	section->setStyleClass("account-card display-preferences");
	section->setId("display-preferences");
	auto* const heading = ui::add_heading(section, "h2", "Dates and times");
	heading->setId("display-preferences-heading");
	section->setAttributeValue("aria-labelledby", "display-preferences-heading");

	m_display_status.attach(section, "prefs-summary");

	const auto& prefs = m_session.prefs;

	// Label above, control below: "Month first (November 19, 2026)" is wider
	// than a phone once a label sits beside it.
	auto* const clock_row = section->addNew<Wt::WContainerWidget>();
	clock_row->setStyleClass("display-preference-row");
	auto* const clock_label = clock_row->addNew<Wt::WLabel>();
	ui::set_plain_text(clock_label, "Clock");
	clock_label->setWordWrap(true); // Wt otherwise inlines white-space:nowrap, which overflows a 320px viewport
	auto* const clock = clock_row->addWidget(std::make_unique<Wt::WComboBox>());
	clock->setId("prefs-clock");
	clock_label->setBuddy(clock);
	clock->addItem("12-hour (5:57 pm)");
	clock->addItem("24-hour (17:57)");
	clock->setCurrentIndex(prefs.clock_24h ? 1 : 0);

	// The index-to-value table, as the digest select's is: WComboBox has no
	// per-option value of its own.
	static constexpr std::array orders{display::order_setting::browser, display::order_setting::month_first,
	                                   display::order_setting::day_first, display::order_setting::year_first};

	auto* const order_row = section->addNew<Wt::WContainerWidget>();
	order_row->setStyleClass("display-preference-row");
	auto* const order_label = order_row->addNew<Wt::WLabel>();
	ui::set_plain_text(order_label, "Date order");
	order_label->setWordWrap(true); // Wt otherwise inlines white-space:nowrap, which overflows a 320px viewport
	auto* const order = order_row->addWidget(std::make_unique<Wt::WComboBox>());
	order->setId("prefs-date-order");
	order_label->setBuddy(order);
	order->addItem("Match my browser");
	order->addItem("Month first (November 19, 2026)");
	order->addItem("Day first (19 November 2026)");
	order->addItem("Year first (2026 November 19)");
	const auto current = std::ranges::find(orders, prefs.order);
	order->setCurrentIndex(current == orders.end() ? 0 : static_cast<int>(std::ranges::distance(orders.begin(), current)));

	const auto save = [this, clock, order] {
		// ui::actor_check's call-site rule: nothing after a sign-out.
		if(!m_check())
		{
			return;
		}
		// An index outside the list -- a posted "-5" survives
		// WComboBox::setFormData, as the digest select's comment says -- reads
		// as the default rather than indexing out of range.
		const auto clock_index = clock->currentIndex();
		const auto order_index = order->currentIndex();
		const auto next        = auth::display_prefs{
		         .order     = order_index >= 0 && order_index < static_cast<int>(orders.size())
		                        ? orders.at(static_cast<std::size_t>(order_index))
		                        : display::order_setting::browser,
		         .clock_24h = clock_index == 1};

		if(!m_users.set_display_prefs(m_session.user_id, next))
		{
			m_display_status.report("Your setting could not be saved. Sign in again and retry.");
			return;
		}
		// The session holds the new choice before the application is told,
		// so the format it recomputes is this one: nothing waits for a new
		// session.
		m_session.prefs = next;
		// The controls show what was stored, a nonsense index included.
		clock->setCurrentIndex(next.clock_24h ? 1 : 0);
		const auto stored = std::ranges::find(orders, next.order);
		order->setCurrentIndex(static_cast<int>(std::ranges::distance(orders.begin(), stored)));
		// The digest's times follow the clock just chosen.
		label_digest_times();
		if(m_on_display_prefs_saved)
		{
			m_on_display_prefs_saved();
		}
		m_display_status.announce("Saved.");
	};

	clock->changed().connect(save);
	order->changed().connect(save);
	add_card_save(section, "prefs-save", "display-preferences-save", save);
}

void members_section::build_email_panel(Wt::WContainerWidget* panel)
{
	// Mail unconfigured — production today, and every development machine —
	// means no confirmation link can ever be sent, and unverified is treated
	// exactly as absent by every sender: an address collected here could
	// never be acted on. Most members of this team are minors, and storing
	// tier-2 person-identifying data the site can never use is worse than
	// not offering the feature. Nothing renders: no heading, no field, no
	// button, and no explanation either — a member who was never offered
	// the feature does not need to be told it exists.
	if(!m_mail.configured())
	{
		return;
	}

	auto* const section = panel->addNew<Wt::WContainerWidget>();
	section->setStyleClass("account-email");

	// h3, under the Signing in card's h2: the address is one of the ways
	// this account signs in again (a reset link), not a card of its own.
	ui::add_heading(section, "h3", "Email address (optional)");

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
		status->setText("No email address on this account.");
	}
	else if(state.verified)
	{
		status->setText("Your address is confirmed.");
	}
	else if(!m_email_notification_failed)
	{
		// Never implies the address is usable. Unverified is treated exactly
		// as absent by every sender, and the screen must say the same thing
		// the code does.
		status->setText("Your address is not confirmed yet. Check your inbox for the link.");
	}
	else
	{
		// Reached only when THIS instance's own last save attempt minted no
		// token to send — a genuine failure worth an operator's attention
		// (logged where it happens, in the save handler below). Mail being
		// unconfigured is no longer a reason to land here at all: this whole
		// function already returned above when m_mail.configured() was
		// false. Saying "check your inbox" here would be a lie the code
		// itself already knows is false — nothing was ever handed to m_mail.
		// Never tells them to check anything; tells them who can actually
		// help.
		status->setText("Your address is saved but not confirmed — the site could not send a "
		                "confirmation link. Ask a coach.");
	}

	const auto field =
	  add_form_field(section, "email-address", "Email address", std::make_unique<Wt::WLineEdit>(), false);
	field.control->setValueText(Wt::WString::fromUTF8(m_email_draft.value_or(state.address)));
	m_email_draft.reset();
	m_email_input = field.control;
	field.control->setAttributeValue("autocomplete", "email");

	auto* const save =
	  ui::add_button(section, "Save and send a confirmation link", ui::button_kind::primary, "email-save");
	save->clicked().connect([this, summary, field] {
		// ui::actor_check's call-site rule: nothing after a sign-out.
		if(!m_check())
		{
			return;
		}
		clear_field_error(field);
		summary->hide();

		const auto typed = field.control->valueText().toUTF8();

		// Validate BEFORE consulting the limiter — attempt_signin's own
		// pattern above, for the same reason: a mistake (or nothing typed)
		// must not cost a budget this account only gets five of an hour.
		// set_email's own rule (auth::looks_like_an_address), so this is the
		// same failure set_email would report — checked here first only to
		// keep it out of the limiter's way.
		if(!auth::looks_like_an_address(typed))
		{
			set_field_error(field, "That does not look like an email address.");
			summary->setText("Your address was not saved.");
			summary->show();
			summary->setFocus();
			return;
		}

		// This button's OWN limiter, not the two sign-in ones: those cap at
		// 10/hour and are what a sign-in attempt is judged against, so an
		// address save spending from the same budget could exhaust it on
		// nothing but typos — and the next genuine sign-in attempt would
		// then be refused with the generic "your username and password do
		// not match" message, which reads as a wrong password rather than a
		// spent limiter. A cap of 5/hour is right for triggering mail.
		const auto now = now_ms();
		if(!m_email_limiter.allow(m_session.username, now))
		{
			summary->setText("Too many attempts. Wait a while and try again.");
			summary->show();
			summary->setFocus();
			return;
		}

		const auto refused = m_users.set_email(m_session.user_id, typed, auth::actor::user(m_session.user_id));
		if(refused == auth::email_error::student_account)
		{
			// Reached only by a page drawn before a coach made this account a
			// Student, or a forged post: a Student is offered no form.
			set_field_error(field, std::string{auth::student_email_sentence});
			summary->setText(Wt::WString::fromUTF8(std::string{auth::student_email_sentence}));
			summary->show();
			summary->setFocus();
			return;
		}
		if(refused != auth::email_error::none)
		{
			set_field_error(field, "That does not look like an email address.");
			summary->setText("Your address was not saved.");
			summary->show();
			summary->setFocus();
			return;
		}

		// expected_address is the address THIS save just wrote — see
		// mint_verification_token's own header comment for the two-tab race
		// this closes: without it, a second session that changed the address
		// again between this call and the one above could make this mint
		// capture an address this call never saved.
		const auto token = m_users.mint_verification_token(m_session.user_id, auth::actor::user(m_session.user_id), typed);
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

	// A question asked of another account (signed out and back in on this
	// tab) or about another address (changed since, here or elsewhere) is
	// not this card's question.
	if(m_remove_asked.has_value() &&
	   (m_remove_asked->user_id != m_session.user_id || m_remove_asked->address != state.address))
	{
		m_remove_asked.reset();
	}
	if(state.address.empty())
	{
		return;
	}
	// With JavaScript the question is the popup, over the card, so the
	// button stays; without, it takes the button's place.
	if(!m_remove_asked.has_value() || scripted())
	{
		auto* const remove = ui::add_button(section, "Remove my email", ui::button_kind::destructive, "email-remove");
		m_email_remove_button = remove;
		remove->clicked().connect(this, &members_section::ask_email_removal);
		return;
	}
	build_email_remove_question(section, state);
}

ui::confirmation members_section::email_remove_question(const auth::email_state& state)
{
	return ui::confirmation{
	  .question = "Remove " + state.address + " from your account?",
	  .explanation =
	    state.verified ? "Password reset links and task summary emails stop. To use it again you would add it and "
	                     "confirm it by mail again."
	                   : "The confirmation link we sent will stop working.",
	  .safe_label   = "Keep it",
	  .action_label = "Remove email",
	  .action_kind  = ui::button_kind::destructive,
	  .id           = "email-remove",
	  .must_type    = std::nullopt,
	  .on_confirm   = [this](const std::string&) { confirm_email_removal(); },
	  .on_cancel    = [this] { keep_email(); },
	  .details      = {},
	};
}

void members_section::ask_email_removal()
{
	// ui::actor_check's call-site rule: nothing after a sign-out.
	if(!m_check())
	{
		return;
	}
	const auto state = m_users.email_for(m_session.user_id);
	if(state.address.empty())
	{
		// Removed in another tab since: the card says so.
		m_remove_asked.reset();
		keep_email_draft();
		rebuild();
		ui::focus_in_place({"email-address"});
		return;
	}
	m_remove_asked = remove_question{.user_id = m_session.user_id, .address = state.address};
	if(scripted() && m_email_remove_button != nullptr)
	{
		// The safe answer is the one focus lands on, so a held Enter or
		// Space presses Keep it, which closes, and so on, never confirming.
		m_confirm->ask(email_remove_question(state), *m_email_remove_button);
		return;
	}
	keep_email_draft();
	rebuild();
	// Never on Remove email: a held Enter or Space then presses Keep it,
	// which asks again, and so on, never confirming.
	ui::focus_in_place({"email-remove-safe"});
}

void members_section::build_email_remove_question(Wt::WContainerWidget* section, const auth::email_state& state)
{
	// In place of the button, the way deleting a comment asks: the question
	// takes the button's spot and the two buttons follow it, so a second
	// click where the button was lands on words, never on Remove email.
	auto* const ask = ui::add_inline_confirmation(section, email_remove_question(state));
	ask->setId("email-remove-ask");
}

void members_section::keep_email()
{
	// From the popup (its Keep it, Escape or Close) nothing on the page
	// changed, and focus goes back to Remove my email by itself.
	if(scripted())
	{
		m_remove_asked.reset();
		return;
	}
	if(!m_check())
	{
		return;
	}
	m_remove_asked.reset();
	keep_email_draft();
	rebuild();
	ui::focus_in_place({"email-remove"});
}

void members_section::confirm_email_removal()
{
	if(!m_check())
	{
		return;
	}
	const bool in_popup = scripted() && m_confirm->is_open();
	// Nothing asked (a forged post): nothing to answer. A double click on
	// the button that asks never reaches here: confirm.js drops the second
	// click on either answer (confirm_popup.hpp).
	if(!m_remove_asked.has_value())
	{
		return;
	}
	// Never an address the question did not name: changed in another tab
	// since, it asks again about the new one.
	const auto current = m_users.email_for(m_session.user_id);
	if(current.address != m_remove_asked->address)
	{
		m_remove_asked = current.address.empty() ? std::nullopt
		                                         : std::optional{remove_question{.user_id = m_session.user_id,
		                                                                         .address = current.address}};
		keep_email_draft();
		rebuild();
		if(in_popup)
		{
			if(m_remove_asked.has_value() && m_email_remove_button != nullptr)
			{
				m_confirm->ask(email_remove_question(current), *m_email_remove_button);
			}
			else if(m_email_input != nullptr)
			{
				m_confirm->return_focus_to(*m_email_input);
			}
			return;
		}
		ui::focus_in_place({current.address.empty() ? "email-address" : "email-remove-safe"});
		return;
	}
	keep_email_draft();
	m_users.remove_email(m_session.user_id, auth::actor::user(m_session.user_id));
	m_remove_asked.reset();
	rebuild();
	focus_after_removal();
	// The opener went with the rebuild: the popup's close focuses the field.
	if(in_popup && m_email_input != nullptr)
	{
		m_confirm->return_focus_to(*m_email_input);
	}
}

std::unique_ptr<Wt::WWidget> make_members_section(const section_entry&                    section,
                                                  auth::user_db&                          users,
                                                  auth::session_data&                     session,
                                                  contact::rate_limiter&                  login_ip_limiter,
                                                  contact::rate_limiter&                  login_username_limiter,
                                                  contact::rate_limiter&                  email_limiter,
                                                  contact::rate_limiter&                  reset_limiter,
                                                  std::string                             source_ip,
                                                  std::function<void(const std::string&)> on_signed_in,
                                                  std::function<void()>                   on_sign_out,
                                                  tasks::task_db&                         tasks_store,
                                                  mail::service&                          mail_service,
                                                  std::string                             site_url,
                                                  std::function<void()>                   on_display_prefs_saved,
                                                  std::string                             sign_in_notice,
                                                  std::function<void()>                   on_signed_out,
                                                  const auth::google_sign_in*             google,
                                                  std::function<auth::tab_return()>       google_return,
                                                  std::string                             account_notice)
{
	return std::make_unique<members_section>(section,
	                                         users,
	                                         session,
	                                         login_ip_limiter,
	                                         login_username_limiter,
	                                         email_limiter,
	                                         reset_limiter,
	                                         std::move(source_ip),
	                                         std::move(on_signed_in),
	                                         std::move(on_sign_out),
	                                         tasks_store,
	                                         mail_service,
	                                         std::move(site_url),
	                                         std::move(on_display_prefs_saved),
	                                         std::move(sign_in_notice),
	                                         std::move(on_signed_out),
	                                         google,
	                                         std::move(google_return),
	                                         std::move(account_notice));
}

members_section::~members_section() = default;

void members_section::finish_sign_in(auth::session_data candidate)
{
	// The browser stays the one this tab is in: authenticate and
	// sign_in_google fill identity only, and the new token row records this
	// id.
	candidate.browser_id = m_session.browser_id;
	m_session            = std::move(candidate);
	// The notice was for the sign-in that ended; a later Sign out on this
	// page must not repeat it.
	m_sign_in_notice.clear();
	// on_signed_in may move the tab to the page it was on when its last
	// sign-in ended (northtown_app's on_signed_in). That retires this
	// widget rather than destroying it; a retired section stops here, so
	// nothing off the page reads the account or sets the title. A
	// section never on the page (a unit test's) rebuilds as before.
	auto* const app         = Wt::WApplication::instance();
	const bool  was_on_page = app != nullptr && on_page(*app);
	m_on_signed_in(m_users.create_session_token(m_session));
	if(was_on_page && !on_page(*app))
	{
		return;
	}
	rebuild();
}

void members_section::google_answered(const auth::google_answer& answer)
{
	// Only the sign-in form asks Google anything; signed in (another tab of
	// this session cannot be, but a rebuild may have happened) there is no
	// form to answer in.
	if(m_session.logged_in || m_signin_summary == nullptr)
	{
		return;
	}
	auto* const summary = m_signin_summary;
	const auto  say     = [summary](std::string_view sentence) {
		ui::set_plain_text(summary, std::string{sentence});
		summary->show();
		summary->setFocus();
	};

	switch(answer.what)
	{
	case auth::google_answer::kind::cancelled:
		say(auth::google_cancelled_sentence);
		return;
	case auth::google_answer::kind::failed:
		say(auth::google_failed_sentence);
		return;
	case auth::google_answer::kind::identity:
		break;
	}

	// No password limiter is spent: Google is the one throttling guesses
	// (spec, "Rate limiting"). A refusal is logged by sign_in_google,
	// without the Google account's id or address.
	const auto found = auth::google_candidate_for(m_users, answer.identity);
	if(!found)
	{
		say(auth::google_not_linked_sentence);
		return;
	}
	const auto& candidate = found->who;

	// Handed to the finish step, which only this browser (its nonce cookie)
	// can take: it sets the sign-in cookie in its own response and opens a
	// new Wt session on the landing page. This session stays signed out.
	auto       kept    = m_google_return ? m_google_return() : auth::tab_return{};
	const auto landing = auth::landing_for(kept, candidate.user_id);
	summary->hide();
	ui::set_plain_text(summary, "");
	auto* const note = m_body->insertNew<Wt::WContainerWidget>(0);
	note->setId("signin-google-continue");
	note->setAttributeValue("role", "status");
	ui::add_paragraph(note, "Signing you in with Google…", "signin-google-continue-text");
	if(m_google_attempt)
	{
		// The finish step's own address (a resource, with the press's
		// handle), never a page link: it is not one of the app's paths.
		auto* const go =
		  note->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::Url, m_google_attempt->finish_url()});
		go->setId("signin-google-continue-link");
		ui::set_plain_text(go, "Continue");
		m_google_attempt->finish(candidate, answer.identity, found->event_baseline, landing, false, std::move(kept));
	}
}
