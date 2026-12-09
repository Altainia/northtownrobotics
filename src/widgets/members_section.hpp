#pragma once

#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WJavaScript.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "auth/google_sign_in.hpp"
#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_guard.hpp"
#include "content/page.hpp"
#include "mail/mail_service.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/sign_in_methods.hpp"
#include "widgets/status_region.hpp"

// The /members gate. Renders the sign-in form when signed out, and "My
// account" when signed in: a header card (initials, name, who they are, Sign
// out, "Site admin" for administer_site, or "Manage accounts" for a
// manage_users holder without it), then three cards -- Signing
// in, Dates and times, Task board notifications. The account list itself is
// /admin/accounts.
//
// With JavaScript a select or checkbox saves the moment it changes and says
// "Saved."; without it each card has its own Save (ui::scripted_slot decides
// which, on the Ajax upgrade). The email controls keep their own buttons.
//
// Dependencies are taken individually rather than as a render_context: that
// struct is a stack temporary owned by the page controller and is gone by the
// time any click handler here runs. The references below outlive the widget;
// source_ip and the callbacks are copied.
class members_section: public Wt::WContainerWidget
{
public:
	// site_url carries no default: a defaulted host fails silently as a
	// wrong-host verification link rather than as a compile error, and
	// every call site — production and test alike — has a real value to
	// hand it.
	members_section(const section_entry&                      section,
	                auth::user_db&                            users,
	                auth::session_data&                       session,
	                contact::rate_limiter&                    login_ip_limiter,
	                contact::rate_limiter&                    login_username_limiter,
	                contact::rate_limiter&                    email_limiter,
	                contact::rate_limiter&                    reset_limiter,
	                std::string                               source_ip,
	                std::function<void(const std::string&)>   on_signed_in,
	                std::function<void()>                     on_sign_out,
	                tasks::task_db&                           tasks_store,
	                mail::service&                            mail_service,
	                std::string                               site_url,
	                std::function<void()>                     on_display_prefs_saved = {},
	                std::string                               sign_in_notice = {},
	                std::function<void()>                     on_signed_out = {},
	                const auth::google_sign_in*               google        = nullptr,
	                std::function<auth::tab_return()>         google_return = {},
	                std::string                               account_notice = {});
	~members_section() override;

	// The page's own <h1> (content_page's), which reads "My account" while
	// signed in and `signed_out_title` -- the CMS title -- otherwise, and
	// follows a sign-in or sign-out on this page without a reload. Also sets
	// the document title to match. Unbound (every unit test that does not
	// ask), nothing outside this widget changes.
	void bind_page_heading(Wt::WText* heading, std::string signed_out_title);

	// What the browser emits, a moment after a removal's update lands, to
	// have "Email removed." announced into the card's rebuilt status region.
	Wt::JSignal<>& email_removed_signal_for_test() { return m_email_removed; }

	// What a press of Sign in with Google came to (auth::google_attempt),
	// in the Wt session that pressed: an account linked to the Google
	// account is handed to the finish step, which only this browser can
	// take, and the form says "Signing you in"; a cancel, a failure or an
	// unlinked account is said in the sign-in form's summary. This session is
	// never signed in here. Public so tests can answer for Google.
	void google_answered(const auth::google_answer& answer);

	// The Link Google press in flight, for tests that answer for Google.
	ui::google_link_runner& link_runner_for_test() { return *m_link; }

	// The heading's text for this session: "My account" signed in.
	static constexpr const char* signed_in_title = "My account";

private:
	// Tears down and rebuilds the body, so signing in or out swaps the whole
	// panel without a page load — and renders identically on a fresh request.
	void rebuild();
	void build_signin_form();
	// A sign-in succeeded, by password or by Google: this tab becomes the
	// account's, the application is told (on_signed_in), and the panel is
	// rebuilt unless that moved the tab elsewhere.
	void finish_sign_in(auth::session_data candidate);
	// The "Forgot your password?" form, shown to a signed-out visitor beneath
	// the sign-in form — and only when mail is configured, because a control
	// that cannot work is worse than no control.
	void build_reset_form();
	void build_account_panel();
	// The header card: initials, name, "username · Role · password set ·
	// address", Site admin or Manage accounts, Sign out.
	void build_header_card(Wt::WContainerWidget* panel);
	// "Signing in": the display name and Change name…, whether a password
	// is set, Change password…, then the email controls.
	void build_signin_card(Wt::WContainerWidget* panel);
	// "Remove my email"'s question, Keep it and Remove email: asked in
	// m_confirm with JavaScript, and without it drawn in the button's place
	// in the email card (build_email_remove_question), with the same ids.
	ui::confirmation email_remove_question(const auth::email_state& state);
	void build_email_remove_question(Wt::WContainerWidget* section, const auth::email_state& state);
	// Remove my email pressed: asks (the popup, or in place after a rebuild).
	void ask_email_removal();
	// The question's Remove email; its Keep it.
	void confirm_email_removal();
	void keep_email();

