#include "claim_page.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLineEdit.h>
#include <Wt/WText.h>

#include <memory>
#include <optional>
#include <utility>

#include "auth/display_name_rules.hpp"
#include "auth/google_sign_in.hpp"
#include "auth/password_rules.hpp"
#include "paths.hpp"
#include "widgets/button.hpp"
#include "widgets/form_field.hpp"
#include "widgets/name_form.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace
{
	// One message for unknown, expired and already-redeemed alike. Telling the
	// three apart would let the URL be used to probe which tokens ever existed.
	constexpr auto invalid_message =
	  "This link is no longer valid. It may have already been used, or it may have expired. "
	  "Ask a coach or mentor for a new one.";
} // namespace

claim_page::claim_page(const std::string& raw_token, auth::user_db& users, std::function<void()> on_redeemed,
                       const auth::google_sign_in* google, std::function<void(const auth::session_data&)> on_signed_in):
  m_raw_token{raw_token}, m_users{users}, m_on_redeemed{std::move(on_redeemed)}, m_google{google},
  m_on_signed_in{std::move(on_signed_in)}
{
	setStyleClass("claim-page");

	const auto user_id = m_users.claim_token_user(m_raw_token);
	if(!user_id.has_value())
	{
		build_invalid();
		return;
	}

	build_form(*user_id);
}

// The same heading on all three states, deliberately: the page is one task
// throughout, and a member who lands on the expired-link state has not
// navigated anywhere else.
void claim_page::add_heading()
{
	auto* const heading = addNew<Wt::WText>("Set up your account");
	heading->setInline(false);
	heading->setHtmlTagName("h1");
	heading->setStyleClass("page-title");
}

void claim_page::build_invalid()
{
	add_heading();

	auto* const text = addNew<Wt::WText>(invalid_message);
	text->setInline(false);
	text->setStyleClass("prose");
}

void claim_page::build_form(long long user_id)
{
	const auto user = m_users.find_user_by_id(user_id);
	if(!user.has_value())
	{
		// build_invalid() adds the heading itself, so this early return must
		// not have added one first.
		build_invalid();
		return;
	}

	add_heading();

	// Google only for a claim, never a reset (a reset only adds a password,
	// and redeem_claim_with_google refuses one), and only while Google is on.
	const bool offer_google =
	  m_google != nullptr && m_users.claim_token_purpose(m_raw_token) == auth::claim_purpose::claim;

	auto* const intro = addNew<Wt::WText>();
	intro->setInline(false);
	intro->setStyleClass("prose");
	ui::set_plain_text(intro, offer_google ? "Set up the account '" + user->username + "'."
	                                       : "Choose a password for the account '" + user->username + "'.");

	// Not a <form> element — see contact_form_section.cpp.
	auto* const form = addNew<Wt::WContainerWidget>();
	form->setStyleClass("members-form claim-form");

	m_summary = add_error_summary(form, "claim-summary");

	// The display name, posted with whichever way is chosen: pre-filled with
	// the current name, which, left as it is or blanked, is kept. An account
	// without change_own_name gets no field, only what it will be called.
	// With Google offered it is shared by both ways, so it comes first;
	// otherwise it stays below the password, as it always was.
	const auto add_name = [this, form, &user] {
		if(user->name_self_service)
		{
			m_name = ui::add_name_field(form, "claim-name", user->display_name);
		}
		else
		{
			ui::add_paragraph(form, "Your name on the site: " + user->display_name + ".", "claim-name-note")
			  ->setId("claim-name-note");
		}
	};
	if(offer_google)
	{
		add_name();
	}

	// The two ways, in auth::claim_google_first's order, each one's words
	// following its place: the first is the heading or button, the second
	// starts "or".
	const auto add_password_way = [this, form, offer_google, &add_name] {
		if(offer_google)
		{
			ui::add_heading(form, "h2",
			                auth::claim_google_first ? "or set up with a password" : "Set up with a password")
			  ->setId("claim-password-heading");
		}

		auto* const guidance = form->addNew<Wt::WText>(
		  "At least 8 characters. A short phrase you can remember works well — there are no "
		  "requirements about capitals, digits or symbols, and it will never expire.");
		guidance->setInline(false);
		guidance->setStyleClass("field-help");

		m_password = add_password_field(form, "claim-password", "New password", "new-password", true);

		if(!offer_google)
		{
			add_name();
		}

		auto* const submit = ui::add_button(form, "Set password", ui::button_kind::primary);
		submit->addStyleClass("claim-submit");
		submit->clicked().connect([this] {
			clear_errors();
			const auto result =
			  m_users.redeem_claim(m_raw_token, m_password->control->valueText().toUTF8(), typed_name());
			answer(result, false);
		});
	};
	const auto add_google_way = [this, form] {
		auto* const google = form->addNew<Wt::WContainerWidget>();
		google->setStyleClass("claim-google");
		auto* const button =
		  ui::add_button(google, auth::claim_google_first ? "Set up with Google" : "or set up with Google",
		                 ui::button_kind::secondary, "claim-google");
		// Without JavaScript the press is a native submit of the page's one
		// form, which the empty required password would block; the claim's
		// own checks run on the server either way.
		button->setAttributeValue("formnovalidate", "formnovalidate");
		button->clicked().connect(this, &claim_page::start_google);
	};

	if(offer_google && auth::claim_google_first)
	{
		add_google_way();
		add_password_way();
	}
	else
	{
		add_password_way();
		if(offer_google)
		{
			add_google_way();
		}
	}

	// The name the page was drawn with. A coach may rename the account while
	// the page sits open; a field still holding this name (once normalized)
	// is no choice of the member's, so it sends no name and the coach's stays.
	m_rendered_name = auth::normalize_display_name(user->display_name);
}

