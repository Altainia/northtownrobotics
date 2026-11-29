#include "change_password_form.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <chrono>
#include <iostream>
#include <utility>

#include "attendance/team_clock.hpp"
#include "auth/password_rules.hpp"
#include "display/date_format.hpp"
#include "mail/password_changed_mail.hpp"
#include "paths.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace ui
{
	namespace
	{
		long long now_ms()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(
			         std::chrono::system_clock::now().time_since_epoch())
			  .count();
		}

		std::string text_of(const form_field& field)
		{
			return field.control->valueText().toUTF8();
		}

		void empty(const form_field& field)
		{
			if(auto* const edit = dynamic_cast<Wt::WLineEdit*>(field.control))
			{
				edit->setText("");
			}
		}
	} // namespace

	change_password_deps change_password_deps_from(const render_context& ctx)
	{
		return change_password_deps{.users                  = ctx.users,
		                            .session                = ctx.session,
		                            .login_ip_limiter       = ctx.login_ip_limiter,
		                            .login_username_limiter = ctx.login_username_limiter,
		                            .source_ip              = ctx.source_ip,
		                            .mail                   = ctx.mail,
		                            .check                  = make_actor_check(ctx)};
	}

	change_password_form::change_password_form(change_password_deps deps, change_password_mode mode,
	                                           std::function<void()> on_done):
	  m_deps{std::move(deps)}, m_on_done{std::move(on_done)}
	{
		setStyleClass("members-form change-password-form");

		// Not a <form> element: Wt's progressive-bootstrap fallback already
		// wraps the page body in one (see contact_form_section.cpp).
		m_status.attach(this, "change-password-summary");

		m_current = add_password_field(this, "change-password-current", "Current password", "current-password", true);
		auto* const guidance = add_paragraph(
		  this, "At least 8 characters. A short phrase you can remember works well.", "field-help");
		guidance->setId("change-password-guidance");
		m_new   = add_password_field(this, "change-password-new", "New password", "new-password", true);
		m_new.control->setAttributeValue("aria-describedby", "change-password-guidance change-password-new-error");
		m_again = add_password_field(this, "change-password-again", "New password again", "new-password", true);

		auto* const actions = addNew<Wt::WContainerWidget>();
		actions->setStyleClass("change-password-actions");

		auto* const submit_button = actions->addNew<Wt::WPushButton>();
		set_plain_text(submit_button, "Change password");
		submit_button->setId("change-password-submit");
		submit_button->setStyleClass("button button-primary");
		// Without JavaScript the click is a native submit of the page-wide
		// Wt form, which the browser refuses while a `required` field is
		// empty; the handler refuses an empty field itself (see the sign-in
		// form's identical attribute in members_section.cpp).
		submit_button->setAttributeValue("formnovalidate", "formnovalidate");
		submit_button->clicked().connect(this, &change_password_form::submit);

		if(mode == change_password_mode::popup)
		{
			// A close request, as the dialog's own Close is: with a password
			// typed it asks "Discard what you've entered?" first (dialog.js).
			auto* const cancel = actions->addNew<Wt::WPushButton>();
			set_plain_text(cancel, "Cancel");
			cancel->setId("change-password-cancel");
			cancel->setStyleClass("button button-secondary");
			cancel->setAttributeValue("type", "button");
			cancel->setAttributeValue("data-dialog-action", "request-close");
		}
		else
		{
			auto* const back = actions->addNew<Wt::WAnchor>(page_link(std::string{paths::members_path}));
			set_plain_text(back, "Cancel");
			back->setId("change-password-back");
			back->setStyleClass("button button-secondary");
		}

		// Enter in the last field submits, as on the sign-in form.
		m_again.control->enterPressed().connect(this, &change_password_form::submit);
	}

	void change_password_form::report(const form_field* field, std::string_view message)
	{
		if(field != nullptr)
		{
			set_field_error(*field, std::string{message});
		}
		m_status.report(message);
	}

	void change_password_form::submit()
	{
		const auto held = m_deps.check();
		if(!held)
		{
			return;
		}

		clear_field_error(m_current);
		clear_field_error(m_new);
		clear_field_error(m_again);
		m_status.clear();

		const auto current     = text_of(m_current);
		const auto replacement = text_of(m_new);

		// Steps 2 and 3 do not depend on the current password, so they come
		// before anything that does, and cost no attempt from the budget
		// below: a typo in the new password is not a guess.
		if(replacement != text_of(m_again))
		{
			report(&m_again, mismatch_message);
			return;
		}
		if(const auto problem = auth::check_password(replacement, m_deps.session.username);
		   problem != auth::password_problem::none)
		{
			report(&m_new, auth::password_message(problem));
			return;
		}

		// The sign-in form's two limiters, so a held tab guessing here and a
		// stranger guessing at sign-in draw on one budget. A refusal pays the
		// verify a real attempt would, so its timing says nothing about when
		// the window reopens.
		const auto now = now_ms();
		if(!m_deps.login_ip_limiter.allow(m_deps.source_ip, now) ||
		   !m_deps.login_username_limiter.allow(m_deps.session.username, now))
		{
			std::cerr << "auth: change-password rate limit reached for " << m_deps.source_ip << "\n";
			m_deps.users.pay_authentication_cost(m_deps.session.username, current);
			report(nullptr, rate_limited_message);
			return;
		}

		const auto result =
		  m_deps.users.change_password(m_deps.session.user_id, m_deps.session.token_hash, m_deps.session.browser_id,
		                               current, replacement);
		switch(result.error)
		{
		case auth::change_password_error::none:
			break;
		case auth::change_password_error::wrong_current:
			report(&m_current, wrong_current_message);
			return;
		case auth::change_password_error::rejected_new:
			report(&m_new, auth::password_message(result.problem));
			return;
		case auth::change_password_error::no_password:
			report(nullptr, no_password_message);
			return;
		case auth::change_password_error::busy:
			report(nullptr, busy_message);
			return;
		}

		empty(m_current);
		empty(m_new);
		empty(m_again);
		m_status.announce(success_message);
		queue_notice();
		// Last: in the popup this closes the dialog, which destroys this form.
		if(m_on_done)
		{
			const auto done = m_on_done;
			done();
		}
	}

	void change_password_form::queue_notice()
	{
		// Mail is optional throughout: no mail, or no confirmed address, and
		// nothing is sent; the change has already succeeded either way.
		if(!m_deps.mail.configured())
		{
			return;
		}
		const auto email = m_deps.users.email_for(m_deps.session.user_id);
		if(!email.verified || email.address.empty())
		{
			return;
		}
		// The member's own Dates and times setting, as the task digest reads
		// it: a mail has no browser, so "match my browser" is the default.
		const auto prefs   = m_deps.users.display_prefs_of(m_deps.session.user_id);
		const auto formats = display::resolve(prefs.order, prefs.clock_24h, "");
		const auto zone    = attendance::team_zone().value_or(nullptr);
		const auto now     = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
		auto       when    = display::date_time(now, formats, zone);
		if(zone == nullptr)
		{
			// Without the team's zone the time is UTC; say so rather than
			// let it read as local.
			when += " UTC";
		}
		m_deps.mail.send_now(mail::compose_password_changed(email.address, when));
	}

	std::unique_ptr<Wt::WContainerWidget> make_change_password_page(const render_context& ctx)
	{
		auto        page    = std::make_unique<Wt::WContainerWidget>();
		auto* const host    = page.get();
		host->setStyleClass("change-password-page");
		add_heading(host, "h1", "Change password", "page-title");
		add_paragraph(host,
		              "Changing it signs you out on every other device. Tabs in this browser stay signed in.",
		              "prose");
		// The link back appears once the change is made, after the form.
		auto* const after = host->addNew<Wt::WContainerWidget>();
		host->insertNew<change_password_form>(host->indexOf(after), change_password_deps_from(ctx),
		                                      change_password_mode::page, [after] {
			                                      if(after->count() > 0)
			                                      {
				                                      return;
			                                      }
			                                      auto* const back = after->addNew<Wt::WAnchor>(
			                                        page_link(std::string{paths::members_path}));
			                                      set_plain_text(back, "Back to My account");
			                                      back->setId("change-password-done-back");
		                                      });
		return page;
	}
} // namespace ui