	// Before a rebuild the removal question causes: what the Email address
	// field holds, if it is not the saved address, to be put back after it.
	void keep_email_draft();

	// After a removal's rebuild: "Email removed." where it will be spoken, and
	// the focus on the Email address field.
	void focus_after_removal();

	// Refills m_password_dialog with a change_password_form and opens it.
	void open_change_password();
	// The Signing in card's Password and Google rows (ui::add_sign_in_rows),
	// from the account as stored now; refilled in place after a change so
	// the card's status region, and what it is saying, stay.
	void fill_methods();
	// Link Google account, Unlink Google… or Remove password…: refills
	// m_methods_dialog with that change's ui::method_change_form and opens it.
	void open_method(ui::method_change change);
	// After an unlink or a removal confirmed in the popup: the rows and the
	// header's summary follow, the card says so, and the popup closes (the
	// form's last act).
	void method_changed(std::string_view sentence);
	// What Google's answer to Link Google account came to (m_link).
	void link_answered(bool linked, std::string_view sentence);
	ui::sign_in_methods_deps methods_deps();
	// Refills m_name_dialog with a ui::name_form and opens it.
	void open_change_name();
	// After a name change: the session's display name, the header card's name
	// and badge, and the Signing in card's name, all at once.
	void show_name(const std::string& stored);
	// The header card's badge: the name's initials, or the person icon.
	void fill_badge(const std::string& name);
	void update_page_heading();
	// Whether this widget is still in the application's page, rather than
	// retired by a navigation that ran inside one of its own handlers. The
	// document title is the application's, so a retired widget must not set
	// it over the page that replaced it.
	bool on_page(const Wt::WApplication& app) const;
	// The digest select's times, in the clock the member chose: relabelled
	// after a Dates and times save, so the two cards never disagree.
	void label_digest_times();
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
	// "Dates and times": the clock and the date order, for every signed-in
	// member. Saving updates m_session.prefs at once and tells the
	// application through m_on_display_prefs_saved.
	void build_display_preferences(Wt::WContainerWidget* panel);