void claim_page::clear_errors()
{
	if(m_password)
	{
		clear_field_error(*m_password);
	}
	if(m_name)
	{
		clear_field_error(*m_name);
	}
	if(m_summary != nullptr)
	{
		m_summary->hide();
	}
}

std::optional<std::string> claim_page::typed_name() const
{
	if(!m_name)
	{
		return std::nullopt;
	}
	auto typed = m_name->control->valueText().toUTF8();
	if(auth::normalize_display_name(typed) == m_rendered_name)
	{
		return std::nullopt;
	}
	return typed;
}

void claim_page::start_google()
{
	if(m_google == nullptr)
	{
		return;
	}
	clear_errors();
	// The name as typed now, posted with this press (with or without
	// JavaScript): this widget, and the Wt session holding it, wait while
	// the person is at Google, and the claim uses it when Google answers.
	// The token is m_raw_token, already this widget's.
	m_google_name = typed_name();
	// A fresh process per press: someone who came back without finishing
	// (Back from Google) and presses again starts over.
	m_attempt = std::make_unique<auth::google_attempt>(
	  *m_google, [this](const Wt::Auth::Identity& identity) { google_answered(identity); });
}

void claim_page::google_answered(const Wt::Auth::Identity& identity)
{
	// Only the form asks Google anything.
	if(m_summary == nullptr)
	{
		return;
	}
	clear_errors();
	if(!identity.isValid())
	{
		ui::set_plain_text(m_summary, std::string{auth::google_failed_sentence});
		m_summary->show();
		m_summary->setFocus();
		return;
	}
	const auto result =
	  m_users.redeem_claim_with_google(m_raw_token, {identity.id(), identity.email()}, m_google_name);
	if(result.error == auth::claim_error::none && m_on_signed_in)
	{
		// The claim linked this Google account to the claimed account, so
		// signing in with it now finds that account.
		auth::session_data session;
		if(!m_users.sign_in_google({identity.id(), identity.email()}, session))
		{
			// The account went between the two (a coach deleted it): the
			// claim happened, and the done page says to sign in.
			answer(result, false);
			return;
		}
		answer(result, true);
		m_on_signed_in(session);
		return;
	}
	answer(result, false);
}

void claim_page::answer(const auth::claim_result& result, bool signed_in)
{
	switch(result.error)
	{
	case auth::claim_error::none:
		if(m_on_redeemed)
		{
			m_on_redeemed();
		}
		reset_form();
		clear();
		build_done(signed_in);
		return;
	case auth::claim_error::invalid_token:
		// The link expired while the form sat open, or the account was
		// removed. Nothing was consumed.
		reset_form();
		clear();
		build_invalid();
		return;
	case auth::claim_error::weak_password:
	case auth::claim_error::name_refused:
	case auth::claim_error::google_taken:
	case auth::claim_error::google_missing:
		show_refusal(result);
		return;
	}
}

void claim_page::reset_form()
{
	m_summary = nullptr;
	m_password.reset();
	m_name.reset();
}

void claim_page::show_refusal(const auth::claim_result& result)
{
	// The whole claim was refused and nothing was written: the token is NOT
	// consumed, so the same link still works. Each refused field says why,
	// and the summary says all of it at once. The typed name stays to be
	// corrected; the password is cleared, as a refused form never sends one
	// back. A Google refusal (taken, or no account named) is said in the
	// summary alone, on no field.
	std::string all;
	if(result.error == auth::claim_error::weak_password && m_password)
	{
		all = std::string{auth::password_message(result.problem)};
		set_field_error(*m_password, all);
	}
	if(!result.sentence.empty())
	{
		const bool about_name =
		  result.error == auth::claim_error::name_refused || result.error == auth::claim_error::weak_password;
		if(m_name && about_name)
		{
			set_field_error(*m_name, result.sentence);
		}
		all += (all.empty() ? "" : " ") + result.sentence;
	}
	if(m_password)
	{
		if(auto* const edit = dynamic_cast<Wt::WLineEdit*>(m_password->control))
		{
			edit->setValueText("");
		}
	}
	// Format before text, as everywhere else in this file: setText()
	// sanitises as XHTML while the format is still the default.
	ui::set_plain_text(m_summary, all);
	m_summary->show();
	m_summary->setFocus();
}

void claim_page::build_done(bool with_google)
{
	add_heading();

	auto* const done = addNew<Wt::WText>();
	done->setInline(false);
	done->setStyleClass("prose form-success");
	done->setAttributeValue("role", "status");
	done->setAttributeValue("aria-live", "polite");
	ui::set_plain_text(done, with_google
	                           ? "Your account is set up with Google, and you are signed in. Any other browser "
	                             "signed in to this account has been signed out."
	                           : "Your password is set. You can now sign in from the Members page. Any other "
	                             "browser signed in to this account has been signed out.");

	auto* const wrap = addNew<Wt::WContainerWidget>();
	auto* const link = wrap->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::members_path}));
	ui::set_plain_text(link, with_google ? "Go to My account" : "Go to the Members page");
	link->setId("claim-done-link");
}

claim_page::~claim_page() = default;
