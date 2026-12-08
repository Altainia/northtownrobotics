#include "claim_page.hpp"

#include <Wt/WLineEdit.h>
#include <Wt/WText.h>

#include <memory>
#include <optional>
#include <utility>

#include "auth/display_name_rules.hpp"
#include "auth/password_rules.hpp"
#include "paths.hpp"
#include "widgets/button.hpp"
#include "widgets/form_field.hpp"
#include "widgets/name_form.hpp"
#include "widgets/ui_text.hpp"

namespace
{
	// One message for unknown, expired and already-redeemed alike. Telling the
	// three apart would let the URL be used to probe which tokens ever existed.
	constexpr auto invalid_message =
	  "This link is no longer valid. It may have already been used, or it may have expired. "
	  "Ask a coach or mentor for a new one.";
} // namespace

claim_page::claim_page(const std::string& raw_token, auth::user_db& users,
                       std::function<void()> on_redeemed):
  m_raw_token{raw_token}, m_users{users}, m_on_redeemed{std::move(on_redeemed)}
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

	auto* const intro = addNew<Wt::WText>();
	intro->setInline(false);
	intro->setStyleClass("prose");
	ui::set_plain_text(intro, "Choose a password for the account '" + user->username + "'.");

	// Not a <form> element — see contact_form_section.cpp.
	auto* const form = addNew<Wt::WContainerWidget>();
	form->setStyleClass("members-form claim-form");

	auto* const summary = add_error_summary(form, "claim-summary");

	auto* const guidance = form->addNew<Wt::WText>(
	  "At least 8 characters. A short phrase you can remember works well — there are no "
	  "requirements about capitals, digits or symbols, and it will never expire.");
	guidance->setInline(false);
	guidance->setStyleClass("field-help");

	const auto password = add_password_field(form, "claim-password", "New password", "new-password", true);

	// The display name, below the password and posted with it: pre-filled
	// with the current name, which, left as it is or blanked, is kept. An
	// account without change_own_name gets no field, only what it will be
	// called.
	std::optional<form_field> name;
	if(user->name_self_service)
	{
		name = ui::add_name_field(form, "claim-name", user->display_name);
	}
	else
	{
		ui::add_paragraph(form, "Your name on the site: " + user->display_name + ".", "claim-name-note")
		  ->setId("claim-name-note");
	}

	auto* const submit = ui::add_button(form, "Set password", ui::button_kind::primary);
	submit->addStyleClass("claim-submit");

	// The name the page was drawn with. A coach may rename the account while
	// the page sits open; a field still holding this name (once normalized)
	// is no choice of the member's, so it sends no name and the coach's stays.
	const auto rendered_name = auth::normalize_display_name(user->display_name);

	submit->clicked().connect([this, summary, password, name, rendered_name] {
		clear_field_error(password);
		if(name)
		{
			clear_field_error(*name);
		}
		summary->hide();

		std::optional<std::string> typed_name;
		if(name)
		{
			auto typed = name->control->valueText().toUTF8();
			if(auth::normalize_display_name(typed) != rendered_name)
			{
				typed_name = std::move(typed);
			}
		}
		const auto result =
		  m_users.redeem_claim(m_raw_token, password.control->valueText().toUTF8(), std::move(typed_name));

		switch(result.error)
		{
		case auth::claim_error::none:
			if(m_on_redeemed)
			{
				m_on_redeemed();
			}
			clear();
			build_done();
			return;
		case auth::claim_error::invalid_token:
			// The link expired while the form sat open, or the account was
			// removed. Nothing was consumed.
			clear();
			build_invalid();
			return;
		case auth::claim_error::weak_password:
		case auth::claim_error::name_refused:
		// Only a claim with Google answers these; said in the summary like
		// any other refusal, on no field.
		case auth::claim_error::google_taken:
		case auth::claim_error::google_missing: {
			// The whole claim was refused and nothing was written: the token
			// is NOT consumed, so the same link still works. Each refused
			// field says why, and the summary says all of it at once. The
			// typed name stays to be corrected; the password is cleared, as a
			// refused form never sends one back.
			std::string all;
			if(result.error == auth::claim_error::weak_password)
			{
				all = std::string{auth::password_message(result.problem)};
				set_field_error(password, all);
			}
			if(!result.sentence.empty())
			{
				if(name && result.error != auth::claim_error::google_taken && result.error != auth::claim_error::google_missing)
				{
					set_field_error(*name, result.sentence);
				}
				all += (all.empty() ? "" : " ") + result.sentence;
			}
			if(auto* const edit = dynamic_cast<Wt::WLineEdit*>(password.control))
			{
				edit->setValueText("");
			}
			// Format before text, as everywhere else in this file: setText()
			// sanitises as XHTML while the format is still the default.
			ui::set_plain_text(summary, all);
			summary->show();
			summary->setFocus();
			return;
		}
		}
	});
}

void claim_page::build_done()
{
	add_heading();

	auto* const done = addNew<Wt::WText>();
	done->setInline(false);
	done->setStyleClass("prose form-success");
	done->setAttributeValue("role", "status");
	done->setAttributeValue("aria-live", "polite");
	done->setText(Wt::WString::fromUTF8("Your password is set. You can now sign in from the Members page. Any other browser signed in to this account has been signed out."));

	auto* const link = addNew<Wt::WText>(
	  "<a href=\"" + std::string{paths::members_path} + "\">Go to the Members page</a>");
	link->setInline(false);
}
