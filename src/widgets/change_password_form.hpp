#pragma once

#include <Wt/WContainerWidget.h>

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_guard.hpp"
#include "mail/mail_service.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/form_field.hpp"
#include "widgets/render_context.hpp"
#include "widgets/status_region.hpp"

// A signed-in member changes their own password: current, new, new again
// (the change-password spec, goals 1-2 and 6). The same form fills My
// account's popup and the /account/password page a visitor without
// JavaScript reaches instead.
//
// THE PRESS, IN THIS ORDER, so no reply depends on whether the current
// password was guessed right:
//   1. the sign-in re-check (ui::actor_check's call-site rule);
//   2. the two new fields match;
//   3. auth::check_password on the new one;
//   4. both sign-in limiters (the same budget as the sign-in form), a refusal
//      paying pay_authentication_cost;
//   5. user_db::change_password, which verifies the current password and,
//      in one transaction, stores the new one and ends every other browser's
//      sign-in while keeping this browser's (session.token_hash).
// On success the three fields are emptied, the notice mail is queued (only
// with mail configured and a confirmed address), and on_done runs LAST: in
// the popup it closes the dialog, destroying this form.
//
// Holds references to long-lived objects, never a render_context (a stack
// temporary gone before any press).
namespace ui
{
	enum class change_password_mode
	{
		// Cancel is a close request to the dialog it sits in (dialog.js).
		popup,
		// Cancel is a link back to My account.
		page,
	};

	struct change_password_deps
	{
		auth::user_db&         users;
		auth::session_data&    session;
		contact::rate_limiter& login_ip_limiter;
		contact::rate_limiter& login_username_limiter;
		std::string            source_ip;
		mail::service&         mail;
		actor_check            check;
	};

	change_password_deps change_password_deps_from(const render_context& ctx);

	// When a notice mail says a change happened: `at` in the member's own
	// Dates and times setting (a mail has no browser, so "match my browser"
	// is the default), in the team's zone, or UTC said so when it has none.
	// Change password's notice and the sign-in notices
	// (sign_in_methods.hpp) both use it.
	std::string notice_when(auth::user_db& users, long long user_id, std::chrono::sys_seconds at);

	class change_password_form: public Wt::WContainerWidget
	{
	public:
		static constexpr std::string_view success_message =
		  "Password changed. You've been signed out everywhere else; tabs in this browser stay signed in.";
		static constexpr std::string_view mismatch_message    = "The new passwords don't match.";
		static constexpr std::string_view wrong_current_message = "That isn't your current password.";
		static constexpr std::string_view rate_limited_message = "Too many attempts. Try again later.";
		static constexpr std::string_view busy_message =
		  "Your password wasn't changed. Try again in a moment.";
		static constexpr std::string_view no_password_message =
		  "This account has no password to change. Ask a coach for a new claim link.";

		change_password_form(change_password_deps deps, change_password_mode mode, std::function<void()> on_done);

		// This form's own summary and live region. The page shows its success
		// here; the popup's is announced by its host, outside the dialog.
		status_region& status() { return m_status; }

	private:
		void submit();
		void report(const form_field* field, std::string_view message);
		void queue_notice();

		change_password_deps  m_deps;
		std::function<void()> m_on_done;
		status_region         m_status;
		form_field            m_current;
		form_field            m_new;
		form_field            m_again;
	};

	// /account/password: the h1 and the form, and once it succeeds a link
	// back to My account. Only for a signed-in session (northtown_app
	// routes everyone else to the 404).
	std::unique_ptr<Wt::WContainerWidget> make_change_password_page(const render_context& ctx);
} // namespace ui