	std::string                             m_heading;
	auth::user_db&                          m_users;
	auth::session_data&                     m_session;
	contact::rate_limiter&                  m_login_ip_limiter;
	contact::rate_limiter&                  m_login_username_limiter;
	// The email panel's own budget, separate from the two sign-in limiters
	// above: an address save used to spend m_login_username_limiter, so ten
	// typo'd saves in an hour left the member's next SIGN-IN refused with the
	// generic "your username and password do not match" message — indistin-
	// guishable, from the screen, from an actually wrong password. A cap of
	// 5/hour, keyed by username the same way sign-in's per-username limiter
	// is, since this button also sends mail to an address someone typed.
	contact::rate_limiter&                  m_email_limiter;
	// The forgot-password form's own budget, separate again from
	// m_email_limiter. Sharing one instance made the two forms spend each
	// other's slots, and the two are keyed on different things: this one on
	// a username an UNAUTHENTICATED stranger typed, m_email_limiter on the
	// username of whoever is signed in. Five submissions naming "ada" cost
	// an attacker five slots of their own 100/hour per-IP budget and left
	// ada's own address panel answering "Too many attempts" for the rest of
	// the hour -- repeatable hourly, and aimed at a named individual, which
	// is to say a cheap way to stop that member ever confirming an address
	// and so ever gaining self-service reset at all. Same 5/hour cap: the
	// reasoning for the number is unchanged, it is the budget that must not
	// be shared.
	contact::rate_limiter&                  m_reset_limiter;
	std::string                             m_source_ip;
	std::function<void(const std::string&)> m_on_signed_in;
	std::function<void()>                   m_on_sign_out;
	tasks::task_db&                         m_tasks_store;
	// Taken and stored by reference, exactly as m_tasks_store is — never a
	// captured render_context, per this class's own header comment.
	mail::service&                          m_mail;
	std::string                             m_site_url;
	// True only while this widget instance's own most recent save attempt
	// minted an address but could not hand a link to m_mail (mint_verification_token
	// returned no value — a real failure, logged when it happens). Read
	// alongside m_mail.configured() in build_email_panel: a fresh instance
	// defaults to false, so an address saved in an earlier session still
	// reads as "check your inbox" whenever mail is actually configured: only
	// THIS instance's own failed attempt, or mail being unconfigured at all,
	// downgrades the message to "ask a coach".
	bool                                     m_email_notification_failed{false};
	// "Remove my email"'s open question: when it was asked, and of which
	// account and which address. Empty while nothing is asked (with
	// JavaScript the button stays under the popup while it is). It is
	// shown only to that account about that address, so a Sign out and
	// another member's sign-in on the tab, or an address changed since, drop
	// it. A double click on the button never confirms: confirm.js drops
	// the second click on either answer, and the popup's safe button has
	// the focus, so a held key presses Keep it.
	struct remove_question
	{
		long long   user_id{0};
		std::string address;
	};
	std::optional<remove_question>             m_remove_asked;
	// The Email address field, while the card that holds it exists, and what
	// was typed into it but not saved, carried across a rebuild the removal
	// question's buttons cause (keep_email_draft).
	Wt::WFormWidget*                           m_email_input{nullptr};
	std::optional<std::string>                 m_email_draft;
	Wt::JSignal<>                              m_email_removed{this, "emailRemoved"};
	// Called after a Dates and times save, once m_session.prefs holds the new
	// choice: the application recomputes its date_format from it and redraws
	// the bell. Empty in most tests.
	std::function<void()>                   m_on_display_prefs_saved;
	// Shown above the sign-in form while non-empty (render_context's
	// sign_in_notice). Cleared here once a sign-in succeeds.
	std::string                             m_sign_in_notice;
	// The sign-in re-check every card save runs first (ui::actor_check's
	// call-site rule), built from m_users, m_session and render_context's
	// on_signed_out. Sign in, Email me a link and Sign out do not run it:
	// a signed-out visitor has no sign-in to check.
	ui::actor_check                         m_check;
	// Signing in with Google (render_context::google); null while Google is
	// off, and then nothing about Google renders. The attempt exists from
	// a press of Sign in with Google until the next press or this widget's
	// end: Wt keeps this session suspended while the person is at Google,
	// and the attempt answers in it (google_answered).
	const auth::google_sign_in*             m_google{nullptr};
	std::unique_ptr<auth::google_attempt>   m_google_attempt;
	// The tab's return page for a Google press (render_context::google_return);
	// empty in most tests, which land on /members.
	std::function<auth::tab_return()>       m_google_return;
	// Said at the top of My account once (render_context::account_notice).
	std::string                             m_account_notice;
	// The sign-in form's error summary, where Google's refusal is said;
	// null while signed in. Reset by every rebuild, which destroys it.
	Wt::WText*                              m_signin_summary{nullptr};
	// The Signing in card's own status: a password change announces here,
	// outside the popup, so the confirmation survives the popup closing.
	status_region                           m_signin_status;
	status_region                           m_display_status;
	status_region                           m_task_status;
	Wt::WContainerWidget*                   m_body{nullptr};
	// The screen's one popup, Change password, signed in only. Built with
	// the account panel (see build_account_panel for why that is safe in an
	// Ajax update) and reset by every rebuild, which destroys it.
	ui::modal_dialog*                       m_password_dialog{nullptr};
	// Change name's popup, built in the constructor and outside m_body, as
	// m_confirm is, so no rebuild ever creates a <dialog> in an Ajax update.
	// Emptied on every close, and closed by a rebuild.
	ui::modal_dialog*                       m_name_dialog{nullptr};
	// The ways-in popup (Link Google account, Unlink Google…, Remove
	// password…), built in the constructor and outside m_body like
	// m_name_dialog. Emptied on every close, and closed by a rebuild.
	ui::modal_dialog*                       m_methods_dialog{nullptr};
	// Linking with Google: holds the proved password while the person is at
	// Google, and answers in this session. Outside m_body, so its answer may
	// rebuild the card.
	std::unique_ptr<ui::google_link_runner> m_link;
	// The card's list of ways in, its heading and the header card's summary
	// line, refilled after a change. Reset by every rebuild.
	Wt::WContainerWidget*                   m_methods{nullptr};
	Wt::WText*                              m_signin_heading{nullptr};
	Wt::WText*                              m_account_summary{nullptr};
	// What a saved name rewrites in place, so the opener keeps its focus: the
	// header card's heading and badge and the Signing in card's name. Reset
	// by every rebuild, which destroys them.
	Wt::WText*                              m_identity{nullptr};
	Wt::WContainerWidget*                   m_badge{nullptr};
	Wt::WText*                              m_signin_name{nullptr};
	// My account's confirmation popup (Remove my email), built with the
	// section and outside m_body, so a rebuild never destroys it: the
	// removal rebuilds the card from inside the popup's own action.
	ui::confirm_popup*                      m_confirm{nullptr};
	// The card's Remove my email, the popup's opener; null while the card
	// has none. Reset by every rebuild, which destroys it.
	Wt::WWidget*                            m_email_remove_button{nullptr};
	// content_page's <h1>, when bound; see bind_page_heading.
	Wt::WText*                              m_page_heading{nullptr};
	std::string                             m_signed_out_title;
	// The digest select and its index-to-minutes table, null when it is not
	// rendered. Reset by every rebuild, which destroys the select.
	Wt::WComboBox*                          m_digest_select{nullptr};
	std::vector<int>                        m_digest_offered;
};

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
                                                  std::function<void()>                   on_display_prefs_saved = {},
                                                  std::string                             sign_in_notice = {},
                                                  std::function<void()>                   on_signed_out = {},
                                                  const auth::google_sign_in*             google        = nullptr,
                                                  std::function<auth::tab_return()>       google_return = {},
                                                  std::string                             account_notice = {});
