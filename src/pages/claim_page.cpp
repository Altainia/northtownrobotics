#include "claim_page.hpp"

#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <memory>

#include "auth/password_rules.hpp"
#include "paths.hpp"
#include "widgets/form_field.hpp"

namespace
{
	// One message for unknown, expired and already-redeemed alike. Telling the
	// three apart would let the URL be used to probe which tokens ever existed.
	constexpr auto invalid_message =
	  "This link is no longer valid. It may have already been used, or it may have expired. "
	  "Ask a coach or mentor for a new one.";
} // namespace

claim_page::claim_page(const std::string& raw_token, auth::user_db& users):
  m_raw_token{raw_token}, m_users{users}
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
	intro->setTextFormat(Wt::TextFormat::Plain);
	intro->setText(Wt::WString::fromUTF8("Choose a password for the account '" + user->username + "'."));

	// Not a <form> element — see contact_form_section.cpp.
	auto* const form = addNew<Wt::WContainerWidget>();
	form->setStyleClass("members-form claim-form");

	auto* const summary = add_error_summary(form, "claim-summary");

	auto* const guidance = form->addNew<Wt::WText>(
	  "At least 8 characters. A short phrase you can remember works well — there are no "
	  "requirements about capitals, digits or symbols, and it will never expire.");
	guidance->setInline(false);
	guidance->setStyleClass("field-help");

	const auto password =
	  add_form_field(form, "claim-password", "New password", std::make_unique<Wt::WLineEdit>(), true);
	dynamic_cast<Wt::WLineEdit*>(password.control)->setEchoMode(Wt::EchoMode::Password);
	password.control->setAttributeValue("autocomplete", "new-password");

	auto* const submit = form->addNew<Wt::WPushButton>("Set password");
	submit->setStyleClass("button button-primary claim-submit");

	submit->clicked().connect([this, summary, password] {
		clear_field_error(password);
		summary->hide();

		const auto result = m_users.redeem_claim(m_raw_token, password.control->valueText().toUTF8());

		switch(result.error)
		{
		case auth::claim_error::none:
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
			set_field_error(password, std::string{auth::password_message(result.problem)});
			// Format before text, as everywhere else in this file: setText()
			// sanitises as XHTML while the format is still the default.
			summary->setTextFormat(Wt::TextFormat::Plain);
			summary->setText(Wt::WString::fromUTF8(std::string{auth::password_message(result.problem)}));
			summary->show();
			summary->setFocus();
			// The token is NOT consumed here: the same link still works, so
			// the member can simply try a different password.
			return;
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
	done->setText(Wt::WString::fromUTF8("Your password is set. You can now sign in from the Members page."));

	auto* const link = addNew<Wt::WText>(
	  "<a href=\"" + std::string{paths::members_path} + "\">Go to the Members page</a>");
	link->setInline(false);
}
