#include "members_section.hpp"

#include <Wt/WCheckBox.h>
#include <Wt/WComboBox.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WTime.h>

#include <algorithm>
#include <array>
#include <ranges>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <thread>
#include <utility>
#include <vector>

#include "form_field.hpp"
#include "mail/reset_mail.hpp"
#include "paths.hpp"
#include "user_admin_widget.hpp"

#include "widgets/ui_text.hpp"
#include "widgets/form_checkbox.hpp"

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

	// Mirrors auth::user_db's own shallow check (looks_like_an_address in
	// user_db.cpp) exactly. Duplicated rather than exposed from user_db
	// because it is one line and this is the only caller that needs to gate
	// a limiter on it before ever reaching set_email() — which remains the
	// authority that actually decides validity.
	bool looks_like_an_address(const std::string& value)
	{
		const auto at = value.find('@');
		return at != std::string::npos && at > 0 && at + 1 < value.size();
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
                                 std::function<void()>                   on_signed_out,
                                 tasks::task_db&                         tasks_store,
                                 mail::service&                          mail_service,
                                 std::string                             site_url,
                                 attendance::attendance_db*              attendance,
                                 std::function<void()>                   on_display_prefs_saved):
  m_heading{section.heading},
  m_users{users},
  m_session{session},
  m_login_ip_limiter{login_ip_limiter},
  m_login_username_limiter{login_username_limiter},
  m_email_limiter{email_limiter},
  m_reset_limiter{reset_limiter},
  m_source_ip{std::move(source_ip)},
  m_on_signed_in{std::move(on_signed_in)},
  m_on_signed_out{std::move(on_signed_out)},
  m_tasks_store{tasks_store},
  m_mail{mail_service},
  m_site_url{std::move(site_url)},
  m_attendance{attendance},
  m_on_display_prefs_saved{std::move(on_display_prefs_saved)}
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
		build_reset_form();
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
	// Named so a password manager offers the right credential rather than
	// treating it as a new one.
	const auto password = add_password_field(form, "signin-password", "Password", "current-password", true);

	username.control->setAttributeValue("autocomplete", "username");
	// The sign-in form is the signed-out page's task. Set once at build; a
	// failed attempt does not rebuild the form, and fail() below moves focus
	// to the error summary afterwards, so this never steals it back.
	username.control->setFocus(true);

	auto* const submit = form->addNew<Wt::WPushButton>("Sign in");
	submit->setStyleClass("button button-primary");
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
	// with zero exclusions. The same regression the account panel's
	// "Sign-in methods" heading already carries a comment about.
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

	auto* const summary = add_error_summary(form, "reset-summary");

	const auto username =
	  add_form_field(form, "reset-username", "Username", std::make_unique<Wt::WLineEdit>(), true);
	username.control->setAttributeValue("autocomplete", "username");

	auto* const submit = form->addNew<Wt::WPushButton>("Email me a link");
	submit->setId("reset-request");
	submit->setStyleClass("button");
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

	auto* const who = panel->addNew<Wt::WText>();
	who->setInline(false);
	who->setStyleClass("account-identity");
	// Plain text, not XHTML: a display name is set by whoever provisioned the
	// account and is the one string here that a person typed. Format must be
	// set BEFORE text: setText() sanitises as XHTML while the format is still
	// the default, so calling it first stores a markup-containing name rewritten.
	ui::set_plain_text(who, m_session.display_name.empty() ? m_session.username : m_session.display_name);

	auto* const role_text = panel->addNew<Wt::WText>();
	role_text->setInline(false);
	role_text->setStyleClass("account-role");
	// Through set_plain_text like its sibling above. The label is a fixed
	// string from a closed enum, so there is no live bug here — this closes
	// the class rather than an instance, which is the direction the default
	// should push.
	ui::set_plain_text(role_text, auth::role_label(m_session.user_role));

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
	build_display_preferences(panel);
	build_email_panel(panel);

	if(auth::can(m_session.capabilities, auth::capability::manage_users))
	{
		panel->addWidget(make_user_admin_widget(m_users, m_session, m_site_url, m_attendance));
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
	ui::set_plain_text(heading, "Task board notifications");
	// h2, a sibling of "Sign-in methods" above: the members_gate section's
	// own heading is always empty (see that heading's comment), so nothing
	// renders an h2 above either one.
	heading->setHtmlTagName("h2");

	auto* const live = add_live_region(section);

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
	// Mail unconfigured site-wide — production today, and every development
	// machine — renders NOTHING here, exactly as build_email_panel does below
	// and for the same reason: no digest can ever be delivered, there is
	// nothing this member can do about that, and an explanation would only
	// puzzle somebody who was never offered the feature.
	//
	// Mail configured but this member's address unconfirmed is the other
	// case, and it gets the opposite treatment: the control IS offered, with
	// a note saying what it still needs. That is something they can act on,
	// and the panel that lets them act on it is the next one on this same
	// page. The preference is stored faithfully either way and starts
	// working the moment the address is confirmed — no digest goes out to an
	// unproved address in the meantime, because tasks::digest_recipients
	// resolves through verified_email() and treats unverified as absent.
	//
	// digest_select stays null when nothing is rendered; the save handler
	// below reads that and leaves the stored time alone.
	Wt::WComboBox*   digest_select = nullptr;
	std::vector<int> offered{-1};
	if(m_mail.configured())
	{
		auto* const digest_row = section->addNew<Wt::WContainerWidget>();
		digest_row->setStyleClass("task-preference-row");
		// Label first here, control second — the reverse of the two checkboxes
		// above, which read "[x] Notify me when...". A select reads as a
		// sentence the other way round, and setBuddy() emits <label for=...>
		// either way, which is what the accessibility gate on /members judges.
		auto* const digest_label = digest_row->addNew<Wt::WLabel>();
		ui::set_plain_text(digest_label, "Email me a daily summary at");
		digest_label->setWordWrap(true); // Wt otherwise inlines white-space:nowrap, which overflows a 320px viewport
		digest_select = digest_row->addWidget(std::make_unique<Wt::WComboBox>());
		digest_select->setId("task-pref-digest-at");
		digest_label->setBuddy(digest_select);

		// Quarter-hour steps, because the mail loop wakes every
		// mail::tick_minutes (15) minutes and matches the stored value against
		// the tick: a 07:03 offered here would be a time that silently never
		// arrives. The stored value is minutes past midnight; -1 is off, and it
		// is the FIRST option, so a member who has never touched this control —
		// and prefs_for()'s default for everyone — lands on "no mail".
		//
		// offered[] is the index-to-value table: WComboBox has no per-option
		// value of its own, so the position in this vector is the only thing
		// tying the text a member reads to the number that gets saved.
		digest_select->addItem("Don't email me");
		for(int minutes = 0; minutes < 24 * 60; minutes += 15)
		{
			const Wt::WTime at{minutes / 60, minutes % 60};
			digest_select->addItem(at.toString("HH:mm").toUTF8());
			offered.push_back(minutes);
		}
		const auto current = std::ranges::find(offered, prefs.digest_at_minutes);
		// An unrecognised stored value falls back to "off" rather than to some
		// arbitrary nearby time: mail nobody asked for is the worse failure.
		digest_select->setCurrentIndex(
		  current == offered.end() ? 0 : static_cast<int>(std::ranges::distance(offered.begin(), current)));

		if(!m_users.verified_email(m_session.user_id).has_value())
		{
			// A sibling of the row rather than a child of it:
			// .task-preference-row is a flex line, and a note dropped inside
			// would sit beside the select instead of under it.
			//
			// Tied to the control by aria-describedby, never left as a
			// floating sentence near it: prose that merely happens to be
			// adjacent names nothing. A <div> (setInline(false)), not a
			// heading: the panel's h2 is the only heading this section may
			// contribute, and inserting another would skip a level.
			//
			// The evidence for that markup is tests/test_members_section.cpp,
			// NOT the axe run. The standing e2e gate cannot see this control:
			// it is gated on m_mail.configured() above, and
			// e2e/playwright.config.ts starts the server with no
			// NORTHTOWN_SMTP_HOST — the same blind spot the reset form has.
			// To put it in front of axe, run the suite with a non-empty
			// NORTHTOWN_SMTP_HOST; see docs/known-issues.md.
			auto* const note = section->addNew<Wt::WText>();
			note->setId("task-pref-digest-note");
			note->setInline(false);
			note->setStyleClass("field-help");
			note->setTextFormat(Wt::TextFormat::Plain);
			// Says what is missing and where the fix is, without implying an
			// address is required — most members of this team are minors and
			// most will never set one, which is the same line
			// build_email_panel's own explanation walks.
			note->setText("Daily summaries need a confirmed email address. You can add one below.");
			digest_select->setAttributeValue("aria-describedby", "task-pref-digest-note");
		}
	}

	auto* const save = section->addNew<Wt::WPushButton>("Save");
	save->setStyleClass("button task-preferences-save");
	// set_prefs() writes the WHOLE row, so every field of user_prefs_entry
	// must be filled in from the screen here. A field left at its struct
	// default is not "unchanged" — it is silently reset. Before this
	// control existed the handler set only the two checkboxes, which would
	// have turned a member's chosen digest back off on their next save.
	// offered is captured BY VALUE: it is a local vector, gone by the time
	// this runs.
	save->clicked().connect([this, assign_box, create_box, digest_select, offered, live,
	                         stored_digest_at = prefs.digest_at_minutes] {
		tasks::user_prefs_entry next;
		next.watch_on_assign = assign_box->isChecked();
		next.watch_on_create = create_box->isChecked();
		// `index < 0 ? 0 : index` is the same guard user_admin_widget.cpp
		// applies at both its own combo boxes, for the same reason.
		// WComboBox::setFormData takes whatever stoi() makes of the posted
		// value and only corrects an index ABOVE count() - 1, or one that is
		// exactly -1 — so a posted "-5" survives, casts to a huge size_t, and
		// .at() throws out of this click handler, ending the member's session
		// with an internal error. Index 0 is "Don't email me", which is the
		// right landing spot for a nonsense value: mail nobody asked for is
		// the worse failure, exactly as the setCurrentIndex fallback above says.
		//
		// And when the control was never rendered at all (mail unconfigured),
		// the stored value is carried through unchanged rather than defaulted:
		// set_prefs writes the whole row, so a member on a mail-less site
		// ticking a watch checkbox would otherwise silently clear a digest
		// time they set while mail was working — and it would come back
		// wrong, as "off", the moment an operator configured SMTP.
		if(digest_select == nullptr)
		{
			next.digest_at_minutes = stored_digest_at;
		}
		else
		{
			const auto chosen      = digest_select->currentIndex();
			next.digest_at_minutes = offered.at(static_cast<std::size_t>(chosen < 0 ? 0 : chosen));
		}
		m_tasks_store.set_prefs(m_session.user_id, next);
		live->setText("Preferences saved.");
	});
}

