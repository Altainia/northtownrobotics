#include "sign_in_methods.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <iostream>
#include <utility>

#include "mail/mail_queue.hpp"
#include "mail/sign_in_changed_mail.hpp"
#include "paths.hpp"
#include "widgets/button.hpp"
#include "widgets/change_password_form.hpp"
#include "widgets/focus.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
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

		// A press of the action this soon after the question appeared is
		// ignored (the remove-email spec's guard: a double or triple click,
		// or a layout that shifted under the pointer).
		constexpr auto question_guard = std::chrono::seconds{1};

		// Every id of one change starts with this.
		std::string prefix_of(method_change change)
		{
			switch(change)
			{
			case method_change::link_google:
				return "google-link";
			case method_change::unlink_google:
				return "google-unlink";
			case method_change::remove_password:
				return "password-remove";
			}
			return "google-link";
		}

		std::string title_of(method_change change)
		{
			switch(change)
			{
			case method_change::link_google:
				return std::string{link_google_label};
			case method_change::unlink_google:
				return "Remove Google sign-in";
			case method_change::remove_password:
				return "Remove password";
			}
			return {};
		}

		std::string intro_of(method_change change)
		{
			switch(change)
			{
			case method_change::link_google:
				return "Enter your current password, then sign in to the Google account you want to link. You can "
				       "then sign in here with either.";
			case method_change::unlink_google:
				return "Enter your current password to unlink Google. You'll sign in with your password only.";
			case method_change::remove_password:
				return "Enter your current password to remove it. You'll sign in with Google only.";
			}
			return {};
		}

		// The row control for one change: a button with JavaScript (the
		// popup), a link to its page without, both with the same short word
		// and the same full name.
		void add_row_control(Wt::WContainerWidget* actions, method_change change, std::string_view shown,
		                     std::string_view rest, button_kind kind, std::function<void()> open)
		{
			const auto prefix = prefix_of(change);
			actions
			  ->addNew<scripted_slot>(
			    [prefix, shown, rest, kind, open](Wt::WContainerWidget* slot) {
				    auto* const button = add_button(slot, std::string{shown}, kind, prefix + "-open", button_size::small);
				    set_button_label(button, shown, rest);
				    button->clicked().connect([open] { open(); });
			    },
			    [prefix, shown, rest, kind, change](Wt::WContainerWidget* slot) {
				    auto* const link = slot->addNew<Wt::WAnchor>(page_link(std::string{path_of(change)}));
				    set_link_label(link, shown, rest);
				    link->setId(prefix + "-page");
				    style_as_button(link, kind, button_size::small);
				    link->addStyleClass("script-needed");
			    })
			  ->setStyleClass("signin-method-slot");
		}
	} // namespace

	std::string linked_to(const std::string& google_email)
	{
		return "Linked to " + google_email;
	}

	sign_in_offer offer_of(const auth::user_entry& user, bool google_on)
	{
		return sign_in_offer{.google_on     = google_on,
		                     .password_set  = user.password_set,
		                     .google_linked = user.google_linked,
		                     .google_email  = user.google_email};
	}

	std::optional<sign_in_offer> offer_for(auth::user_db& users, long long user_id, bool google_on)
	{
		const auto user = users.find_user_by_id(user_id);
		if(!user)
		{
			return std::nullopt;
		}
		return offer_of(*user, google_on);
	}

	std::string_view path_of(method_change change)
	{
		switch(change)
		{
		case method_change::link_google:
			return paths::google_link_path;
		case method_change::unlink_google:
			return paths::google_unlink_path;
		case method_change::remove_password:
			return paths::remove_password_path;
		}
		return paths::members_path;
	}

	bool offers(const sign_in_offer& offer, method_change change)
	{
		switch(change)
		{
		case method_change::link_google:
			return offer.link_google();
		case method_change::unlink_google:
			return offer.unlink_google();
		case method_change::remove_password:
			return offer.remove_password();
		}
		return false;
	}

	sign_in_methods_deps sign_in_methods_deps_from(const render_context& ctx)
	{
		return sign_in_methods_deps{.users                  = ctx.users,
		                            .session                = ctx.session,
		                            .login_ip_limiter       = ctx.login_ip_limiter,
		                            .login_username_limiter = ctx.login_username_limiter,
		                            .source_ip              = ctx.source_ip,
		                            .mail                   = ctx.mail,
		                            .check                  = make_actor_check(ctx),
		                            .google                 = ctx.google,
		                            .clock                  = {}};
	}

	namespace
	{
		std::chrono::steady_clock::time_point now_of(const sign_in_methods_deps& deps)
		{
			return deps.clock ? deps.clock() : std::chrono::steady_clock::now();
		}
	} // namespace

	std::optional<proved_mark> prove(const sign_in_methods_deps& deps, const std::string& typed)
	{
		auto hash = deps.users.prove_password(deps.session.user_id, typed);
		if(!hash)
		{
			return std::nullopt;
		}
		return proved_mark{.user_id       = deps.session.user_id,
		                   .token_hash    = deps.session.token_hash,
		                   .password_hash = std::move(*hash),
		                   .at            = now_of(deps)};
	}

	mark_use judge(const proved_mark& mark, const sign_in_methods_deps& deps)
	{
		// The account that pressed, in the sign-in that pressed: a sign-out
		// and another sign-in on the tab (or the same account signing in
		// again) is not the press's.
		const auto& session = deps.session;
		if(!session.logged_in || session.user_id != mark.user_id || session.token_hash.empty() ||
		   session.token_hash != mark.token_hash)
		{
			return mark_use::other_sign_in;
		}
		if(now_of(deps) - mark.at > proof_lifetime)
		{
			return mark_use::expired;
		}
		return mark_use::good;
	}

	void add_sign_in_rows(Wt::WContainerWidget* list, const sign_in_offer& offer, const sign_in_row_actions& actions)
	{
		auto* const password_row = list->addNew<Wt::WContainerWidget>();
		password_row->setStyleClass("signin-row signin-password-row");
		add_text(password_row, "Password")->setStyleClass("signin-label");
		add_text(password_row, offer.password_set ? "Set" : "Not set")->setStyleClass("signin-value");
		auto* const password_actions = password_row->addNew<Wt::WContainerWidget>();
		password_actions->setStyleClass("signin-actions");

		// Change password: the popup with JavaScript, its own page without.
		// Only while a password is set (password_set, never has_password: a
		// Google-only account has a way in but no password to change).
		if(offer.change_password())
		{
			auto change = actions.change_password;
			password_actions
			  ->addNew<scripted_slot>(
			    [change](Wt::WContainerWidget* slot) {
				    auto* const open =
				      add_button(slot, "Change", button_kind::secondary, "change-password-open", button_size::small);
				    set_button_label(open, "Change", "password");
				    open->addStyleClass("change-password-open");
				    open->clicked().connect([change] {
					    if(change)
					    {
						    change();
					    }
				    });
			    },
			    [](Wt::WContainerWidget* slot) {
				    auto* const link = slot->addNew<Wt::WAnchor>(page_link(std::string{paths::change_password_path}));
				    set_link_label(link, "Change", "password");
				    link->setId("change-password-link");
				    style_as_button(link, button_kind::secondary, button_size::small);
				    link->addStyleClass("change-password-open script-needed");
			    })
			  ->setStyleClass("change-password-slot");
		}
		if(offer.remove_password())
		{
			auto open = actions.open;
			add_row_control(password_actions, method_change::remove_password, "Remove", "password",
			                button_kind::destructive, [open] { open(method_change::remove_password); });
		}
		// No "Set a password": a Google-only account gains one only by a
		// coach's claim link (spec revised 2026-12-08; a reset never adds one).
		if(offer.google_only())
		{
			add_paragraph(password_row, add_password_note, "field-help signin-row-note")
			  ->setId("signin-add-password-note");
		}

		if(!offer.google_row())
		{
			return;
		}
		auto* const google_row = list->addNew<Wt::WContainerWidget>();
		google_row->setStyleClass("signin-row signin-google-row");
		// While Google is off a stored link still shows, for information:
		// it still counts as a way in, and comes back when Google does.
		add_text(google_row, offer.google_on ? "Google" : std::string{google_off_label})
		  ->setStyleClass("signin-label");
		// The Google address is Google's, shown only to its owner; plain text.
		auto* const status =
		  add_text(google_row, offer.google_linked ? linked_to(offer.google_email) : std::string{"Not linked"});
		status->setId("signin-google-status");
		status->setStyleClass("signin-value");
		auto* const google_actions = google_row->addNew<Wt::WContainerWidget>();
		google_actions->setStyleClass("signin-actions");
		if(offer.link_google())
		{
			auto open = actions.open;
			add_row_control(google_actions, method_change::link_google, "Link", "Google sign-in", button_kind::secondary,
			                [open] { open(method_change::link_google); });
		}
		if(offer.unlink_google())
		{
			auto open = actions.open;
			add_row_control(google_actions, method_change::unlink_google, "Remove", "Google sign-in",
			                button_kind::destructive, [open] { open(method_change::unlink_google); });
		}
	}

	// ── Linking ──────────────────────────────────────────────────────────────

	google_link_runner::google_link_runner(sign_in_methods_deps deps): m_deps{std::move(deps)} {}

	google_link_runner::~google_link_runner() = default;

	void google_link_runner::start(proved_mark mark, done_fn done)
	{
		if(m_deps.google == nullptr)
		{
			done(false, method_unavailable_message);
			return;
		}
		clear();
		m_mark = std::move(mark);
		m_done = std::move(done);
		// A fresh process per press, replacing any earlier one (never from
		// inside its own answer: start runs from a press).
		m_retired.reset();
		// Bound to this session's browser, the one the proof's sign-in was
		// made in: a press posted into this session from another browser
		// (login CSRF) is refused when that browser comes back from Google.
		m_attempt = std::make_unique<auth::google_attempt>(
		  *m_deps.google, [this](const auth::google_answer& answer) { answered(answer); }, m_deps.session.browser_id);
	}

	void google_link_runner::start_for_test(proved_mark mark, done_fn done)
	{
		m_mark = std::move(mark);
		m_done = std::move(done);
	}

	void google_link_runner::clear()
	{
		m_mark.reset();
		m_done = {};
		if(m_attempt)
		{
			// Kept alive, not destroyed: a clear may run inside its answer.
			m_retired = std::move(m_attempt);
		}
	}

	void google_link_runner::answered(const auth::google_answer& answer)
	{
		// One answer per press, and the proof held no longer than that.
		if(!m_mark)
		{
			return;
		}
		const auto mark = *std::exchange(m_mark, std::nullopt);
		const auto done = std::exchange(m_done, done_fn{});
		// The sign-in may have ended while the person was at Google.
		if(!m_deps.check())
		{
			return;
		}
		switch(judge(mark, m_deps))
		{
		case mark_use::good:
			break;
		case mark_use::other_sign_in:
			// Not this sign-in's press: nothing is linked, and the tab says
			// so as Unlink and Remove do.
			done(false, proof_sign_in_changed_message);
			return;
		case mark_use::expired:
			done(false, proof_expired_message);
			return;
		}
		switch(answer.what)
		{
		case auth::google_answer::kind::cancelled:
			done(false, auth::google_cancelled_sentence);
			return;
		case auth::google_answer::kind::failed:
			done(false, auth::google_failed_sentence);
			return;
		case auth::google_answer::kind::identity:
			break;
		}
		// The Google account that answered this press, to the account that
		// pressed; the proof is compared with the stored hash inside the
		// link's own write.
		const auto result =
		  m_deps.users.link_google_proved(mark.user_id, mark.token_hash, mark.password_hash, answer.identity);
		if(result.error == auth::credential_error::signed_out && !m_deps.check())
		{
			// The press's sign-in ended inside the write, and the screen's
			// check agrees: it has retired the tab, so nothing may follow.
			return;
		}
		if(result.error != auth::credential_error::none)
		{
			done(false, result.sentence);
			return;
		}
		m_deps.mail.wake();
		done(true, google_linked_message);
	}

	// ── The proof and the question ───────────────────────────────────────────

	method_change_form::method_change_form(sign_in_methods_deps deps, method_change change, method_form_mode mode,
	                                       confirm_popup* popup, std::function<void(proved_mark)> to_google,
	                                       std::function<void(std::string_view)> on_done):
	  m_deps{std::move(deps)},
	  m_change{change},
	  m_mode{mode},
	  m_popup{popup},
	  m_to_google{std::move(to_google)},
	  m_on_done{std::move(on_done)}
	{
		const auto prefix = prefix_of(change);
		setStyleClass("members-form method-change-form");

		// Not a <form> element: Wt's progressive-bootstrap fallback already
		// wraps the page body in one (see contact_form_section.cpp).
		m_status.attach(this, prefix + "-summary");
		m_current = add_password_field(this, prefix + "-current", "Current password", "current-password", true);

		m_actions = addNew<Wt::WContainerWidget>();
		m_actions->setStyleClass("change-password-actions");
		m_continue = add_button(m_actions, change == method_change::link_google ? "Continue to Google" : "Continue",
		                        button_kind::primary, prefix + "-submit");
		// Without JavaScript the press is a native submit of the page-wide
		// Wt form; the handler refuses an empty field itself.
		m_continue->setAttributeValue("formnovalidate", "formnovalidate");
		m_continue->clicked().connect(this, &method_change_form::submit);

		if(mode == method_form_mode::popup)
		{
			// A close request, as the dialog's own Close is (dialog.js).
			auto* const cancel = add_button(m_actions, "Cancel", button_kind::secondary, prefix + "-cancel");
			cancel->setAttributeValue("type", "button");
			cancel->setAttributeValue("data-dialog-action", "request-close");
		}
		else
		{
			auto* const back = m_actions->addNew<Wt::WAnchor>(page_link(std::string{paths::members_path}));
			set_plain_text(back, "Cancel");
			back->setId(prefix + "-back");
			style_as_button(back, button_kind::secondary);
		}

		m_current.control->enterPressed().connect(this, &method_change_form::submit);
	}

	std::chrono::steady_clock::time_point method_change_form::now() const
	{
		return m_deps.clock ? m_deps.clock() : std::chrono::steady_clock::now();
	}

	void method_change_form::report(bool on_field, std::string_view message)
	{
		if(on_field)
		{
			set_field_error(m_current, std::string{message});
		}
		m_status.report(message);
	}

	confirmation method_change_form::question()
	{
		const bool unlink = m_change == method_change::unlink_google;
		return confirmation{
		  .question = unlink ? "Remove Google sign-in?" : "Remove your password?",
		  .explanation =
		    std::string{unlink ? "You won't be able to sign in with Google." : "You'll sign in with Google only."} +
		    " Every other browser signed in to this account will be signed out.",
		  .safe_label   = "Keep it",
		  .action_label = unlink ? "Remove Google sign-in" : "Remove password",
		  .action_kind  = button_kind::destructive,
		  .id           = prefix_of(m_change),
		  .must_type    = std::nullopt,
		  .on_confirm   = [this](const std::string&) { confirm(); },
		  .on_cancel    = [this] { keep(); },
		  .details      = {},
		};
	}

	void method_change_form::submit()
	{
		const auto held = m_deps.check();
		if(!held)
		{
			return;
		}
		clear_field_error(m_current);
		m_status.clear();

		const auto typed = m_current.control->valueText().toUTF8();
		// The password is not kept past this press, in the field either: a
		// later Continue asks for it again. First, so no refusal below
		// leaves it there.
		if(auto* const edit = dynamic_cast<Wt::WLineEdit*>(m_current.control))
		{
			edit->setText("");
		}

		// The account as it is now (another tab may have changed it), and
		// Google as it is on this server.
		const auto offer = offer_for(m_deps.users, m_deps.session.user_id, m_deps.google != nullptr);
		if(!offer || !offers(*offer, m_change))
		{
			report(false, method_unavailable_message);
			return;
		}
		// Blank is wrong on its face, and costs no attempt.
		if(typed.empty())
		{
			report(true, method_wrong_password_message);
			return;
		}
		// The sign-in form's two limiters, as Change password spends them: a
		// held tab guessing here draws on the sign-in budget. A refusal pays
		// a real verify's cost.
		const auto now_at = now_ms();
		if(!m_deps.login_ip_limiter.allow(m_deps.source_ip, now_at) ||
		   !m_deps.login_username_limiter.allow(m_deps.session.username, now_at))
		{
			std::cerr << "auth: sign-in method change rate limit reached for " << m_deps.source_ip << "\n";
			m_deps.users.pay_authentication_cost(m_deps.session.username, typed);
			report(false, method_rate_limited_message);
			return;
		}
		auto mark = prove(m_deps, typed);
		if(!mark)
		{
			report(true, method_wrong_password_message);
			return;
		}

		if(m_change == method_change::link_google)
		{
			// Last: in the popup the host closes it, destroying this form.
			const auto go = m_to_google;
			if(go)
			{
				go(std::move(*mark));
			}
			return;
		}
		m_proved = std::move(*mark);
		ask();
	}

	void method_change_form::ask()
	{
		m_asked_at = now();
		if(m_mode == method_form_mode::popup && m_popup != nullptr)
		{
			// Stacked over the popup this form is in; Keep it takes the focus.
			m_popup->ask(question(), *m_continue);
			return;
		}
		// In place of the buttons, so a second press where Continue was
		// lands on the question, never on the action.
		m_actions->hide();
		m_inline = add_inline_confirmation(this, question(), inline_focus::safe);
		m_inline->setId(prefix_of(m_change) + "-ask");
		// Without JavaScript each answer is a native submit of the page-wide
		// Wt form, which the browser refuses while the (now emptied, and
		// required) Current password is blank: the answers skip validation,
		// as Continue does.
		for(const auto& suffix: {"-safe", "-action"})
		{
			if(auto* const answer = dynamic_cast<Wt::WWebWidget*>(m_inline->findById(prefix_of(m_change) + suffix)))
			{
				answer->setAttributeValue("formnovalidate", "formnovalidate");
			}
		}
	}

	void method_change_form::back_to_password()
	{
		m_proved.reset();
		if(m_inline != nullptr)
		{
			auto* const gone = std::exchange(m_inline, nullptr);
			removeWidget(gone);
		}
		m_actions->show();
	}

	void method_change_form::keep()
	{
		// From the popup (Keep it, Escape or Close) the form is as it was, and
		// focus goes back to Continue by itself; the next Continue asks for
		// the password again.
		if(m_mode == method_form_mode::popup)
		{
			m_proved.reset();
			return;
		}
		if(!m_deps.check())
		{
			return;
		}
		back_to_password();
		focus_in_place({prefix_of(m_change) + "-submit"});
	}

	void method_change_form::confirm()
	{
		const auto held = m_deps.check();
		if(!held)
		{
			return;
		}
		// Nothing proved (a forged post, or after Keep it): nothing to answer.
		if(!m_proved)
		{
			return;
		}
		if(now() - m_asked_at < question_guard)
		{
			// Ignored, and the question stays: the popup asks again (its
			// answer would otherwise close it), in place nothing changes.
			if(m_mode == method_form_mode::popup && m_popup != nullptr)
			{
				m_popup->ask(question(), *m_continue);
			}
			return;
		}
		if(m_change == method_change::remove_password && m_deps.google == nullptr)
		{
			// Never while Google is off: the way left could not be used.
			back_to_password();
			report(false, method_unavailable_message);
			if(m_popup != nullptr)
			{
				m_popup->focus_after(m_status, nullptr);
			}
			return;
		}

		const auto mark = *std::exchange(m_proved, std::nullopt);
		switch(judge(mark, m_deps))
		{
		case mark_use::good:
			break;
		case mark_use::other_sign_in:
			back_to_password();
			report(false, proof_sign_in_changed_message);
			if(m_mode == method_form_mode::popup && m_popup != nullptr)
			{
				m_popup->focus_after(m_status, nullptr);
			}
			return;
		case mark_use::expired:
			back_to_password();
			report(false, proof_expired_message);
			if(m_mode == method_form_mode::popup && m_popup != nullptr)
			{
				m_popup->focus_after(m_status, nullptr);
			}
			return;
		}
		const auto& s = m_deps.session;
		const auto  result =
      m_change == method_change::unlink_google
		     ? m_deps.users.unlink_google_proved(mark.user_id, s.token_hash, s.browser_id, mark.password_hash)
		     : m_deps.users.remove_password_proved(mark.user_id, s.token_hash, s.browser_id, mark.password_hash);
		if(result.error == auth::credential_error::signed_out && !m_deps.check())
		{
			// The proof's sign-in ended inside the write, and the screen's
			// check agrees: it has sent the tab to sign in and retired this
			// screen, so nothing more may follow.
			return;
		}
		if(result.error != auth::credential_error::none)
		{
			back_to_password();
			report(result.error == auth::credential_error::wrong_password, result.sentence);
			if(m_mode == method_form_mode::popup && m_popup != nullptr)
			{
				m_popup->focus_after(m_status, nullptr);
			}
			return;
		}

		// The notice was queued in the change's own transaction.
		m_deps.mail.wake();
		// Last: in the popup the host closes it, destroying this form.
		const auto done = m_on_done;
		if(done)
		{
			done(m_change == method_change::unlink_google ? google_unlinked_message : password_removed_message);
		}
	}

	// ── The page without JavaScript ──────────────────────────────────────────

	method_change_page::method_change_page(sign_in_methods_deps deps, method_change change): m_runner{deps}
	{
		setStyleClass("change-password-page method-change-page");
		add_heading(this, "h1", title_of(change), "page-title");

		const auto offer = offer_for(deps.users, deps.session.user_id, deps.google != nullptr);
		if(!offer || !offers(*offer, change))
		{
			add_paragraph(this, method_unavailable_message, "prose")->setId("method-change-unavailable");
			auto* const back = addNew<Wt::WAnchor>(page_link(std::string{paths::members_path}));
			set_plain_text(back, "Back to My account");
			back->setId("method-change-back");
			return;
		}
		add_paragraph(this, intro_of(change), "prose");
		m_after = addNew<Wt::WContainerWidget>();
		m_form  = insertNew<method_change_form>(
      indexOf(m_after), std::move(deps), change, method_form_mode::page, nullptr,
      [this](proved_mark mark) {
        m_runner.start(std::move(mark), [this](bool linked, std::string_view sentence) {
          if(linked)
          {
            done(sentence);
          }
          else
          {
            m_form->status().report(sentence);
          }
        });
      },
      [this](std::string_view sentence) { done(sentence); });
	}

	method_change_page::~method_change_page() = default;

	void method_change_page::done(std::string_view sentence)
	{
		m_form->hide();
		if(m_after->count() > 0)
		{
			return;
		}
		auto* const said = add_paragraph(m_after, sentence, "form-success");
		said->setId("method-change-done");
		said->setAttributeValue("role", "status");
		auto* const back = m_after->addNew<Wt::WAnchor>(page_link(std::string{paths::members_path}));
		set_plain_text(back, "Back to My account");
		back->setId("method-change-back");
	}

	std::unique_ptr<Wt::WContainerWidget> make_method_change_page(const render_context& ctx, method_change change)
	{
		return std::make_unique<method_change_page>(sign_in_methods_deps_from(ctx), change);
	}

	// ── The notice mail ──────────────────────────────────────────────────────

	void install_sign_in_notices(auth::user_db& users)
	{
		users.set_sign_in_notice_writer([&users](Wt::Dbo::Session& session, const auth::sign_in_notice& notice) {
			mail::enqueue_on(session, mail::compose_sign_in_changed(notice.address, notice.change,
			                                                        notice_when(users, notice.user_id, notice.at)));
		});
	}
} // namespace ui
