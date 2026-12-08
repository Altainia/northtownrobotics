#pragma once

#include <Wt/WContainerWidget.h>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "auth/google_sign_in.hpp"
#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_guard.hpp"
#include "mail/mail_service.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/form_field.hpp"
#include "widgets/render_context.hpp"
#include "widgets/status_region.hpp"

namespace Wt
{
	class WPushButton;
} // namespace Wt

// My account's ways in (spec 2026-12-08-google-sign-in, revised): the Signing
// in card's Password and Google rows, and the three changes they offer, each
// proved by the current password (Google is never a proof):
//
//   Link Google account  the password, then Google's own sign-in; links only
//                        the Google account that answers this press.
//   Unlink Google…       the password, then "are you sure?"; ends every other
//                        browser's sign-in.
//   Remove password…     the same, offered only while Google is on.
//
// A Google-only account has no Change password and no "Set a password": it
// gains one through "Forgot your password?" or a coach's claim link, and the
// card says so. With Google off (render_context::google null) no Google
// control renders anywhere; a stored link still shows, as "Google (off)".
//
// With JavaScript each change is a popup on My account (members_section owns
// it and the confirm_popup stacked over it); without, a page of its own:
// /account/google/link, /account/google/unlink and /account/password/remove
// (northtown_app::try_account_path, the 404 signed out). The question is asked
// in the confirm_popup with JavaScript and in place without (the same ids),
// "Keep it" first and focused, and a press of the action within a second of
// the question is ignored (the question stays).
//
// Every press runs the sign-in re-check first (ui::actor_check's call-site
// rule: nothing after a sign-out). Holds references to long-lived objects,
// never a render_context.
namespace ui
{
	inline constexpr std::string_view link_google_label      = "Link Google account";
	inline constexpr std::string_view unlink_google_label    = "Unlink Google…";
	inline constexpr std::string_view remove_password_label  = "Remove password…";
	inline constexpr std::string_view google_off_label       = "Google (off)";
	inline constexpr std::string_view add_password_note =
	  "To add a password, use 'Forgot your password?' on the sign-in page, or ask a coach for a new link.";
	inline constexpr std::string_view google_linked_message = "Google account linked.";
	inline constexpr std::string_view google_unlinked_message =
	  "Google unlinked. You've been signed out everywhere else; tabs in this browser stay signed in.";
	inline constexpr std::string_view password_removed_message =
	  "Password removed. You've been signed out everywhere else; tabs in this browser stay signed in.";
	inline constexpr std::string_view method_wrong_password_message = "That isn't your current password.";
	inline constexpr std::string_view method_rate_limited_message  = "Too many attempts. Try again later.";
	inline constexpr std::string_view method_unavailable_message =
	  "That isn't available for this account now. Nothing was changed.";

	// "Linked to alex@school.org".
	std::string linked_to(const std::string& google_email);

	// What the Signing in card shows and offers, from the account as stored
	// now and whether Google is on.
	struct sign_in_offer
	{
		bool        google_on{false};
		bool        password_set{false};
		bool        google_linked{false};
		std::string google_email;

		bool change_password() const { return password_set; }
		// Linking needs the password to prove it.
		bool link_google() const { return google_on && password_set && !google_linked; }
		// Each removal leaves the other way in, and is offered only while
		// that way can be used.
		bool unlink_google() const { return google_on && password_set && google_linked; }
		bool remove_password() const { return google_on && password_set && google_linked; }
		// The Google row: on, or a stored link to show while it is off.
		bool google_row() const { return google_on || google_linked; }
		// The line saying how to add a password.
		bool google_only() const { return !password_set && google_linked; }
	};

	sign_in_offer offer_of(const auth::user_entry& user, bool google_on);
	// The account as stored now; nullopt when it is gone.
	std::optional<sign_in_offer> offer_for(auth::user_db& users, long long user_id, bool google_on);

	enum class method_change
	{
		link_google,
		unlink_google,
		remove_password,
	};

	// The no-JavaScript page of each change.
	std::string_view path_of(method_change change);
	// Whether `offer` offers it.
	bool offers(const sign_in_offer& offer, method_change change);

	struct sign_in_methods_deps
	{
		auth::user_db&              users;
		auth::session_data&         session;
		contact::rate_limiter&      login_ip_limiter;
		contact::rate_limiter&      login_username_limiter;
		std::string                 source_ip;
		mail::service&              mail;
		actor_check                 check;
		const auth::google_sign_in* google{nullptr};
		// The one-second guard's clock; steady_clock when empty (tests fix it).
		std::function<std::chrono::steady_clock::time_point()> clock{};
	};

	sign_in_methods_deps sign_in_methods_deps_from(const render_context& ctx);