void members_section::build_display_preferences(Wt::WContainerWidget* panel)
{
	// Every signed-in member, parents included: the setting is about how this
	// person reads a date, not about anything their role lets them do.
	auto* const section = panel->addNew<Wt::WContainerWidget>();
	section->setStyleClass("display-preferences");
	section->setId("display-preferences");

	// h2, a sibling of "Task board notifications": see that heading's comment.
	ui::add_heading(section, "h2", "Dates and times");

	m_display_status.attach(section, "prefs-summary");

	const auto& prefs = m_session.prefs;

	// Label first, control second, as the digest row above reads.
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

	// The index-to-value table, as the digest select's offered[] is:
	// WComboBox has no per-option value of its own.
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

	auto* const save = section->addNew<Wt::WPushButton>("Save");
	save->setId("prefs-save");
	save->setStyleClass("button display-preferences-save");
	save->clicked().connect([this, clock, order] {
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
		if(m_on_display_prefs_saved)
		{
			m_on_display_prefs_saved();
		}
		m_display_status.announce("Saved.");
	});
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

	auto* const heading = section->addNew<Wt::WText>();
	heading->setInline(false);
	ui::set_plain_text(heading, "Email address (optional)");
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
	field.control->setValueText(Wt::WString::fromUTF8(state.address));
	field.control->setAttributeValue("autocomplete", "email");

	auto* const save = section->addNew<Wt::WPushButton>("Save and send a confirmation link");
	save->setId("email-save");
	save->setStyleClass("button button-primary");
	save->clicked().connect([this, summary, field] {
		clear_field_error(field);
		summary->hide();

		const auto typed = field.control->valueText().toUTF8();

		// Validate BEFORE consulting the limiter — attempt_signin's own
		// pattern above, for the same reason: a mistake (or nothing typed)
		// must not cost a budget this account only gets five of an hour.
		// Mirrors user_db::set_email's own shallow check exactly (see
		// looks_like_an_address above), so this is the same failure
		// set_email would report — checked here first only to keep it out
		// of the limiter's way.
		if(!looks_like_an_address(typed))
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

		if(m_users.set_email(m_session.user_id, typed, m_session.user_id) != auth::email_error::none)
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
		const auto token = m_users.mint_verification_token(m_session.user_id, m_session.user_id, typed);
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
                                                  contact::rate_limiter&                  email_limiter,
                                                  contact::rate_limiter&                  reset_limiter,
                                                  std::string                             source_ip,
                                                  std::function<void(const std::string&)> on_signed_in,
                                                  std::function<void()>                   on_signed_out,
                                                  tasks::task_db&                         tasks_store,
                                                  mail::service&                          mail_service,
                                                  std::string                             site_url,
                                                  attendance::attendance_db*              attendance,
                                                  std::function<void()>                   on_display_prefs_saved)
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
	                                         std::move(on_signed_out),
	                                         tasks_store,
	                                         mail_service,
	                                         std::move(site_url),
	                                         attendance,
	                                         std::move(on_display_prefs_saved));
}
