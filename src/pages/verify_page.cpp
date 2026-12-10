#include "pages/verify_page.hpp"

#include <Wt/WText.h>

#include "widgets/ui_text.hpp"

verify_page::verify_page(const std::string& raw_token, auth::user_db& users)
{
	setStyleClass("verify-page form-page");

	const bool confirmed = users.redeem_verification(raw_token);

	auto* const heading = addNew<Wt::WText>();
	heading->setInline(false);
	heading->setHtmlTagName("h1");
	heading->setStyleClass("page-title");
	// Plain before setText, always — the house rule this project has shipped
	// wrong more than once.
	ui::set_plain_text(heading, confirmed ? "Email address confirmed" : "That link is no longer valid");

	auto* const body = addNew<Wt::WText>();
	body->setInline(false);
	body->setHtmlTagName("p");
	body->setTextFormat(Wt::TextFormat::Plain);
	body->setText(confirmed ? "Your email address is confirmed. The site can now send you a password reset "
	                          "link and, if you turn them on, task notifications."
	                        : "This link may already have been used, it may have expired, or the address on "
	                          "the account may have changed since it was sent. Sign in and ask for a new one "
	                          "from the Members page.");
}