	// The rows of the Signing in card's list (`list` is its <ul>): Password,
	// then Google. Each control is a button with JavaScript (calling `open`)
	// and a link to its page without.
	struct sign_in_row_actions
	{
		std::function<void()>              change_password;
		std::function<void(method_change)> open;
	};
	void add_sign_in_rows(Wt::WContainerWidget* list, const sign_in_offer& offer, const sign_in_row_actions& actions);

	// Linking: holds the proved password while the person is at Google, and
	// links the account Google answers for this press (auth::google_attempt,
	// which answers only in the session that pressed). Owned by something that
	// outlives the redirect (members_section, the link page), never by a popup's
	// content.
	class google_link_runner
	{
	public:
		// What came of it: linked, or the sentence saying why not. Not called
		// when the sign-in ended meanwhile (the re-check has moved the tab).
		using done_fn = std::function<void(bool linked, std::string_view sentence)>;

		explicit google_link_runner(sign_in_methods_deps deps);
		~google_link_runner();
		google_link_runner(const google_link_runner&)            = delete;
		google_link_runner& operator=(const google_link_runner&) = delete;

		// Leaves for Google (a full-page redirect); `password` was proved by
		// the caller and is checked again by link_google.
		void start(std::string password, done_fn done);

		// Google's answer for this press. Public so tests can answer for Google.
		void answered(const auth::google_answer& answer);

		// Tests: hold the password and the callback without leaving for Google.
		void start_for_test(std::string password, done_fn done);

	private:
		sign_in_methods_deps                  m_deps;
		std::unique_ptr<auth::google_attempt> m_attempt;
		std::optional<std::string>            m_password;
		done_fn                               m_done;
	};

	enum class method_form_mode
	{
		// In My account's popup: Cancel is a close request, and the question
		// is asked in `popup`, stacked over it.
		popup,
		// On its own page: Cancel links back to My account, and the question
		// is drawn in place.
		page,
	};

	// One change's proof and question: "Current password", then Continue
	// (Continue to Google for a link). A wrong password, or the sign-in
	// limiters, refuse on the field; the right one hands a link to
	// `to_google` (the form's last act), or asks "are you sure?" for the
	// others and, confirmed, makes the change and hands its sentence to
	// `on_done` (the form's last act: the popup closes, destroying it).
	class method_change_form: public Wt::WContainerWidget
	{
	public:
		method_change_form(sign_in_methods_deps                    deps,
		                   method_change                           change,
		                   method_form_mode                        mode,
		                   confirm_popup*                          popup,
		                   std::function<void(std::string)>        to_google,
		                   std::function<void(std::string_view)>   on_done);

		status_region& status() { return m_status; }
		Wt::WFormWidget* password_field() const { return m_current.control; }

		// Continue; the question's action and its Keep it. Public so tests
		// can press them in either mode.
		void submit();
		void confirm();
		void keep();

	private:
		confirmation question();
		void         ask();
		void         report(bool on_field, std::string_view message);
		void         back_to_password();
		std::chrono::steady_clock::time_point now() const;

		sign_in_methods_deps                  m_deps;
		method_change                         m_change;
		method_form_mode                      m_mode;
		confirm_popup*                        m_popup{nullptr};
		std::function<void(std::string)>      m_to_google;
		std::function<void(std::string_view)> m_on_done;
		status_region                         m_status;
		form_field                            m_current;
		Wt::WContainerWidget*                 m_actions{nullptr};
		Wt::WPushButton*                      m_continue{nullptr};
		Wt::WContainerWidget*                 m_inline{nullptr};
		// The password Continue proved, until the question is answered.
		std::optional<std::string>            m_proved;
		std::chrono::steady_clock::time_point m_asked_at{};
	};

	// The page of one change, for /account/google/link, /account/google/unlink
	// and /account/password/remove: the h1, the form, and once it is done the
	// sentence and a link back to My account. When the account's state no
	// longer offers it (changed in another tab), says so and links back.
	class method_change_page: public Wt::WContainerWidget
	{
	public:
		method_change_page(sign_in_methods_deps deps, method_change change);
		~method_change_page() override;

		method_change_form* form() const { return m_form; }
		google_link_runner& runner() { return m_runner; }

	private:
		void done(std::string_view sentence);

		google_link_runner    m_runner;
		method_change_form*   m_form{nullptr};
		Wt::WContainerWidget* m_after{nullptr};
	};

	std::unique_ptr<Wt::WContainerWidget> make_method_change_page(const render_context& ctx, method_change change);

	// The sign-in notice mail (user_db::set_sign_in_notice_writer): queued in
	// the change's own transaction, its time in the member's own Dates and
	// times setting (ui::notice_when). Install only when mail is configured;
	// the widget wakes the sender (mail::service::wake) once the change has
	// committed.
	void install_sign_in_notices(auth::user_db& users);
} // namespace ui
