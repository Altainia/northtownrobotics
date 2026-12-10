#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPasswordEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <unistd.h>

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "auth/capability.hpp"
#include "auth/google_sign_in.hpp"
#include "auth/user_db.hpp"
#include "google_config.hpp"
#include "sign_in_fixture.hpp"
#include "display/date_format.hpp"
#include "mail/config.hpp"
#include "mail/mail_queue.hpp"
#include "mail/mail_service.hpp"
#include "tasks/task_db.hpp"
#include "widgets/change_name_page.hpp"
#include "widgets/change_password_form.hpp"
#include "widgets/members_section.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/name_form.hpp"

namespace
{
	// Raw rendered markup. Used only where the property under test is a tag
	// name rather than a discoverable widget property (heading level has no
	// getter of its own — WText only exposes htmlTagName() on the object that
	// set it, and this needs to see what actually serialises).
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// The rendered <input> carrying `id`, whatever order Wt writes its
	// attributes in (it pretty-prints, so the element spans several lines).
	std::string input_element(const std::string& html, const std::string& id)
	{
		const auto at = html.find("id=\"" + id + "\"");
		if(at == std::string::npos)
		{
			return {};
		}
		const auto open  = html.rfind("<input", at);
		const auto close = html.find('>', at);
		if(open == std::string::npos || close == std::string::npos)
		{
			return {};
		}
		return html.substr(open, close - open + 1);
	}

	Wt::WWidget* find_by_id(Wt::WWidget* widget, const std::string& id)
	{
		if(widget->id() == id)
		{
			return widget;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_by_id(container->widget(i), id))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	int count_by_style_class(Wt::WWidget* widget, const std::string& style_class)
	{
		int found = widget->hasStyleClass(style_class) ? 1 : 0;
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				found += count_by_style_class(container->widget(i), style_class);
			}
		}
		return found;
	}

	Wt::WWidget* find_by_style_class(Wt::WWidget* widget, const std::string& style_class)
	{
		if(widget->hasStyleClass(style_class))
		{
			return widget;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_by_style_class(container->widget(i), style_class))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	section_entry members_gate_section()
	{
		section_entry section;
		section.type    = "members_gate";
		section.heading = "Members";
		return section;
	}

	// Configured (so the email panel actually renders — see
	// members_section.cpp's build_email_panel gate on m_mail.configured())
	// but pointed at a host nothing listens on, so nothing in this file
	// waits on a real network. The same 127.0.0.1:1 every other mail test in
	// this codebase uses (see tests/test_mail_service.cpp) for the identical
	// reason: connect() fails immediately rather than hanging on a timeout.
	mail::config configured_unreachable_mail_cfg()
	{
		mail::config cfg;
		cfg.smtp_host    = "127.0.0.1";
		cfg.smtp_port    = 1;
		cfg.from_address = "site@example.org";
		return cfg;
	}

	long long make_signed_up_user(auth::user_db&     db,
	                              const std::string& username,
	                              auth::role         user_role,
	                              const std::string& password)
	{
		const auto created = db.create_user(username, username, user_role, auth::actor::system());
		REQUIRE(created.has_value());
		REQUIRE(db.redeem_claim(created->claim_token, password).error == auth::claim_error::none);
		return created->user_id;
	}

	// An account with a CONFIRMED address — the only state a password reset
	// may ever act on. The same three steps tests/test_password_reset.cpp's
	// own fixture takes, because begin_password_reset() judges exactly this:
	// set the address, mint a verification token, redeem it.
	long long make_confirmed_member(auth::user_db&     db,
	                                const std::string& username,
	                                const std::string& password,
	                                const std::string& address)
	{
		const auto id = make_signed_up_user(db, username, auth::role::mentor, password);
		REQUIRE(db.set_email(id, address, auth::actor::user(id)) == auth::email_error::none);
		const auto token = db.mint_verification_token(id, auth::actor::user(id), address);
		REQUIRE(token.has_value());
		REQUIRE(db.redeem_verification(*token));
		return id;
	}

	// Types into a rendered field. The widget only exposes ids, not the
	// form_field handles it built them from, so tests reach controls the
	// same way a screen reader or the DOM would: by id.
	void type_into(Wt::WWidget* root, const std::string& id, const std::string& text)
	{
		auto* const control = dynamic_cast<Wt::WLineEdit*>(find_by_id(root, id));
		REQUIRE(control != nullptr);
		control->setText(Wt::WString::fromUTF8(text));
	}

	// Fires the connected click handler exactly as Task 12's tests do:
	// WTestEnvironment gives the click handlers something to run against
	// without a real browser round trip.
	//
	// Tried by id first, then by style class: the sign-in and task-preference
	// buttons this was written for carry no id and are found by their style
	// class ("button-primary", "task-preferences-save"), while the email
	// panel's buttons carry a real id ("email-save", "email-remove") the way
	// its other controls do. One helper covers both rather than forking a
	// second copy for the new panel.
	void click(Wt::WWidget* root, const std::string& id_or_style_class)
	{
		auto* button = dynamic_cast<Wt::WPushButton*>(find_by_id(root, id_or_style_class));
		if(button == nullptr)
		{
			button = dynamic_cast<Wt::WPushButton*>(find_by_style_class(root, id_or_style_class));
		}
		REQUIRE(button != nullptr);
		button->clicked().emit(Wt::WMouseEvent{});
	}

	// A select or checkbox changed, as the browser reports it with
	// JavaScript: each one's changed() saves its whole card. WTestEnvironment
	// is Ajax by default, so this is the scripted path; a test of the
	// no-JavaScript Save sets env.setAjax(false) and clicks it instead.
	void change(Wt::WWidget* root, const std::string& id)
	{
		auto* const control = dynamic_cast<Wt::WFormWidget*>(find_by_id(root, id));
		REQUIRE(control != nullptr);
		control->changed().emit();
	}

	// Presses Enter in a field, exactly as a member does after typing their
	// password. WFormWidget::enterPressed() is the signal a browser raises for
	// that key; emitting it here is the same seam click() above uses for the
	// button, and the only way to exercise it without a real browser.
	void press_enter(Wt::WWidget* root, const std::string& id)
	{
		auto* const control = dynamic_cast<Wt::WFormWidget*>(find_by_id(root, id));
		REQUIRE(control != nullptr);
		control->enterPressed().emit();
	}

	std::string summary_text(Wt::WWidget* root)
	{
		auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(root, "signin-summary"));
		REQUIRE(summary != nullptr);
		return summary->text().toUTF8();
	}

	// Same idea as summary_text, generalised to an arbitrary id: the email
	// panel has its own error summary ("email-summary"), and a second
	// hard-coded copy of summary_text for it would drift the moment one of
	// the two changes and not the other.
	std::string summary_of(Wt::WWidget* root, const std::string& id)
	{
		auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(root, id));
		REQUIRE(summary != nullptr);
		return summary->text().toUTF8();
	}

	// ── The digest-time control ───────────────────────────────────────────
	//
	// A WComboBox carries no per-option value attribute — Wt renders its
	// <option>s positionally — so these read the option TEXT and derive the
	// time it promises, rather than trusting the index table the widget
	// saves from. That is deliberate: it pins that the time a member READS
	// is the time that gets stored, which is exactly what an index/value
	// pairing drifting apart would break silently.
	//
	// The time an option's text promises, in either clock the member may
	// have chosen: "8:15 am" / "12:00 pm" (12-hour, the default) or "17:45"
	// (24-hour). -1 for anything else -- i.e. the "off" option.
	int minutes_of_option_text(const std::string& text)
	{
		const auto colon = text.find(':');
		if(colon == std::string::npos || colon == 0 || colon > 2 || text.size() < colon + 3)
		{
			return -1;
		}
		for(std::size_t i = 0; i < colon + 3; ++i)
		{
			if(i != colon && std::isdigit(static_cast<unsigned char>(text[i])) == 0)
			{
				return -1;
			}
		}
		int        hours   = std::stoi(text.substr(0, colon));
		const int  minutes = std::stoi(text.substr(colon + 1, 2));
		const auto rest    = text.substr(colon + 3);
		if(rest == " am" || rest == " pm")
		{
			if(hours < 1 || hours > 12)
			{
				return -1;
			}
			hours = (hours % 12) + (rest == " pm" ? 12 : 0);
		}
		else if(!rest.empty())
		{
			return -1;
		}
		return (hours * 60) + minutes;
	}

	Wt::WComboBox* combo_box(Wt::WWidget* root, const std::string& id)
	{
		auto* const box = dynamic_cast<Wt::WComboBox*>(find_by_id(root, id));
		REQUIRE(box != nullptr);
		return box;
	}

	std::vector<int> option_minutes_of(Wt::WWidget* root, const std::string& id)
	{
		auto* const      box = combo_box(root, id);
		std::vector<int> minutes;
		for(int i = 0; i < box->count(); ++i)
		{
			minutes.push_back(minutes_of_option_text(box->itemText(i).toUTF8()));
		}
		return minutes;
	}

	int selected_minutes_of(Wt::WWidget* root, const std::string& id)
	{
		auto* const box = combo_box(root, id);
		REQUIRE(box->currentIndex() >= 0);
		return minutes_of_option_text(box->currentText().toUTF8());
	}

	// Chooses the option whose TEXT promises this many minutes past
	// midnight; -1 picks the "off" option. Fails loudly rather than
	// silently leaving the previous selection if no such option exists.
	void select_minutes(Wt::WWidget* root, const std::string& id, int minutes)
	{
		const auto offered = option_minutes_of(root, id);
		const auto found   = std::find(offered.begin(), offered.end(), minutes);
		INFO("no option offers " << minutes << " minutes past midnight");
		REQUIRE(found != offered.end());
		combo_box(root, id)->setCurrentIndex(static_cast<int>(std::distance(offered.begin(), found)));
	}

	// Everything make_members_section needs, held together so the panel can
	// be rendered MORE THAN ONCE against the same store. Every test above
	// renders once and declares its dependencies inline; a saved preference
	// can only be judged on the next render, which needs the store to
	// outlive the first widget.
	// The three states build_task_preferences distinguishes. `confirmed` is
	// the default because it is the only one in which the digest control is
	// offered plainly, and every case in this file that is about the control
	// itself rather than about its absence wants that.
	enum class digest_mail_state
	{
		confirmed,   // mail configured, and this member's address proved
		unconfirmed, // mail configured, but no confirmed address
		unconfigured // no SMTP host at all
	};

	struct board_member_fixture
	{
		auth::user_db         db{":memory:"};
		contact::rate_limiter ip_limiter{100};
		contact::rate_limiter username_limiter{10};
		contact::rate_limiter email_limiter{5};
		contact::rate_limiter reset_limiter{5};
		tasks::task_db        tasks_store{":memory:"};
		// Both of these are in the init list rather than inline: mail::service
		// copies the config in its constructor, so a fixture body that changed
		// mail_cfg afterwards would leave the service configured differently
		// from the config the tests read.
		mail::config          mail_cfg;
		mail::service         mail_service;
		auth::session_data    session;
		long long             user_id{0};

		// A Student cannot hold an address, so `confirmed` is never asked
		// for one.
		explicit board_member_fixture(digest_mail_state state = digest_mail_state::confirmed,
		                              auth::role        role  = auth::role::mentor):
		  mail_cfg{state == digest_mail_state::unconfigured ? mail::config{}
		                                                    : configured_unreachable_mail_cfg()},
		  mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"}
		{
			user_id = make_signed_up_user(db, "alice", role, "a-fine-passphrase");
			if(state == digest_mail_state::confirmed)
			{
				// The whole dance, because verified_email() — which is what
				// build_task_preferences asks — answers for nothing less.
				REQUIRE(db.set_email(user_id, "alice@example.org", auth::actor::user(user_id)) == auth::email_error::none);
				const auto token = db.mint_verification_token(user_id, auth::actor::user(user_id), "alice@example.org");
				REQUIRE(token.has_value());
				REQUIRE(db.redeem_verification(*token));
			}
			REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
			// A real sign-in behind the session, as members_section's own
			// sign-in makes: every card save re-checks it.
			raw_token = db.create_session_token(session);
		}

		std::string raw_token;

		std::unique_ptr<Wt::WWidget> render(std::function<void()> on_display_prefs_saved = {},
		                                    std::function<void()> on_signed_out          = {})
		{
			return make_members_section(members_gate_section(), db, session, ip_limiter,
			                            username_limiter, email_limiter, reset_limiter,
			                            "203.0.113.10", [](const std::string&) {}, [] {}, tasks_store,
			                            mail_service, "https://northtownrobotics.com",
			                            std::move(on_display_prefs_saved), {}, std::move(on_signed_out));
		}
	};
} // namespace

TEST_CASE("signed out, the gate renders a sign-in form and no account panel")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	REQUIRE(find_by_id(widget.get(), "signin-username") != nullptr);
	REQUIRE(find_by_id(widget.get(), "signin-password") != nullptr);
	CHECK(find_by_style_class(widget.get(), "account-panel") == nullptr);
	CHECK(widget->hasStyleClass("form-page"));
}

TEST_CASE("the signed-out gate puts focus in the username field")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	auto* const username = find_by_id(widget.get(), "signin-username");
	REQUIRE(username != nullptr);
	CHECK(username->hasFocus());
}

TEST_CASE("the password field is a password input, not a text input")
{
	// A text input here would show the password on screen and offer it to a
	// password manager as a username.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	// WPasswordEdit, not WLineEdit::setEchoMode: Wt 4.13 deprecates the
	// latter, and the Docker build prints that warning for every call site.
	auto* const password = dynamic_cast<Wt::WPasswordEdit*>(find_by_id(widget.get(), "signin-password"));
	REQUIRE(password != nullptr);
	const auto input = input_element(render(*widget), "signin-password");
	REQUIRE_FALSE(input.empty());
	CHECK(input.find(R"(type="password")") != std::string::npos);
	CHECK(input.find(R"(required="required")") != std::string::npos);
	// No Wt validator tooltip: required-ness is reported by this project's
	// own error element, not by a second, competing message from Wt. Wt
	// leaves an empty title="" behind, which says nothing to anyone.
	INFO(input);
	const auto title = input.find(R"(title=")");
	CHECK((title == std::string::npos || input.compare(title, 8, R"(title="")") == 0));
	CHECK(password->attributeValue("autocomplete").toUTF8() == "current-password");
}

TEST_CASE("both sign-in controls have real labels bound to them")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	for(const auto* const id: {"signin-username", "signin-password"})
	{
		auto* const control = dynamic_cast<Wt::WFormWidget*>(find_by_id(widget.get(), id));
		INFO("control: " << id);
		REQUIRE(control != nullptr);
		// setBuddy() is what emits <label for=...>. Without it the label is
		// decorative text and the control is unlabelled to a screen reader.
		REQUIRE(control->label() != nullptr);
		CHECK_FALSE(control->label()->text().toUTF8().empty());
		CHECK(control->attributeValue("aria-describedby").toUTF8() == std::string{id} + "-error");
	}
}

TEST_CASE("signed in, the gate renders the account panel and no sign-in form")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	REQUIRE(find_by_style_class(widget.get(), "account-panel") != nullptr);
	CHECK(find_by_id(widget.get(), "signin-username") == nullptr);
	CHECK(find_by_id(widget.get(), "signin-password") == nullptr);
	CHECK_FALSE(widget->hasStyleClass("form-page"));
}

TEST_CASE("a display name containing markup survives verbatim in the account panel")
{
	// WText defaults to XHTML format; if setText() runs before
	// setTextFormat(Plain), a display name is parsed and passed through Wt's
	// XSS filter while still in XHTML mode, silently dropping anything the
	// filter treats as a script vector. Format must be set first so the raw,
	// person-typed string is never interpreted as markup at all. A dangerous
	// name is the only content that makes the two orderings observably
	// differ — content the filter leaves alone round-trips unchanged either
	// way, so this is deliberately not a plain "<b>" example.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const std::string dangerous_name = "Reyes<script>alert(1)</script>";
	const auto        created        = db.create_user("alice", dangerous_name, auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	REQUIRE(db.redeem_claim(created->claim_token, "a-fine-passphrase").error == auth::claim_error::none);

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it
	REQUIRE(session.display_name == dangerous_name);

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	auto* const who = dynamic_cast<Wt::WText*>(find_by_style_class(widget.get(), "account-identity"));
	REQUIRE(who != nullptr);
	CHECK(who->text().toUTF8() == dangerous_name);
}

TEST_CASE("the account panel lists sign-in methods")
{
	// A list of exactly one row today: "Password — set". It is deliberately a
	// list, because that is where "Remove password" and "Link Google account"
	// appear later — so that work adds a row rather than redesigning the panel.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	REQUIRE(find_by_style_class(widget.get(), "signin-methods") != nullptr);
}

TEST_CASE("the account panel's sign-in methods heading is an h2, not an h3")
{
	// A real regression axe caught during sub-project 2 review (see
	// docs/known-issues.md), and until now the only thing standing between a
	// revert and shipping it again was a full Playwright run. In production
	// section.heading is always empty for members_gate (content/pages.json —
	// the page's own <h1> already says "Members"), so nothing renders an h2
	// above "Sign-in methods" in the signed-in panel; an h3 there skips a
	// level, and a screen reader's heading list is the document outline. This
	// test's own members_gate_section() helper gives the section a non-empty
	// heading (so the top-level h2 renders too), which is fine: the property
	// pinned here is that no <h3> appears anywhere in the signed-in render,
	// not that exactly one h2 does.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	const auto html = render(*widget);
	CHECK(html.find("<h2") != std::string::npos);
	CHECK(html.find("<h3") == std::string::npos);
}

TEST_CASE("removing a password is never offered while it is the only credential")
{
	// The panel asks user_db::can_remove_credential() rather than deciding
	// for itself, so the day a second sign-in method makes removal legal, the
	// button appears without this widget changing.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	CHECK(find_by_style_class(widget.get(), "remove-credential") == nullptr);
}

TEST_CASE("an administer_site holder gets Site admin and not Manage accounts, and nobody gets the list")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");
	make_signed_up_user(db, "coach", auth::role::coach, "another-passphrase");

	// A rendering bug here is an authorization bug, which is why this is
	// pinned at the widget level rather than left to the e2e suite.
	auth::session_data student;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", student));
	db.create_session_token(student); // a real sign-in: card saves re-check it
	const auto student_view = make_members_section(
	  members_gate_section(), db, student, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");
	CHECK(find_by_style_class(student_view.get(), "account-manage") == nullptr);
	CHECK(find_by_style_class(student_view.get(), "account-site-admin") == nullptr);
	CHECK(find_by_style_class(student_view.get(), "user-admin") == nullptr);

	auth::session_data coach;
	REQUIRE(db.authenticate("coach", "another-passphrase", coach));
	db.create_session_token(coach); // a real sign-in: card saves re-check it
	REQUIRE(auth::can(coach.capabilities, auth::capability::administer_site));
	REQUIRE(auth::can(coach.capabilities, auth::capability::manage_users));
	const auto coach_view = make_members_section(
	  members_gate_section(), db, coach, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");
	// The list is /admin/accounts; My account only links to the admin, whose
	// Accounts tab reaches it, so there is no second link beside it.
	CHECK(find_by_style_class(coach_view.get(), "user-admin") == nullptr);
	CHECK(find_by_style_class(coach_view.get(), "account-manage") == nullptr);
	auto* const site = dynamic_cast<Wt::WAnchor*>(find_by_style_class(coach_view.get(), "account-site-admin"));
	REQUIRE(site != nullptr);
	CHECK(site->text().toUTF8() == "Site admin");
	INFO(site->link().url());
	// bookmarkUrl is relative in the test environment: "admin".
	CHECK(site->link().url().ends_with("admin"));
	CHECK(site->link().type() == Wt::LinkType::Url);
}

TEST_CASE("Sign out sits in a group of its own, apart from Site admin")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "coach", auth::role::coach, "another-passphrase");

	auth::session_data coach;
	REQUIRE(db.authenticate("coach", "another-passphrase", coach));
	db.create_session_token(coach);
	const auto view = make_members_section(
	  members_gate_section(), db, coach, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");
	auto* const site     = find_by_style_class(view.get(), "account-site-admin");
	auto* const sign_out = find_by_style_class(view.get(), "account-sign-out");
	REQUIRE(site != nullptr);
	REQUIRE(sign_out != nullptr);
	REQUIRE(site->parent() != nullptr);
	REQUIRE(sign_out->parent() != nullptr);
	CHECK(site->parent()->hasStyleClass("account-actions"));
	CHECK(sign_out->parent()->hasStyleClass("account-sign-out-group"));
}

TEST_CASE("a session holding manage_users without administer_site gets Manage accounts and not Site admin")
{
	// No role holds this pair today, so the session is built by hand: the
	// links follow capabilities, never the role.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	auth::session_data session;
	session.logged_in    = true;
	session.user_id      = 1;
	session.username     = "clerk";
	session.display_name = "Clerk";
	session.user_role    = auth::role::student;
	session.capabilities = auth::to_set(auth::capability::manage_users);
	// A real sign-in behind it: every card save re-checks it.
	db.create_session_token(session);

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	CHECK(find_by_style_class(widget.get(), "account-site-admin") == nullptr);
	auto* const manage = dynamic_cast<Wt::WAnchor*>(find_by_style_class(widget.get(), "account-manage"));
	REQUIRE(manage != nullptr);
	CHECK(manage->text().toUTF8() == "Manage accounts");
	INFO(manage->link().url());
	CHECK(manage->link().url().ends_with("admin/accounts"));
}

TEST_CASE("a mentor sees no Manage accounts link")
{
	// Mentors deliberately hold nothing. This is the rendering half of that
	// decision — the capability table alone would not catch a widget that
	// checked the role directly.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "mentor", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("mentor", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	CHECK(find_by_style_class(widget.get(), "account-manage") == nullptr);
	CHECK(find_by_style_class(widget.get(), "account-site-admin") == nullptr);
}

TEST_CASE("a session holding no capabilities sees no Manage accounts link, even with the coach role")
{
	// The "the admin user list appears only for a session holding
	// manage_users" case above proves nothing on its own: capabilities_for()
	// always grants manage_users to a coach, so a widget that checked
	// `user_role == role::coach || user_role == role::admin` directly would
	// pass every case in this file identically to one that checks
	// capabilities. Hand-building a session with the role set but the
	// capability cleared is the only way from out here to tell those two
	// implementations apart, which is what "checked the role directly"
	// actually means.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	auth::session_data session;
	session.logged_in    = true;
	session.user_id      = 1;
	session.username     = "coach";
	session.display_name = "Coach";
	session.user_role    = auth::role::coach;
	session.capabilities = 0; // deliberately cleared, unlike a real coach session
	// A real sign-in behind it: every card save re-checks it.
	db.create_session_token(session);

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	CHECK(find_by_style_class(widget.get(), "account-manage") == nullptr);
	CHECK(find_by_style_class(widget.get(), "account-site-admin") == nullptr);
}

TEST_CASE("the sign-in form has an error summary that starts hidden")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	auto* const summary = find_by_id(widget.get(), "signin-summary");
	REQUIRE(summary != nullptr);
	CHECK(summary->attributeValue("role").toUTF8() == "alert");
	CHECK(summary->attributeValue("tabindex").toUTF8() == "-1");
	CHECK(summary->isHidden());
}

TEST_CASE("the gate is not a nested form element")
{
	// Wt's progressive-bootstrap fallback already wraps the page body in one
	// <form>. A second, nested one is invalid HTML, silently dropped by the
	// parser, and it desyncs the DOM from what Wt's bootstrap script expects
	// — which breaks every click handler on the page, not just this one.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	auto* const form = find_by_style_class(widget.get(), "members-form");
	REQUIRE(form != nullptr);
	auto* const container = dynamic_cast<Wt::WContainerWidget*>(form);
	REQUIRE(container != nullptr);
	CHECK(container->htmlTagName() != "form");
}

// ── Click handler behaviour ──────────────────────────────────────────────
//
// Everything above only constructs the widget; nothing exercises the
// clicked() handler that actually decides whether someone gets in. The two
// properties the members-gate commit advertises — one message for every
// failure cause, and per-IP-plus-per-username limiting — are asserted here.

TEST_CASE("every sign-in failure cause produces the identical message")
{
	// Unknown user, wrong password, unclaimed account, and a spent rate
	// limit are different causes, but a screen reader user (and an
	// attacker) must not be able to tell them apart. Each scenario below
	// runs against its own fresh db/session/limiters so one cause cannot
	// contaminate the next.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	std::string unknown_user_message;
	{
		auth::user_db         db{":memory:"};
		auth::session_data    session;
		contact::rate_limiter ip_limiter{100};
		contact::rate_limiter username_limiter{10};
		contact::rate_limiter email_limiter{5};
		contact::rate_limiter reset_limiter{5};
		tasks::task_db         tasks_store{":memory:"};
		mail::config           mail_cfg;
		mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
		const auto            widget = make_members_section(
		  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
		  tasks_store, mail_service, "https://northtownrobotics.com");
		type_into(widget.get(), "signin-username", "ghost");
		type_into(widget.get(), "signin-password", "does-not-matter");
		click(widget.get(), "button-primary");
		unknown_user_message = summary_text(widget.get());
	}

	std::string wrong_password_message;
	{
		auth::user_db         db{":memory:"};
		contact::rate_limiter ip_limiter{100};
		contact::rate_limiter username_limiter{10};
		contact::rate_limiter email_limiter{5};
		contact::rate_limiter reset_limiter{5};
		tasks::task_db         tasks_store{":memory:"};
		mail::config           mail_cfg;
		mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
		make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");
		auth::session_data session;
		const auto          widget = make_members_section(
		  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.11", [](const std::string&) {}, [] {},
		  tasks_store, mail_service, "https://northtownrobotics.com");
		type_into(widget.get(), "signin-username", "alice");
		type_into(widget.get(), "signin-password", "not-the-right-passphrase");
		click(widget.get(), "button-primary");
		wrong_password_message = summary_text(widget.get());
	}

	std::string unclaimed_account_message;
	{
		auth::user_db db{":memory:"};
		// Created but never claimed: has_password is false.
		REQUIRE(db.create_user("bob", "Bob", auth::role::student, auth::actor::system()).has_value());
		contact::rate_limiter ip_limiter{100};
		contact::rate_limiter username_limiter{10};
		contact::rate_limiter email_limiter{5};
		contact::rate_limiter reset_limiter{5};
		tasks::task_db         tasks_store{":memory:"};
		mail::config           mail_cfg;
		mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
		auth::session_data    session;
		const auto            widget = make_members_section(
		  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.12", [](const std::string&) {}, [] {},
		  tasks_store, mail_service, "https://northtownrobotics.com");
		type_into(widget.get(), "signin-username", "bob");
		type_into(widget.get(), "signin-password", "anything-at-all");
		click(widget.get(), "button-primary");
		unclaimed_account_message = summary_text(widget.get());
	}

	std::string rate_limited_message;
	{
		auth::user_db         db{":memory:"};
		contact::rate_limiter ip_limiter{1}; // spent by the first click below
		contact::rate_limiter username_limiter{10};
		contact::rate_limiter email_limiter{5};
		contact::rate_limiter reset_limiter{5};
		tasks::task_db         tasks_store{":memory:"};
		mail::config           mail_cfg;
		mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
		make_signed_up_user(db, "carol", auth::role::mentor, "a-fine-passphrase");
		auth::session_data session;
		const auto          widget = make_members_section(
		  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.13", [](const std::string&) {}, [] {},
		  tasks_store, mail_service, "https://northtownrobotics.com");
		type_into(widget.get(), "signin-username", "carol");
		type_into(widget.get(), "signin-password", "wrong-on-purpose");
		click(widget.get(), "button-primary"); // spends the one allowed ip attempt
		type_into(widget.get(), "signin-username", "carol");
		type_into(widget.get(), "signin-password", "a-fine-passphrase"); // correct, but blocked
		click(widget.get(), "button-primary");
		rate_limited_message = summary_text(widget.get());
		// Confirms the limiter, not the password, is what failed this click.
		CHECK(find_by_style_class(widget.get(), "account-panel") == nullptr);
	}

	CHECK_FALSE(unknown_user_message.empty());
	CHECK(unknown_user_message == wrong_password_message);
	CHECK(unknown_user_message == unclaimed_account_message);
	CHECK(unknown_user_message == rate_limited_message);
}

TEST_CASE("a successful sign-in swaps to the account panel and populates the session")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	std::string        received_token;
	const auto          widget = make_members_section(
	  members_gate_section(),
	  db,
	  session,
	  ip_limiter,
	  username_limiter,
	  email_limiter,
	  reset_limiter,
	  "203.0.113.10",
	  [&](const std::string& token) { received_token = token; },
	  [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(widget.get(), "signin-username", "alice");
	type_into(widget.get(), "signin-password", "a-fine-passphrase");
	click(widget.get(), "button-primary");

	CHECK(find_by_style_class(widget.get(), "account-panel") != nullptr);
	CHECK(find_by_id(widget.get(), "signin-username") == nullptr);
	CHECK(session.logged_in);
	CHECK(session.username == "alice");
	CHECK_FALSE(received_token.empty());
}

TEST_CASE("signing out clears the session and returns the sign-in form")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	bool       signed_out_called = false;
	const auto widget            = make_members_section(
	  members_gate_section(),
	  db,
	  session,
	  ip_limiter,
	  username_limiter,
	  email_limiter,
	  reset_limiter,
	  "203.0.113.10",
	  [](const std::string&) {},
	  [&] { signed_out_called = true; },
	  tasks_store, mail_service, "https://northtownrobotics.com");

	REQUIRE(find_by_style_class(widget.get(), "account-panel") != nullptr);
	click(widget.get(), "account-sign-out");

	CHECK(signed_out_called);
	CHECK_FALSE(session.logged_in);
	CHECK(find_by_style_class(widget.get(), "account-panel") == nullptr);
	CHECK(find_by_id(widget.get(), "signin-username") != nullptr);
}

TEST_CASE("focus lands on the error summary after a failed sign-in attempt")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(widget.get(), "signin-username", "ghost");
	type_into(widget.get(), "signin-password", "does-not-matter");
	click(widget.get(), "button-primary");

	auto* const summary = find_by_id(widget.get(), "signin-summary");
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isHidden());
	CHECK(summary->hasFocus());
}

TEST_CASE("the per-IP limiter blocks a further attempt from the same address")
{
	// A cap of 1 means one allowed attempt total for this address, then the
	// limiter refuses forever (within the hour). The second click below uses
	// the CORRECT password — if it still fails, something other than a wrong
	// password stopped it, which is the ip limiter.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{1};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	const auto          widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(widget.get(), "signin-username", "alice");
	type_into(widget.get(), "signin-password", "wrong-on-purpose");
	click(widget.get(), "button-primary"); // spends the one allowed ip attempt

	type_into(widget.get(), "signin-username", "alice");
	type_into(widget.get(), "signin-password", "a-fine-passphrase"); // correct this time
	click(widget.get(), "button-primary");

	CHECK_FALSE(session.logged_in);
	CHECK(find_by_style_class(widget.get(), "account-panel") == nullptr);
}

TEST_CASE("the per-username limiter blocks a further attempt from a different address")
{
	// Two widgets sharing the same limiter pair but different source_ip
	// values, standing in for two different sign-in attempts from two
	// addresses. If the second widget's CORRECT-password attempt still
	// fails, the shared per-username key blocked it — proving the cap
	// follows the account, not the address.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{1};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data first_session;
	const auto          first_widget = make_members_section(
	  members_gate_section(), db, first_session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");
	type_into(first_widget.get(), "signin-username", "alice");
	type_into(first_widget.get(), "signin-password", "wrong-on-purpose");
	click(first_widget.get(), "button-primary"); // spends the one allowed username attempt

	auth::session_data second_session;
	const auto          second_widget = make_members_section(
	  members_gate_section(), db, second_session, ip_limiter, username_limiter, email_limiter, reset_limiter, "198.51.100.20", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");
	type_into(second_widget.get(), "signin-username", "alice");
	type_into(second_widget.get(), "signin-password", "a-fine-passphrase"); // correct, different address

	click(second_widget.get(), "button-primary");

	CHECK_FALSE(second_session.logged_in);
	CHECK(find_by_style_class(second_widget.get(), "account-panel") == nullptr);
}

TEST_CASE("a click with both fields blank does not spend either limiter's budget")
{
	// contact_form_section.cpp establishes the pattern: validate before
	// consulting the limiter. A cap of 1 on each limiter means a single
	// genuine attempt is still available after any number of blank clicks.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{1};
	contact::rate_limiter username_limiter{1};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	const auto          widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	// Three blank clicks. None of these should touch the limiters.
	for(int i = 0; i < 3; ++i)
	{
		click(widget.get(), "button-primary");
	}

	type_into(widget.get(), "signin-username", "alice");
	type_into(widget.get(), "signin-password", "a-fine-passphrase");
	click(widget.get(), "button-primary");

	CHECK(session.logged_in);
	CHECK(find_by_style_class(widget.get(), "account-panel") != nullptr);
}

// The account list and its controls moved to /admin/accounts: their tests
// are tests/test_account_manage.cpp and tests/test_accounts_view.cpp.

// ── Task 12: task board preferences on the account panel ───────────────────

TEST_CASE("a board user sees the task preferences section")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	CHECK(find_by_style_class(widget.get(), "task-preferences") != nullptr);
}

TEST_CASE("a parent account sees no task preferences section")
{
	// parent holds no use_task_board (see capabilities_for()). This must be
	// a real capability check, not a role comparison — the "a session
	// holding no capabilities sees no admin list, even with the coach role"
	// case above establishes why that distinction matters and how to test
	// for it; a plain role check would also happen to pass this test, since
	// parent is the one role capabilities_for() grants nothing at all, so
	// the mutation-check step is what actually proves the gate is real here.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "pat", auth::role::parent, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("pat", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	CHECK(find_by_style_class(widget.get(), "task-preferences") == nullptr);
}

TEST_CASE("both task preferences default to checked")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	// A fresh store: no task_user_prefs row exists for this user yet, so
	// prefs_for()'s all-permissive defaults are what the checkboxes must
	// show.
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	auto* const assign_box = dynamic_cast<Wt::WCheckBox*>(find_by_id(widget.get(), "task-pref-watch-on-assign"));
	auto* const create_box = dynamic_cast<Wt::WCheckBox*>(find_by_id(widget.get(), "task-pref-watch-on-create"));
	REQUIRE(assign_box != nullptr);
	REQUIRE(create_box != nullptr);
	CHECK(assign_box->isChecked());
	CHECK(create_box->isChecked());
}

TEST_CASE("saving a task preference persists it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	const auto             user_id = make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	auto* const assign_box = dynamic_cast<Wt::WCheckBox*>(find_by_id(widget.get(), "task-pref-watch-on-assign"));
	REQUIRE(assign_box != nullptr);
	assign_box->setChecked(false);

	change(widget.get(), "task-pref-watch-on-assign");

	// Asserted through prefs_for(), not widget state: that is the only
	// thing a save is for.
	const auto saved = tasks_store.prefs_for(user_id);
	CHECK_FALSE(saved.watch_on_assign);
	CHECK(saved.watch_on_create);

	// A second save must still leave exactly one row — set_prefs() updates
	// an existing row rather than adding another.
	auto* const create_box = dynamic_cast<Wt::WCheckBox*>(find_by_id(widget.get(), "task-pref-watch-on-create"));
	REQUIRE(create_box != nullptr);
	create_box->setChecked(false);
	change(widget.get(), "task-pref-watch-on-create");

	const auto saved_again = tasks_store.prefs_for(user_id);
	CHECK_FALSE(saved_again.watch_on_assign);
	CHECK_FALSE(saved_again.watch_on_create);
}

TEST_CASE("the task preferences section has a heading and both checkboxes have real labels")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	auto* const section = find_by_style_class(widget.get(), "task-preferences");
	REQUIRE(section != nullptr);
	const auto html = render(*section);
	CHECK(html.find("<h2") != std::string::npos);

	for(const auto* const id: {"task-pref-watch-on-assign", "task-pref-watch-on-create"})
	{
		auto* const control = dynamic_cast<Wt::WFormWidget*>(find_by_id(widget.get(), id));
		INFO("control: " << id);
		REQUIRE(control != nullptr);
		// setBuddy() is what emits <label for=...>; without it a screen
		// reader has no name for the control at all.
		REQUIRE(control->label() != nullptr);
		CHECK_FALSE(control->label()->text().toUTF8().empty());
	}
}

// ── Part D: the digest-time control ────────────────────────────────────────

TEST_CASE("the preferences panel offers a digest time")
{
	// A real <select> with a real label: this page is rendered under axe
	// with zero exclusions, signed out and signed in, and an unlabelled
	// control fails there and nowhere in ctest.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture;
	const auto           widget = fixture.render();

	auto* const control = dynamic_cast<Wt::WFormWidget*>(find_by_id(widget.get(), "task-pref-digest-at"));
	REQUIRE(control != nullptr);
	CHECK(dynamic_cast<Wt::WComboBox*>(control) != nullptr);
	// setBuddy() is what emits <label for=...>; without it the label is
	// decorative text and the control has no name at all.
	REQUIRE(control->label() != nullptr);
	CHECK_FALSE(control->label()->text().toUTF8().empty());
}

TEST_CASE("the digest is off until a member chooses a time")
{
	// Nobody is opted in to mail they did not ask for. A fresh store has no
	// task_user_prefs row, so this is prefs_for()'s default arriving on
	// screen as the option a member lands on.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture;
	const auto           widget = fixture.render();

	CHECK(selected_minutes_of(widget.get(), "task-pref-digest-at") == -1);
}

TEST_CASE("choosing a time saves it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture;
	const auto           widget = fixture.render();

	select_minutes(widget.get(), "task-pref-digest-at", 8 * 60);
	change(widget.get(), "task-pref-digest-at");

	CHECK(fixture.tasks_store.prefs_for(fixture.user_id).digest_at_minutes == 480);
}

TEST_CASE("a negative combo index saves \"off\", not a crash")
{
	// WComboBox does not clamp below zero. setFormData() takes whatever
	// Utils::stoi() makes of the posted value, and makeCurrentIndexValid()
	// corrects only an index ABOVE count() - 1 or one that is exactly -1 — so
	// a posted "-5" reaches currentIndex() intact. Cast to std::size_t it is
	// enormous, and offered.at() then throws out of the click handler, which
	// ends the member's session with an internal error rather than saving
	// anything.
	//
	// setCurrentIndex(-5) reaches the identical state through the public API:
	// newIndex = min(-5, count() - 1) is -5, and makeCurrentIndexValid()
	// leaves it alone for the same reason it leaves a posted -5 alone. No
	// form-post seam is needed to reproduce it.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture;
	const auto           widget = fixture.render();

	auto* const box = combo_box(widget.get(), "task-pref-digest-at");
	box->setCurrentIndex(-5);
	REQUIRE(box->currentIndex() == -5); // the guard is guarding something real

	CHECK_NOTHROW(change(widget.get(), "task-pref-digest-at"));

	// Index 0 is "Don't email me". A nonsense value must not turn a daily
	// mail ON — the same reasoning the setCurrentIndex fallback in
	// members_section.cpp gives for an unrecognised STORED value.
	CHECK(fixture.tasks_store.prefs_for(fixture.user_id).digest_at_minutes == -1);
}

TEST_CASE("a saved time is what the panel shows on the next render")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture;

	tasks::user_prefs_entry next;
	next.digest_at_minutes = 18 * 60;
	fixture.tasks_store.set_prefs(fixture.user_id, next);

	const auto fresh = fixture.render();
	CHECK(selected_minutes_of(fresh.get(), "task-pref-digest-at") == 1080);
}

TEST_CASE("turning the digest off saves that too")
{
	// The off option must store -1, not 00:00 — a member who turns mail off
	// and is answered with a midnight digest has been ignored.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture;

	tasks::user_prefs_entry on;
	on.digest_at_minutes = 8 * 60;
	fixture.tasks_store.set_prefs(fixture.user_id, on);

	const auto widget = fixture.render();
	REQUIRE(selected_minutes_of(widget.get(), "task-pref-digest-at") == 480);

	select_minutes(widget.get(), "task-pref-digest-at", -1);
	change(widget.get(), "task-pref-digest-at");

	CHECK(fixture.tasks_store.prefs_for(fixture.user_id).digest_at_minutes == -1);
}

TEST_CASE("saving a digest time does not reset the watch checkboxes")
{
	// set_prefs() writes the WHOLE user_prefs_entry, so the Save handler
	// must fill in every field. A handler that forgot one would silently
	// turn that preference back to its struct default on the next save —
	// which is how the digest control could have quietly re-enabled two
	// notification settings a member had deliberately turned off.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture;

	tasks::user_prefs_entry off;
	off.watch_on_assign = false;
	off.watch_on_create = false;
	fixture.tasks_store.set_prefs(fixture.user_id, off);

	const auto fresh = fixture.render();
	select_minutes(fresh.get(), "task-pref-digest-at", 8 * 60);
	change(fresh.get(), "task-pref-digest-at");

	const auto after = fixture.tasks_store.prefs_for(fixture.user_id);
	CHECK(after.digest_at_minutes == 480);
	CHECK_FALSE(after.watch_on_assign);
	CHECK_FALSE(after.watch_on_create);
}

TEST_CASE("saving the watch checkboxes does not reset a chosen digest time")
{
	// The mirror of the case above, and the one that actually bit: before
	// this control existed the Save handler built a fresh
	// user_prefs_entry from the two checkboxes alone, so digest_at_minutes
	// took its -1 default and every save silently turned the digest off.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture;

	tasks::user_prefs_entry chosen;
	chosen.digest_at_minutes = 7 * 60;
	fixture.tasks_store.set_prefs(fixture.user_id, chosen);

	const auto  fresh      = fixture.render();
	auto* const assign_box = dynamic_cast<Wt::WCheckBox*>(find_by_id(fresh.get(), "task-pref-watch-on-assign"));
	REQUIRE(assign_box != nullptr);
	assign_box->setChecked(false);
	change(fresh.get(), "task-pref-watch-on-assign");

	const auto after = fixture.tasks_store.prefs_for(fixture.user_id);
	CHECK(after.digest_at_minutes == 420);
	CHECK_FALSE(after.watch_on_assign);
}

TEST_CASE("every offered time is on the quarter hour")
{
	// The mail loop's tick is every fifteen minutes; offering 07:03 would
	// promise a punctuality it cannot honour — that digest would simply
	// never fire.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture;
	const auto           widget = fixture.render();

	const auto offered = option_minutes_of(widget.get(), "task-pref-digest-at");
	// Exactly one "off" plus the whole day on the quarter hour: a shorter
	// list would silently drop hours a member could otherwise have picked.
	REQUIRE(offered.size() == static_cast<std::size_t>(((24 * 60) / 15) + 1));

	// minutes_of_option_text() answers -1 for BOTH "Don't email me" and any
	// option text it cannot parse, so the loop below would skip an
	// unparseable option rather than fail on it — a change from "HH:mm" to
	// "H:mm" would leave every hour before ten reading as -1 and this case
	// still green. Pinning that there is exactly one -1, and that it is the
	// first option, is what makes the skip below safe: everything the loop
	// skips is the off option and nothing else.
	CHECK(std::count(offered.begin(), offered.end(), -1) == 1);
	CHECK(offered.front() == -1);
	for(const auto minutes: offered)
	{
		if(minutes == -1)
		{
			continue;
		}
		INFO("offered minutes: " << minutes);
		CHECK(minutes % 15 == 0);
	}
}

TEST_CASE("with mail unconfigured, no digest control is offered at all")
{
	// The same rule build_email_panel follows, and for the same reason: with
	// no SMTP host no daily summary can ever be delivered, so a control that
	// silently stores a time nothing will ever act on is worse than no
	// control. No explanation either — a member who was never offered the
	// feature does not need to be told it exists.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture{digest_mail_state::unconfigured};
	const auto           widget = fixture.render();

	CHECK(find_by_id(widget.get(), "task-pref-digest-at") == nullptr);
	CHECK(find_by_id(widget.get(), "task-pref-digest-note") == nullptr);

	// The rest of the panel is untouched: the watch checkboxes drive the
	// in-app notification list and the badge, neither of which needs mail.
	REQUIRE(find_by_style_class(widget.get(), "task-preferences") != nullptr);
	CHECK(find_by_id(widget.get(), "task-pref-watch-on-assign") != nullptr);
	CHECK(find_by_id(widget.get(), "task-pref-watch-on-create") != nullptr);
	CHECK(render(*widget).find("Task board notifications") != std::string::npos);
	// The heading is still the h2 it was, and still the only heading level
	// this section contributes — /members is rendered under axe with zero
	// exclusions and a skipped level fails there and nowhere in ctest.
	CHECK(render(*widget).find("<h3") == std::string::npos);
}

TEST_CASE("with mail unconfigured, saving does not silently clear a stored digest time")
{
	// set_prefs writes the WHOLE row. With the control not rendered there is
	// no index to read, and a handler that let digest_at_minutes fall back to
	// its struct default would turn a member's chosen time off the first time
	// they touched a watch checkbox — and it would surface as "off" the
	// moment an operator finally configured SMTP.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture{digest_mail_state::unconfigured};

	tasks::user_prefs_entry chosen;
	chosen.digest_at_minutes = 7 * 60;
	fixture.tasks_store.set_prefs(fixture.user_id, chosen);

	const auto widget = fixture.render();
	REQUIRE(find_by_id(widget.get(), "task-pref-digest-at") == nullptr);

	auto* const assign = dynamic_cast<Wt::WCheckBox*>(find_by_id(widget.get(), "task-pref-watch-on-assign"));
	REQUIRE(assign != nullptr);
	assign->setChecked(false);
	change(widget.get(), "task-pref-watch-on-assign");

	const auto after = fixture.tasks_store.prefs_for(fixture.user_id);
	CHECK_FALSE(after.watch_on_assign);
	CHECK(after.digest_at_minutes == 7 * 60);
}

TEST_CASE("saving the task preferences does not clear show_read_notifications")
{
	// The same whole-row trap as the digest time above, for a field this
	// screen never shows: the notification list's "Show read" owns it, and a
	// My account save must carry the stored value through, including one set
	// after this card was rendered.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture{digest_mail_state::unconfigured};
	const auto           widget = fixture.render();

	auto shown                    = fixture.tasks_store.prefs_for(fixture.user_id);
	shown.show_read_notifications = true;
	fixture.tasks_store.set_prefs(fixture.user_id, shown);

	auto* const assign = dynamic_cast<Wt::WCheckBox*>(find_by_id(widget.get(), "task-pref-watch-on-assign"));
	REQUIRE(assign != nullptr);
	assign->setChecked(false);
	change(widget.get(), "task-pref-watch-on-assign");

	const auto after = fixture.tasks_store.prefs_for(fixture.user_id);
	CHECK_FALSE(after.watch_on_assign);
	CHECK(after.show_read_notifications);
}

TEST_CASE("with mail configured but no confirmed address, the control carries a note")
{
	// The opposite call from the unconfigured case above: this IS something
	// the member can act on, and the panel that lets them act on it is the
	// next one on the same page. So the control stays and says what it needs.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture{digest_mail_state::unconfirmed};
	const auto           widget = fixture.render();

	auto* const control = dynamic_cast<Wt::WComboBox*>(find_by_id(widget.get(), "task-pref-digest-at"));
	REQUIRE(control != nullptr);

	auto* const note = dynamic_cast<Wt::WText*>(find_by_id(widget.get(), "task-pref-digest-note"));
	REQUIRE(note != nullptr);
	CHECK_FALSE(note->text().toUTF8().empty());

	// Real markup tied to the control, not prose that merely sits near it:
	// aria-describedby is the only thing that makes a screen reader announce
	// this note when the select takes focus.
	CHECK(control->attributeValue("aria-describedby").toUTF8() == "task-pref-digest-note");
	CHECK(render(*widget).find("aria-describedby=\"task-pref-digest-note\"") != std::string::npos);

	// The label is still the control's name — the note describes, it does not
	// replace.
	REQUIRE(control->label() != nullptr);
	CHECK_FALSE(control->label()->text().toUTF8().empty());

	// And the heading order holds: the one h3 is the address controls',
	// under the Signing in card's h2.
	const auto html = render(*widget);
	REQUIRE(html.find("<h3") != std::string::npos);
	CHECK(html.find("<h3") > html.find("Signing in"));
}

TEST_CASE("with a confirmed address, the digest control carries no note")
{
	// Nothing is missing, so nothing is explained. The note appearing here
	// would be a permanent nag on the one member for whom the feature works.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture{digest_mail_state::confirmed};
	const auto           widget = fixture.render();

	REQUIRE(find_by_id(widget.get(), "task-pref-digest-at") != nullptr);
	CHECK(find_by_id(widget.get(), "task-pref-digest-note") == nullptr);

	auto* const control = dynamic_cast<Wt::WComboBox*>(find_by_id(widget.get(), "task-pref-digest-at"));
	REQUIRE(control != nullptr);
	CHECK(control->attributeValue("aria-describedby").toUTF8().empty());
}

TEST_CASE("an unconfirmed member may still choose a time, and it is stored")
{
	// The note explains; it does not disable. The preference is honoured the
	// moment the address is confirmed, and a control that refused the choice
	// would make the member confirm an address before they could discover
	// what it was for.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture fixture{digest_mail_state::unconfirmed};
	const auto           widget = fixture.render();

	select_minutes(widget.get(), "task-pref-digest-at", 8 * 60);
	change(widget.get(), "task-pref-digest-at");

	CHECK(fixture.tasks_store.prefs_for(fixture.user_id).digest_at_minutes == 480);
}

TEST_CASE("signing in in place shows the task preferences section without reconstruction")
{
	// The widget is built once, signed OUT — m_session.capabilities is 0 at
	// construction. build_signin_form()'s handler then assigns m_session in
	// place and calls rebuild() without ever reconstructing this widget. A
	// gate that read a value captured at construction (rather than
	// m_session.capabilities live) would still see the signed-out 0 here and
	// hide the section until a fresh page load — exactly the bug this test
	// exists to catch, matching the account panel's own manage_users gate,
	// which already reads m_session.capabilities for the same reason.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	const auto          widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
	  tasks_store, mail_service, "https://northtownrobotics.com");

	REQUIRE(find_by_style_class(widget.get(), "account-panel") == nullptr);

	type_into(widget.get(), "signin-username", "alice");
	type_into(widget.get(), "signin-password", "a-fine-passphrase");
	click(widget.get(), "button-primary");

	REQUIRE(session.logged_in);
	REQUIRE(find_by_style_class(widget.get(), "account-panel") != nullptr);
	CHECK(find_by_style_class(widget.get(), "task-preferences") != nullptr);
}

TEST_CASE("Enter submits the sign-in form from either field")
{
	// The most-used interaction on this site, and it did nothing: the form
	// connected the submit button's clicked() and never enterPressed(), so a
	// member who typed their password and pressed Enter — as habit and every
	// other site trains them to — got silence, with no clue that the button
	// was the only way through.
	//
	// Asserted against what the BUTTON produces rather than a literal message:
	// the claim is "Enter does what the button does", and pinning it to the
	// button's own result keeps the two from drifting apart. A failing sign-in
	// deliberately — a success navigates away from the form this test holds,
	// while a refusal is observable in place.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	const auto attempt = [](const std::string& how, const std::string& field) {
		auth::user_db         db{":memory:"};
		auth::session_data    session;
		contact::rate_limiter ip_limiter{100};
		contact::rate_limiter username_limiter{10};
		contact::rate_limiter email_limiter{5};
		contact::rate_limiter reset_limiter{5};
		tasks::task_db         tasks_store{":memory:"};
		mail::config           mail_cfg;
		mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
		const auto            widget = make_members_section(
		  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
		  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

		type_into(widget.get(), "signin-username", "ghost");
		type_into(widget.get(), "signin-password", "does-not-matter");

		if(how == "click")
		{
			click(widget.get(), "button-primary");
		}
		else
		{
			press_enter(widget.get(), field);
		}
		return summary_text(widget.get());
	};

	const auto by_click = attempt("click", "");
	// Not merely "the two agree" — two empty strings would agree too, and that
	// is precisely the bug: a form where nothing happens.
	REQUIRE_FALSE(by_click.empty());

	CHECK(attempt("enter", "signin-password") == by_click);
	CHECK(attempt("enter", "signin-username") == by_click);
}

TEST_CASE("a signed-in member with no address is offered one, without being nagged")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	// Configured (unreachable, so nothing here waits on a real send): with
	// mail unconfigured the panel is not offered at all — see "with mail
	// unconfigured, the email panel is not offered at all" below — so a
	// test about what the panel says has to run with mail actually
	// configured.
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto created = db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());

	auth::session_data session;
	session.logged_in   = true;
	session.user_id     = created->user_id;
	session.username    = "ada";
	session.display_name = "Ada";
	session.user_role   = auth::role::mentor;
	// A real sign-in behind it: every card save re-checks it.
	db.create_session_token(session);

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	const auto html = render(*widget);
	// The field exists...
	CHECK(find_by_id(widget.get(), "email-address") != nullptr);
	// ...and the copy says it is optional. Most members will never set one,
	// and a screen that implies they must is the thing this design refuses.
	CHECK(html.find("optional") != std::string::npos);
	// "No address" alone could mean a postal address.
	CHECK(html.find("No email address on this account.") != std::string::npos);
}

TEST_CASE("saving an address stores it unverified and reports that it is unconfirmed")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto created = db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());

	auth::session_data session;
	session.logged_in    = true;
	session.user_id      = created->user_id;
	session.username     = "ada";
	session.display_name = "Ada";
	session.user_role    = auth::role::mentor;
	// A real sign-in behind it: every card save re-checks it.
	db.create_session_token(session);

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(widget.get(), "email-address", "ada@example.org");
	click(widget.get(), "email-save");

	const auto state = db.email_for(created->user_id);
	CHECK(state.address == "ada@example.org");
	CHECK_FALSE(state.verified);

	// And the screen says so, rather than implying the address is live.
	const auto html = render(*widget);
	CHECK(html.find("not confirmed") != std::string::npos);
}

TEST_CASE("a malformed address is refused with a message and stores nothing")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto created = db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());

	auth::session_data session;
	session.logged_in    = true;
	session.user_id      = created->user_id;
	session.username     = "ada";
	session.display_name = "Ada";
	session.user_role    = auth::role::mentor;
	// A real sign-in behind it: every card save re-checks it.
	db.create_session_token(session);

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(widget.get(), "email-address", "not-an-address");
	click(widget.get(), "email-save");

	CHECK(db.email_for(created->user_id).address.empty());
	CHECK_FALSE(summary_of(widget.get(), "email-summary").empty());
}

TEST_CASE("a malformed address is refused without spending the email limiter's budget")
{
	// I3's other half: validate BEFORE consulting the limiter, the same
	// convention "a click with both fields blank does not spend either
	// limiter's budget" pins for sign-in. A cap of 1 means a single genuine
	// save is still available after any number of malformed attempts.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{1};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto created = db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());

	auth::session_data session;
	session.logged_in    = true;
	session.user_id      = created->user_id;
	session.username     = "ada";
	session.display_name = "Ada";
	session.user_role    = auth::role::mentor;
	// A real sign-in behind it: every card save re-checks it.
	db.create_session_token(session);

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	for(int i = 0; i < 3; ++i)
	{
		type_into(widget.get(), "email-address", "not-an-address");
		click(widget.get(), "email-save");
	}

	type_into(widget.get(), "email-address", "ada@example.org");
	click(widget.get(), "email-save");

	CHECK(db.email_for(created->user_id).address == "ada@example.org");
}

namespace
{
	// A signed-in member with an address, on a mail-configured site, and the
	// members_section's removal clock under the test's control.
	struct email_remove_fixture
	{
		auth::user_db         db{":memory:"};
		contact::rate_limiter ip_limiter{100};
		contact::rate_limiter username_limiter{10};
		contact::rate_limiter email_limiter{5};
		contact::rate_limiter reset_limiter{5};
		tasks::task_db        tasks_store{":memory:"};
		mail::config          mail_cfg = configured_unreachable_mail_cfg();
		mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
		auth::session_data    session;
		long long             user_id{0};
		std::string           raw_token;

		explicit email_remove_fixture(const std::string& address, bool confirmed = false)
		{
			const auto created = db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
			REQUIRE(created.has_value());
			user_id = created->user_id;
			REQUIRE(db.set_email(user_id, address, auth::actor::user(user_id)) == auth::email_error::none);
			if(confirmed)
			{
				const auto token = db.mint_verification_token(user_id, auth::actor::user(user_id), address);
				REQUIRE(token.has_value());
				REQUIRE(db.redeem_verification(*token));
			}
			session.logged_in    = true;
			session.user_id      = user_id;
			session.username     = "ada";
			session.display_name = "Ada";
			session.user_role    = auth::role::mentor;
			raw_token            = db.create_session_token(session);
		}

		std::unique_ptr<Wt::WWidget> render()
		{
			auto widget = make_members_section(members_gate_section(), db, session, ip_limiter, username_limiter,
			                                   email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {},
			                                   [] {}, tasks_store, mail_service, "https://northtownrobotics.com");
			auto* const section = dynamic_cast<members_section*>(widget.get());
			REQUIRE(section != nullptr);
			return widget;
		}

		std::string address() { return db.email_for(user_id).address; }
	};

	// The popup, My account's one confirmation.
	ui::modal_dialog* remove_dialog(Wt::WWidget* root)
	{
		auto* const dialog = dynamic_cast<ui::modal_dialog*>(find_by_id(root, "account-page-confirm"));
		REQUIRE(dialog != nullptr);
		return dialog;
	}

	// The first plain-text WText under `root` carrying `style`.
	const Wt::WText* text_with_class(const Wt::WWidget* root, const std::string& style)
	{
		if(const auto* const text = dynamic_cast<const Wt::WText*>(root); text != nullptr && text->hasStyleClass(style))
		{
			return text;
		}
		for(const auto* const child: root->children())
		{
			if(const auto* const found = text_with_class(child, style))
			{
				return found;
			}
		}
		return nullptr;
	}

	// The question and its explanation, as one sentence pair: the popup's
	// heading and its first paragraph with JavaScript, the in-place
	// question and its paragraph without.
	std::string question_text(Wt::WWidget* root)
	{
		std::string question;
		const Wt::WWidget* scope = root;
		if(auto* const in_place = find_by_id(root, "email-remove-ask"))
		{
			auto* const text = dynamic_cast<Wt::WText*>(find_by_id(root, "email-remove-question"));
			REQUIRE(text != nullptr);
			CHECK(text->textFormat() == Wt::TextFormat::Plain);
			question = text->text().toUTF8();
			scope    = in_place;
		}
		else
		{
			auto* const dialog = remove_dialog(root);
			REQUIRE(dialog->is_open());
			question = dialog->title();
			scope    = dialog;
		}
		const auto* const explanation = text_with_class(scope, "confirm-explanation");
		REQUIRE(explanation != nullptr);
		CHECK(explanation->textFormat() == Wt::TextFormat::Plain);
		return question + " " + explanation->text().toUTF8();
	}
}

TEST_CASE("the first press of Remove my email asks in a popup and removes nothing")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"ada@example.org"};
	const auto                 widget = f.render();

	auto* const remove = dynamic_cast<Wt::WPushButton*>(find_by_id(widget.get(), "email-remove"));
	REQUIRE(remove != nullptr);
	CHECK(remove->text().toUTF8() == "Remove my email");
	CHECK(remove->hasStyleClass("button-destructive"));

	click(widget.get(), "email-remove");

	CHECK(f.address() == "ada@example.org");
	auto* const dialog = remove_dialog(widget.get());
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "Remove ada@example.org from your account?");
	auto* const keep = dynamic_cast<Wt::WPushButton*>(find_by_id(widget.get(), "email-remove-safe"));
	REQUIRE(keep != nullptr);
	CHECK(keep->text().toUTF8() == "Keep it");
	auto* const confirm = dynamic_cast<Wt::WPushButton*>(find_by_id(widget.get(), "email-remove-action"));
	REQUIRE(confirm != nullptr);
	CHECK(confirm->text().toUTF8() == "Remove email");
	CHECK(confirm->hasStyleClass("button-destructive"));
	// Asked over the card, not in it: the button stays where it was.
	CHECK(find_by_id(widget.get(), "email-remove") != nullptr);
	CHECK(find_by_id(widget.get(), "email-remove-ask") == nullptr);
}

TEST_CASE("Keep it closes the question and keeps the address")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"ada@example.org"};
	const auto                 widget = f.render();

	click(widget.get(), "email-remove");
	click(widget.get(), "email-remove-safe");

	CHECK(f.address() == "ada@example.org");
	CHECK_FALSE(remove_dialog(widget.get())->is_open());
	CHECK(find_by_id(widget.get(), "email-remove") != nullptr);
}

TEST_CASE("Remove email after asking removes the address")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"ada@example.org"};
	const auto                 widget = f.render();

	click(widget.get(), "email-remove");
	click(widget.get(), "email-remove-action");

	CHECK(f.address().empty());
	CHECK_FALSE(remove_dialog(widget.get())->is_open());
	CHECK(find_by_id(widget.get(), "email-remove") == nullptr);
}

TEST_CASE("removing a confirmed address warns about resets and summaries")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"ada@example.org", true};
	const auto                 widget = f.render();

	click(widget.get(), "email-remove");

	CHECK(question_text(widget.get()) ==
	      "Remove ada@example.org from your account? Password reset links and task summary emails stop. "
	      "To use it again you would add it and confirm it by mail again.");
}

TEST_CASE("removing an unconfirmed address warns about its link")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"ada@example.org"};
	const auto                 widget = f.render();

	click(widget.get(), "email-remove");

	CHECK(question_text(widget.get()) ==
	      "Remove ada@example.org from your account? The confirmation link we sent will stop working.");
}

TEST_CASE("the removal question shows the address as text")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"a&b@example.org"};
	const auto                 widget = f.render();

	click(widget.get(), "email-remove");

	CHECK(question_text(widget.get()).starts_with("Remove a&b@example.org from your account?"));
}

TEST_CASE("Remove email re-checks the sign-in before removing")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"ada@example.org"};
	const auto                 widget = f.render();

	click(widget.get(), "email-remove");
	f.db.delete_session_token(f.raw_token);
	click(widget.get(), "email-remove-action");

	CHECK(f.address() == "ada@example.org");
}

TEST_CASE("Remove email after another tab already removed the address")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"ada@example.org"};
	const auto                 widget = f.render();

	click(widget.get(), "email-remove");
	REQUIRE(f.db.remove_email(f.user_id, auth::actor::user(f.user_id)) == auth::email_error::none);
	click(widget.get(), "email-remove-action");

	CHECK(f.address().empty());
	CHECK_FALSE(remove_dialog(widget.get())->is_open());
	CHECK(find_by_id(widget.get(), "email-remove") == nullptr);
}

TEST_CASE("an address typed but not saved survives Remove my email, Keep it and Remove email")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"ada@example.org"};
	const auto                 widget = f.render();
	const auto field_text = [&] {
		auto* const field = dynamic_cast<Wt::WLineEdit*>(find_by_id(widget.get(), "email-address"));
		REQUIRE(field != nullptr);
		return field->text().toUTF8();
	};

	type_into(widget.get(), "email-address", "ada.draft@example.org");
	click(widget.get(), "email-remove");
	CHECK(field_text() == "ada.draft@example.org");
	click(widget.get(), "email-remove-safe");
	CHECK(field_text() == "ada.draft@example.org");

	click(widget.get(), "email-remove");
	click(widget.get(), "email-remove-action");
	CHECK(f.address().empty());
	CHECK(field_text() == "ada.draft@example.org");
}

TEST_CASE("the saved address, untouched, leaves the field empty once removed")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"ada@example.org"};
	const auto                 widget = f.render();

	click(widget.get(), "email-remove");
	click(widget.get(), "email-remove-action");

	auto* const field = dynamic_cast<Wt::WLineEdit*>(find_by_id(widget.get(), "email-address"));
	REQUIRE(field != nullptr);
	CHECK(field->text().toUTF8().empty());
}

TEST_CASE("an open removal question does not carry over to the next account signed in on the tab")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication     app{env};
	email_remove_fixture f{"ada@example.org"};
	const auto           bob = make_signed_up_user(f.db, "bob", auth::role::mentor, "a-fine-passphrase");
	REQUIRE(f.db.set_email(bob, "bob@example.org", auth::actor::user(bob)) == auth::email_error::none);
	const auto widget = f.render();

	// Ada asks, then signs out without answering; Bob signs in on that tab.
	click(widget.get(), "email-remove");
	REQUIRE(find_by_id(widget.get(), "email-remove-ask") != nullptr);
	click(widget.get(), "account-sign-out");
	type_into(widget.get(), "signin-username", "bob");
	type_into(widget.get(), "signin-password", "a-fine-passphrase");
	click(widget.get(), "button-primary");
	REQUIRE(f.session.logged_in);
	REQUIRE(f.session.user_id == bob);

	CHECK(find_by_id(widget.get(), "email-remove") != nullptr);
	CHECK(find_by_id(widget.get(), "email-remove-ask") == nullptr);
}

TEST_CASE("signing out closes an open removal question")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"ada@example.org"};
	const auto                 widget = f.render();

	click(widget.get(), "email-remove");
	REQUIRE(remove_dialog(widget.get())->is_open());
	click(widget.get(), "account-sign-out");
	REQUIRE_FALSE(f.session.logged_in);
	CHECK_FALSE(remove_dialog(widget.get())->is_open());
	CHECK(f.address() == "ada@example.org");
}

TEST_CASE("Remove email asks again when another tab changed the address it named")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"ada@example.org"};
	const auto                 widget = f.render();

	click(widget.get(), "email-remove");
	REQUIRE(f.db.set_email(f.user_id, "ada.new@example.org", auth::actor::user(f.user_id)) == auth::email_error::none);
	click(widget.get(), "email-remove-action");

	// Never removes an address it did not name: it asks about the new one.
	CHECK(f.address() == "ada.new@example.org");
	CHECK(question_text(widget.get()).find("ada.new@example.org") != std::string::npos);
	// Answered about the address it now names, it removes that one.
	click(widget.get(), "email-remove-action");
	CHECK(f.address().empty());
}

TEST_CASE("Email removed. is announced in an update after the card is rebuilt")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	email_remove_fixture       f{"ada@example.org"};
	const auto                 widget = f.render();
	auto* const                section = dynamic_cast<members_section*>(widget.get());
	REQUIRE(section != nullptr);

	click(widget.get(), "email-remove");
	click(widget.get(), "email-remove-action");
	REQUIRE(f.address().empty());

	// The rebuild made a new live region: text written into it in the same
	// update is often not spoken, so it is empty until the browser asks.
	auto* const live = dynamic_cast<Wt::WText*>(find_by_id(widget.get(), "signin-card-status"));
	REQUIRE(live != nullptr);
	CHECK(live->text().toUTF8().empty());

	section->email_removed_signal_for_test().emit();
	CHECK(live->text().toUTF8() == "Email removed.");
}

TEST_CASE("without JavaScript Remove my email asks in place, with the same ids and words")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication     app{env};
	email_remove_fixture f{"ada@example.org", true};
	const auto           widget = f.render();

	click(widget.get(), "email-remove");

	CHECK(f.address() == "ada@example.org");
	CHECK_FALSE(remove_dialog(widget.get())->is_open());
	CHECK(find_by_id(widget.get(), "email-remove") == nullptr);
	auto* const group = dynamic_cast<Wt::WWebWidget*>(find_by_id(widget.get(), "email-remove-ask"));
	REQUIRE(group != nullptr);
	CHECK(group->attributeValue("role") == "group");
	CHECK(group->attributeValue("aria-labelledby") == "email-remove-question");
	CHECK(question_text(widget.get()) ==
	      "Remove ada@example.org from your account? Password reset links and task summary emails stop. "
	      "To use it again you would add it and confirm it by mail again.");
	auto* const keep = dynamic_cast<Wt::WPushButton*>(find_by_id(group, "email-remove-safe"));
	REQUIRE(keep != nullptr);
	CHECK(keep->text().toUTF8() == "Keep it");
	REQUIRE(find_by_id(group, "email-remove-action") != nullptr);

	click(widget.get(), "email-remove-safe");
	CHECK(f.address() == "ada@example.org");
	CHECK(find_by_id(widget.get(), "email-remove") != nullptr);
	CHECK(find_by_id(widget.get(), "email-remove-ask") == nullptr);
}

TEST_CASE("without JavaScript Email removed. is on the page the removal returns")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication     app{env};
	email_remove_fixture f{"ada@example.org"};
	const auto           widget = f.render();

	click(widget.get(), "email-remove");
	click(widget.get(), "email-remove-action");

	CHECK(f.address().empty());
	CHECK(find_by_id(widget.get(), "email-remove-ask") == nullptr);
	auto* const live = dynamic_cast<Wt::WText*>(find_by_id(widget.get(), "signin-card-status"));
	REQUIRE(live != nullptr);
	CHECK(live->text().toUTF8() == "Email removed.");
}

TEST_CASE("a signed-out visitor is offered no email panel at all")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	auth::session_data session; // signed out

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	CHECK(find_by_id(widget.get(), "email-address") == nullptr);
	CHECK(find_by_id(widget.get(), "email-save") == nullptr);
}

TEST_CASE("with mail unconfigured, the email panel is not offered at all")
{
	// Finding I1: with mail unconfigured (production today, and every
	// development machine), a member could still save an address the site
	// could never confirm — unverified is treated exactly as absent by
	// every sender, so that address could never be acted on, and most
	// members of this team are minors. This used to be "with mail
	// unconfigured, the panel does not tell the member to check an inbox",
	// pinning what the status text said; the fix changed the premise
	// entirely — the panel is not offered at all, so there is no status
	// text, no field and no button to say anything.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg; // unconfigured on purpose: no smtp_host
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto created = db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());

	auth::session_data session;
	session.logged_in    = true;
	session.user_id      = created->user_id;
	session.username     = "ada";
	session.display_name = "Ada";
	session.user_role    = auth::role::mentor;
	// A real sign-in behind it: every card save re-checks it.
	db.create_session_token(session);

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	// No field, no button — and, per the design, no explanatory text either:
	// a member never offered the feature does not need to be told it
	// exists.
	CHECK(find_by_id(widget.get(), "email-address") == nullptr);
	CHECK(find_by_id(widget.get(), "email-save") == nullptr);
	CHECK(find_by_id(widget.get(), "email-status") == nullptr);

	// And, since nothing offered it, nothing was saved either.
	CHECK(db.email_for(created->user_id).address.empty());
}

TEST_CASE("saving an address a second time past the email limiter's own cap is refused")
{
	// I3: this used to spend the SIGN-IN per-username limiter, so ten typo'd
	// saves in an hour left a member's next sign-in refused as if their
	// password were wrong. It now has its own budget, separate from the two
	// sign-in limiters entirely — this pins that a spent EMAIL cap refuses a
	// second save, the sibling of "an address save does not spend the
	// sign-in username limiter's budget" below, which pins the reverse.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{1}; // spent by the first save below
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto created = db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());

	auth::session_data session;
	session.logged_in    = true;
	session.user_id      = created->user_id;
	session.username     = "ada";
	session.display_name = "Ada";
	session.user_role    = auth::role::mentor;
	// A real sign-in behind it: every card save re-checks it.
	db.create_session_token(session);

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(widget.get(), "email-address", "first@example.org");
	click(widget.get(), "email-save");
	REQUIRE(db.email_for(created->user_id).address == "first@example.org");

	type_into(widget.get(), "email-address", "second@example.org");
	click(widget.get(), "email-save");

	// Refused: the stored address is unchanged from the first save, and the
	// summary says why.
	CHECK(db.email_for(created->user_id).address == "first@example.org");
	CHECK(summary_of(widget.get(), "email-summary").find("Too many attempts") != std::string::npos);
}

TEST_CASE("an address save does not spend the sign-in username limiter's budget")
{
	// The headline fix for I3: saving an address used to spend
	// m_login_username_limiter, whose per-username cap is 10/hour — so ten
	// address edits (typos included) left the member's next SIGN-IN
	// refused, with the generic message that reads as a wrong password. Cap
	// the SIGN-IN limiter at 1 and prove a save still leaves it unspent: a
	// subsequent sign-in with the CORRECT password must still succeed.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{1};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	make_signed_up_user(db, "ada", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("ada", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(widget.get(), "email-address", "ada@example.org");
	click(widget.get(), "email-save");
	REQUIRE(db.email_for(session.user_id).address == "ada@example.org");

	// A brand-new gate, standing in for the member's next visit: the
	// per-username limiter above is shared state (this is the same
	// instance a real deployment would share across requests), so if the
	// save above had spent it, this sign-in would be refused by the
	// limiter rather than by a wrong password. Both fields correct, so a
	// refusal here can only be the limiter.
	auth::session_data fresh_session;
	const auto          second_widget = make_members_section(
	  members_gate_section(), db, fresh_session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(second_widget.get(), "signin-username", "ada");
	type_into(second_widget.get(), "signin-password", "a-fine-passphrase");
	click(second_widget.get(), "button-primary");

	CHECK(fresh_session.logged_in);
	CHECK(find_by_style_class(second_widget.get(), "account-panel") != nullptr);
}

TEST_CASE("saving an address sends a link naming the site, and never claims the typist is the recipient")
{
	// Reads the message back out of the real outbox mail::service enqueued
	// into — a second mail::queue connection, the same way
	// tests/test_mail_service.cpp reads its own service's writes back. That
	// needs a real file, not ":memory:": a second ":memory:" connection is a
	// second, empty database, not the same one.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};

	mail::config cfg;
	cfg.smtp_host    = "127.0.0.1";
	cfg.smtp_port    = 1; // nothing listens; send_now only has to enqueue
	cfg.from_address = "site@example.org";

	const auto db_path = std::filesystem::temp_directory_path() /
	  ("ntr-test-members-section-mail-" + std::to_string(::getpid()) + ".sqlite3");
	std::filesystem::remove(db_path);
	mail::service mail_service{cfg, db_path.string(), "https://northtownrobotics.com"};

	const auto created = db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());

	auth::session_data session;
	session.logged_in    = true;
	session.user_id      = created->user_id;
	session.username     = "ada";
	session.display_name = "Ada";
	session.user_role    = auth::role::mentor;
	// A real sign-in behind it: every card save re-checks it.
	db.create_session_token(session);

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(widget.get(), "email-address", "ada@example.org");
	click(widget.get(), "email-save");

	mail::queue check{db_path.string()};
	const auto  pending = check.pending(10);
	REQUIRE(pending.size() == 1);
	// "Somebody added", not "You added": the recipient may not be the person
	// who typed the address, which is exactly the case confirmation exists
	// to catch.
	CHECK(pending.front().msg.body.find("Somebody added this address") != std::string::npos);
	CHECK(pending.front().msg.body.find("https://northtownrobotics.com/verify/") != std::string::npos);

	std::filesystem::remove(db_path);
}

TEST_CASE("a signed-out visitor is offered a way to reset a forgotten password")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session; // signed out
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	REQUIRE(find_by_id(widget.get(), "reset-username") != nullptr);
	REQUIRE(find_by_id(widget.get(), "reset-request") != nullptr);

	// A real <label for=...>, not a placeholder standing in for one. This
	// page is the one the e2e suite renders SIGNED OUT under axe with zero
	// exclusions, so an unlabelled input fails there — several minutes and
	// a browser away from here.
	auto* const control = dynamic_cast<Wt::WFormWidget*>(find_by_id(widget.get(), "reset-username"));
	REQUIRE(control != nullptr);
	REQUIRE(control->label() != nullptr);
	CHECK_FALSE(control->label()->text().toUTF8().empty());

	// The same heading-order property "the account panel's sign-in methods
	// heading is an h2, not an h3" pins for the signed-in render, now that
	// the signed-out one has a heading below the section's own at all: an
	// h3 here skips a level and axe fails the page.
	const auto html = render(*widget);
	CHECK(html.find("<h2") != std::string::npos);
	CHECK(html.find("<h3") == std::string::npos);
}

TEST_CASE("with mail unconfigured, no reset form is offered at all")
{
	// The rule the email panel already follows: with no mail server there is
	// no way to deliver a link, and a button that cannot work teaches people
	// that this site's buttons do not work. Production is in this state
	// today, so this is the state most visitors actually see.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session; // signed out
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg; // unconfigured on purpose: no smtp_host
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                         username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	CHECK(find_by_id(widget.get(), "reset-username") == nullptr);
	CHECK(find_by_id(widget.get(), "reset-request") == nullptr);
	CHECK(find_by_id(widget.get(), "reset-summary") == nullptr);

	// Signing in itself still works: hiding the reset form must not take the
	// form beside it with it.
	CHECK(find_by_id(widget.get(), "signin-username") != nullptr);
	CHECK(find_by_id(widget.get(), "signin-password") != nullptr);
}

TEST_CASE("an unknown username gets the SAME sentence as a real one")
{
	// The whole point of this form. Any difference between these two strings
	// turns it into an oracle for which usernames exist and which members
	// have a confirmed address on file — and most members of this team are
	// minors.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");

	auth::session_data real_session;
	const auto         real_widget = make_members_section(
	  members_gate_section(), db, real_session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(real_widget.get(), "reset-username", "ada");
	click(real_widget.get(), "reset-request");
	const auto real_response = summary_of(real_widget.get(), "reset-summary");

	// A fresh widget, standing in for a different visitor entirely — the
	// attacker comparing the two screens is not the member.
	auth::session_data unknown_session;
	const auto         unknown_widget = make_members_section(
	  members_gate_section(), db, unknown_session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(unknown_widget.get(), "reset-username", "nobody-by-that-name");
	click(unknown_widget.get(), "reset-request");
	const auto unknown_response = summary_of(unknown_widget.get(), "reset-summary");

	CHECK_FALSE(real_response.empty());
	CHECK(real_response == unknown_response);
}

TEST_CASE("an account with an unverified address gets that same sentence too")
{
	// Unverified is treated exactly as absent by every sender, so a reset for
	// this account sends nothing — but nothing on the screen may reveal that
	// the address is unconfirmed, or the form answers "does this member have
	// a confirmed address?" for anyone who asks.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");

	// Set but never verified: set_email() always leaves an address unproved.
	const auto grace = make_signed_up_user(db, "grace", auth::role::mentor, "another-passphrase");
	REQUIRE(db.set_email(grace, "grace@example.org", auth::actor::user(grace)) == auth::email_error::none);
	REQUIRE_FALSE(db.email_for(grace).verified);

	auth::session_data confirmed_session;
	const auto         confirmed_widget = make_members_section(
	  members_gate_section(), db, confirmed_session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(confirmed_widget.get(), "reset-username", "ada");
	click(confirmed_widget.get(), "reset-request");
	const auto success_response = summary_of(confirmed_widget.get(), "reset-summary");

	auth::session_data unverified_session;
	const auto         unverified_widget = make_members_section(
	  members_gate_section(), db, unverified_session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(unverified_widget.get(), "reset-username", "grace");
	click(unverified_widget.get(), "reset-request");
	const auto unverified_response = summary_of(unverified_widget.get(), "reset-summary");

	CHECK_FALSE(success_response.empty());
	CHECK(unverified_response == success_response);
}

TEST_CASE("a reset for a confirmed account enqueues a message to the confirmed address")
{
	// Reads the message back out of the real outbox mail::service enqueued
	// into, the way "saving an address sends a link naming the site" above
	// does. That needs a real file: a second ":memory:" connection is a
	// second, empty database, not the same one.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};

	mail::config cfg  = configured_unreachable_mail_cfg();
	const auto   db_path = std::filesystem::temp_directory_path() /
	  ("ntr-test-members-section-reset-sent-" + std::to_string(::getpid()) + ".sqlite3");
	std::filesystem::remove(db_path);
	mail::service mail_service{cfg, db_path.string(), "https://northtownrobotics.com"};

	make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");

	auth::session_data session;
	const auto         widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(widget.get(), "reset-username", "ada");
	click(widget.get(), "reset-request");

	mail::queue check{db_path.string()};
	const auto  pending = check.pending(10);
	REQUIRE(pending.size() == 1);
	// The address on file, never the one somebody typed: the form takes a
	// username precisely so a visitor cannot choose where the link goes.
	CHECK(pending.front().msg.to == "ada@example.org");
	CHECK(pending.front().msg.body.find("https://northtownrobotics.com/claim/") != std::string::npos);

	std::filesystem::remove(db_path);
}

TEST_CASE("a reset for an unknown username enqueues nothing")
{
	// The response is identical to the success one — that is the point above
	// — but the mail is not. Nothing may be sent on behalf of an account
	// that does not exist.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};

	mail::config cfg  = configured_unreachable_mail_cfg();
	const auto   db_path = std::filesystem::temp_directory_path() /
	  ("ntr-test-members-section-reset-unknown-" + std::to_string(::getpid()) + ".sqlite3");
	std::filesystem::remove(db_path);
	mail::service mail_service{cfg, db_path.string(), "https://northtownrobotics.com"};

	make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");

	auth::session_data session;
	const auto         widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(widget.get(), "reset-username", "nobody-by-that-name");
	click(widget.get(), "reset-request");

	// The screen still says something — the same sentence a real account
	// gets — so an empty outbox is the only observable difference, and it is
	// observable only to the operator.
	CHECK_FALSE(summary_of(widget.get(), "reset-summary").empty());

	mail::queue check{db_path.string()};
	CHECK(check.pending(10).empty());

	std::filesystem::remove(db_path);
}

TEST_CASE("requesting a reset spends the reset budget, not the sign-in budget")
{
	// This button mails an address the visitor does not control and cannot
	// see, so it must be capped — but capped against its OWN budget. A
	// member who asks for a reset and is thereby locked out of signing in is
	// exactly the failure the separation added for the address panel (I3)
	// exists to prevent, and it would be worse here: the person hitting it
	// has already forgotten their password.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	// Two scoped blocks rather than two Catch SECTIONs: a SECTION re-runs
	// the whole TEST_CASE body, which would construct a second WApplication
	// on the same thread for no gain here.
	{ // a spent reset budget refuses a second request
		auth::user_db         db{":memory:"};
		contact::rate_limiter ip_limiter{100};
		contact::rate_limiter username_limiter{10};
		contact::rate_limiter email_limiter{5};  // untouched by this form now
		contact::rate_limiter reset_limiter{1}; // spent by the first request below
		tasks::task_db        tasks_store{":memory:"};

		mail::config cfg  = configured_unreachable_mail_cfg();
		const auto   db_path = std::filesystem::temp_directory_path() /
		  ("ntr-test-members-section-reset-budget-" + std::to_string(::getpid()) + ".sqlite3");
		std::filesystem::remove(db_path);
		mail::service mail_service{cfg, db_path.string(), "https://northtownrobotics.com"};

		make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");

		auth::session_data session;
		const auto         widget = make_members_section(
		  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
		  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

		type_into(widget.get(), "reset-username", "ada");
		click(widget.get(), "reset-request");
		const auto allowed_response = summary_of(widget.get(), "reset-summary");

		click(widget.get(), "reset-request");
		const auto refused_response = summary_of(widget.get(), "reset-summary");

		mail::queue check{db_path.string()};
		// One, not two: the second request was refused.
		CHECK(check.pending(10).size() == 1);

		// And the screen said the same thing both times. A distinct "too many
		// attempts" here would tell a visitor they had found a real account —
		// the refusal path is the one most likely to grow its own wording
		// later, because it is the one that feels like an error.
		CHECK_FALSE(allowed_response.empty());
		CHECK(refused_response == allowed_response);

		std::filesystem::remove(db_path);
	}

	{ // a reset request leaves the sign-in username budget unspent
		auth::user_db         db{":memory:"};
		contact::rate_limiter ip_limiter{100};
		contact::rate_limiter username_limiter{1};
		contact::rate_limiter email_limiter{5};
		contact::rate_limiter reset_limiter{5};
		tasks::task_db        tasks_store{":memory:"};
		mail::config          mail_cfg = configured_unreachable_mail_cfg();
		mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

		make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");

		auth::session_data session;
		const auto         widget = make_members_section(
		  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
		  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

		type_into(widget.get(), "reset-username", "ada");
		click(widget.get(), "reset-request");

		// The member remembers their password after all. A brand-new gate,
		// standing in for that next visit: the limiter above is shared state,
		// so if the request had spent it, this sign-in would be refused by
		// the limiter rather than by a wrong password. Both fields are
		// correct, so a refusal here can only be the limiter.
		auth::session_data fresh_session;
		const auto         second_widget = make_members_section(
		  members_gate_section(), db, fresh_session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
		  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

		type_into(second_widget.get(), "signin-username", "ada");
		type_into(second_widget.get(), "signin-password", "a-fine-passphrase");
		click(second_widget.get(), "button-primary");

		CHECK(fresh_session.logged_in);
		CHECK(find_by_style_class(second_widget.get(), "account-panel") != nullptr);
	}
}

TEST_CASE("exhausting a name's reset budget leaves that member's email panel working")
{
	// The two forms had one limiter instance between them, and they key it on
	// different things: the reset form on a username an UNAUTHENTICATED
	// stranger typed, the address panel on the username of whoever is signed
	// in. So five submissions naming "ada" -- five slots of the attacker's own
	// 100/hour per-IP budget, and no account needed to exist -- left ada's own
	// address panel answering "Too many attempts" for the rest of the hour.
	// Repeated hourly that stops a named member ever confirming an address,
	// and a confirmed address is the ONLY thing that grants self-service
	// reset: the denial locks its target out of the very feature this branch
	// adds, indefinitely, for almost nothing.
	//
	// Both limiters are capped at 5 here, the real caps. The point is not the
	// number, it is that spending one must not spend the other.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	// No address yet: that is the state the attack freezes her in.
	make_signed_up_user(db, "ada", auth::role::mentor, "a-fine-passphrase");

	{ // the attacker, signed out, spends the whole reset budget for "ada"
		auth::session_data nobody;
		const auto         attacker = make_members_section(
		  members_gate_section(), db, nobody, ip_limiter, username_limiter, email_limiter, reset_limiter,
		  "198.51.100.7", [](const std::string&) {}, [] {}, tasks_store, mail_service,
		  "https://northtownrobotics.com");

		for(int attempt = 0; attempt < 6; ++attempt)
		{
			type_into(attacker.get(), "reset-username", "ada");
			click(attacker.get(), "reset-request");
		}

		// Really spent: a sixth submission is past the cap of 5. Asserted
		// through the limiter itself rather than the screen, because the
		// reset form deliberately says the same sentence either way.
		CHECK_FALSE(reset_limiter.allow("ada", 0));
	}

	// Ada, signed in from her own address, adds an address. This must work.
	auth::session_data session;
	REQUIRE(db.authenticate("ada", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto panel = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter,
	  "203.0.113.10", [](const std::string&) {}, [] {}, tasks_store, mail_service,
	  "https://northtownrobotics.com");

	type_into(panel.get(), "email-address", "ada@example.org");
	click(panel.get(), "email-save");

	// The real observable: the address is on file. A limiter refusal returns
	// before set_email is ever called, so a stored address is proof the
	// panel's own budget was untouched by the flood above.
	CHECK(db.email_for(session.user_id).address == "ada@example.org");
	CHECK(summary_of(panel.get(), "email-summary") != "Too many attempts. Wait a while and try again.");
}

TEST_CASE("a refused reset takes as long as a granted one")
{
	// The identical sentence is only half the property. The WORK behind it is
	// wildly different: a hit runs a write transaction and an fsync and then
	// opens a second SQLite file to enqueue the message, while a miss returns
	// after one SELECT and the blank and rate-limited paths after no database
	// work at all. A difference in the mean is recoverable by averaging, and
	// production allows 100 requests an hour from one address — enough to
	// walk a roster.
	//
	// Asserted as a LOWER bound only, which is why this is not a flaky
	// timing test: a floor can only ever overshoot, so the assertion fails
	// exactly when the floor is missing and never when the machine is busy.
	// An upper bound would be the flaky direction and is deliberately absent
	// — this pins that the cheap paths are not FAST, not that the expensive
	// one is quick.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{1}; // spent by the first request, to reach the refusal
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");

	auth::session_data session;
	const auto         widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	// Comfortably under the 250ms the widget actually applies, so tuning that
	// floor does not break this test — and orders of magnitude above the
	// handful of milliseconds an unfloored refusal costs, so removing the
	// floor does.
	constexpr auto floor_lower_bound = std::chrono::milliseconds{200};

	const auto elapsed_for = [&widget](const std::string& typed) {
		type_into(widget.get(), "reset-username", typed);
		const auto started = std::chrono::steady_clock::now();
		click(widget.get(), "reset-request");
		return std::chrono::steady_clock::now() - started;
	};

	// A name that does not exist: one SELECT and out, unfloored.
	CHECK(elapsed_for("nobody-by-that-name") >= floor_lower_bound);

	// Nothing typed: no database work at all, unfloored.
	CHECK(elapsed_for("") >= floor_lower_bound);

	// A real account, granted — spends the cap of 1 above.
	CHECK(elapsed_for("ada") >= floor_lower_bound);

	// And the same account again, now refused by the spent email budget: no
	// database work, and a fast answer here would say "somebody has recently
	// asked for a reset for this name".
	CHECK(elapsed_for("ada") >= floor_lower_bound);
}

TEST_CASE("the per-IP cap binds across different usernames")
{
	// The per-username budget cannot catch this: each name below is asked for
	// exactly once, well inside its own cap. Only the per-source cap sees
	// that one visitor is walking a list. Without it, this form is unmetered
	// username enumeration and an unmetered way to have the site mail a
	// member's inbox over and over.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{2}; // two requests from this address, then no more
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5}; // per username, so no name below comes near it
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};

	mail::config cfg     = configured_unreachable_mail_cfg();
	const auto   db_path = std::filesystem::temp_directory_path() /
	  ("ntr-test-members-section-reset-ip-cap-" + std::to_string(::getpid()) + ".sqlite3");
	std::filesystem::remove(db_path);
	mail::service mail_service{cfg, db_path.string(), "https://northtownrobotics.com"};

	make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");
	make_confirmed_member(db, "grace", "another-passphrase", "grace@example.org");
	make_confirmed_member(db, "hedy", "a-third-passphrase", "hedy@example.org");

	auth::session_data session;
	const auto         widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	std::string last_response;
	for(const auto* const name: {"ada", "grace", "hedy"})
	{
		type_into(widget.get(), "reset-username", name);
		click(widget.get(), "reset-request");
		last_response = summary_of(widget.get(), "reset-summary");
	}

	mail::queue check{db_path.string()};
	const auto  pending = check.pending(10);

	// Two, not three: the third name was refused by the source's budget even
	// though nothing about that name had been asked before.
	REQUIRE(pending.size() == 2);
	CHECK(pending[0].msg.to == "ada@example.org");
	CHECK(pending[1].msg.to == "grace@example.org");

	// And the refusal said what every other outcome says.
	CHECK(last_response ==
	      "If that account has a confirmed email address, a link is on its way. "
	      "It works once and expires in 7 days.");

	std::filesystem::remove(db_path);
}

TEST_CASE("a reset request with nothing typed spends no budget at all")
{
	// A blank click must cost nothing, and the cost it would otherwise incur
	// is somebody else's: the per-username bucket it would charge is keyed on
	// the empty string, which is nobody's, so what a blank click actually
	// burns is the per-IP slot shared by every member behind one school NAT.
	// Capping the source at a single request makes that observable — with the
	// early return in place the real request below still gets through.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{1};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{1};
	tasks::task_db        tasks_store{":memory:"};

	mail::config cfg     = configured_unreachable_mail_cfg();
	const auto   db_path = std::filesystem::temp_directory_path() /
	  ("ntr-test-members-section-reset-blank-" + std::to_string(::getpid()) + ".sqlite3");
	std::filesystem::remove(db_path);
	mail::service mail_service{cfg, db_path.string(), "https://northtownrobotics.com"};

	make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");

	auth::session_data session;
	const auto         widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	// Submitted with the field untouched, exactly as a mis-click does.
	click(widget.get(), "reset-request");

	// And it still answered, with the one sentence — a blank submission is
	// not an error message either.
	CHECK_FALSE(summary_of(widget.get(), "reset-summary").empty());

	type_into(widget.get(), "reset-username", "ada");
	click(widget.get(), "reset-request");

	mail::queue check{db_path.string()};
	const auto  pending = check.pending(10);
	// The real request got through, so the blank one spent nothing.
	REQUIRE(pending.size() == 1);
	CHECK(pending.front().msg.to == "ada@example.org");

	std::filesystem::remove(db_path);
}

TEST_CASE("a per-IP refusal answers immediately; a per-username refusal does not")
{
	// The split, and why it is not arbitrary. A floored request holds a
	// request thread, and this site runs on Wt's default pool of TEN (no
	// <num-threads> in wt_config.template.xml, no --threads in the Dockerfile
	// or the README), shared with every other page and every static file. At
	// 250ms a floored refusal, 40 requests a second starve the whole site —
	// so if the per-IP refusal paid the floor, one address could hold threads
	// for as long as it liked and the cap would bound nothing. Returning
	// immediately makes the cap bound the cost too: 100/hour x 250ms is 25
	// seconds of thread time per address per hour.
	//
	// It gives nothing away, which is the other half of the argument: how
	// fast this address has been submitting is a fact about the submitter,
	// not about any account. The per-USERNAME refusal is the opposite — its
	// budget is shared across every source, so a fast answer there would say
	// "somebody has recently asked for a reset for this name".
	//
	// The upper bound below is the flaky direction, so it is given wide
	// headroom: 150ms is 100ms clear of the work this path actually does
	// (a limiter check and a setText, microseconds) and 100ms clear of the
	// floor it must not be paying. A machine on which that no-op takes 150ms
	// is one where nothing else in this file means anything either. The
	// structural alternative was available — assert say() is reached without
	// respond() — but nothing observable distinguishes the two exits except
	// the duration, so pinning the duration is pinning the actual property.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	constexpr auto fast_upper_bound = std::chrono::milliseconds{150};
	constexpr auto floor_lower_bound = std::chrono::milliseconds{200};
	const std::string expected_response =
	  "If that account has a confirmed email address, a link is on its way. "
	  "It works once and expires in 7 days.";

	std::string granted_response;
	std::string ip_refused_response;
	std::string username_refused_response;

	{ // a per-IP refusal returns immediately
		auth::user_db         db{":memory:"};
		contact::rate_limiter ip_limiter{1}; // spent by the first request
		contact::rate_limiter username_limiter{10};
		contact::rate_limiter email_limiter{5}; // nowhere near its cap
		contact::rate_limiter reset_limiter{5};
		tasks::task_db        tasks_store{":memory:"};

		mail::config cfg     = configured_unreachable_mail_cfg();
		const auto   db_path = std::filesystem::temp_directory_path() /
		  ("ntr-test-members-section-reset-split-ip-" + std::to_string(::getpid()) + ".sqlite3");
		std::filesystem::remove(db_path);
		mail::service mail_service{cfg, db_path.string(), "https://northtownrobotics.com"};

		make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");

		auth::session_data session;
		const auto         widget = make_members_section(
		  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
		  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

		type_into(widget.get(), "reset-username", "ada");
		click(widget.get(), "reset-request");
		granted_response = summary_of(widget.get(), "reset-summary");

		// The same real account again, refused now by the SOURCE's budget.
		const auto started = std::chrono::steady_clock::now();
		click(widget.get(), "reset-request");
		const auto elapsed = std::chrono::steady_clock::now() - started;
		ip_refused_response = summary_of(widget.get(), "reset-summary");

		CHECK(elapsed < fast_upper_bound);

		// Refused, so still exactly the one message from the first request.
		mail::queue check{db_path.string()};
		CHECK(check.pending(10).size() == 1);

		std::filesystem::remove(db_path);
	}

	{ // a per-username refusal still pays the floor
		auth::user_db         db{":memory:"};
		contact::rate_limiter ip_limiter{100}; // deliberately roomy, so only the name's cap can bite
		contact::rate_limiter username_limiter{10};
		contact::rate_limiter email_limiter{5};
		contact::rate_limiter reset_limiter{1}; // spent by the first request
		tasks::task_db        tasks_store{":memory:"};
		mail::config          mail_cfg = configured_unreachable_mail_cfg();
		mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

		make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");

		auth::session_data session;
		const auto         widget = make_members_section(
		  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
		  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

		type_into(widget.get(), "reset-username", "ada");
		click(widget.get(), "reset-request");

		const auto started = std::chrono::steady_clock::now();
		click(widget.get(), "reset-request");
		const auto elapsed = std::chrono::steady_clock::now() - started;
		username_refused_response = summary_of(widget.get(), "reset-summary");

		CHECK(elapsed >= floor_lower_bound);
	}

	// And after the split, all three still say the identical sentence. The
	// per-IP exit is a SECOND way out of this handler, which is exactly the
	// shape of edit that has broken this property before.
	CHECK(granted_response == expected_response);
	CHECK(ip_refused_response == expected_response);
	CHECK(username_refused_response == expected_response);
}

TEST_CASE("repeating one username still reaches the per-IP cap")
{
	// Pins the ORDER of the two limiter checks, which is load-bearing rather
	// than stylistic. They used to be one short-circuited condition with the
	// per-username check first, so a visitor submitting the SAME name over
	// and over spent that name's budget, was refused by it from then on, and
	// never reached the per-IP check at all — the per-IP cap was never
	// consumed, never tripped, and bounded nothing. That is the flood the cap
	// exists to stop, and with the floor in place it is also the flood that
	// holds threads from a pool of ten.
	//
	// "the per-IP cap binds across different usernames" cannot catch this:
	// three different names never exhaust a per-name budget, so the order of
	// the checks does not matter there. One name repeated is what tells them
	// apart.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{2};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{1}; // spent by the first request, so every later one is refused
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg = configured_unreachable_mail_cfg();
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");

	auth::session_data session;
	const auto         widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(widget.get(), "reset-username", "ada");
	click(widget.get(), "reset-request"); // granted; spends IP slot 1 and the name's only slot
	click(widget.get(), "reset-request"); // refused by the NAME, spends IP slot 2, pays the floor

	// The third submission of the same name must now be refused by the
	// SOURCE, which means answered immediately. Checked with the same wide
	// headroom the split test uses.
	const auto started = std::chrono::steady_clock::now();
	click(widget.get(), "reset-request");
	const auto elapsed = std::chrono::steady_clock::now() - started;

	CHECK(elapsed < std::chrono::milliseconds{150});
	CHECK(summary_of(widget.get(), "reset-summary") ==
	      "If that account has a confirmed email address, a link is on its way. "
	      "It works once and expires in 7 days.");
}

TEST_CASE("a failure while sending looks exactly like every other outcome")
{
	// A throw is reachable only from the HIT path — a locked database in the
	// mint, a failure opening the outbox — so letting one escape the handler
	// would make the loudest possible distinction between "this account
	// exists with a confirmed address" and everything else: an error page or
	// a dead session, exactly where every other outcome is a quiet sentence.
	//
	// The outbox path below cannot be opened, so send_now throws for real
	// rather than through a fake. Without the catch, this exception escapes
	// the click handler and Catch2 fails the test outright.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};

	mail::config  cfg = configured_unreachable_mail_cfg();
	mail::service mail_service{cfg, "/proc/no-such-directory/outbox.sqlite3",
	                           "https://northtownrobotics.com"};

	make_confirmed_member(db, "ada", "a-fine-passphrase", "ada@example.org");

	auth::session_data session;
	const auto         widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	  [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	type_into(widget.get(), "reset-username", "ada");

	const auto started = std::chrono::steady_clock::now();
	click(widget.get(), "reset-request");
	const auto elapsed = std::chrono::steady_clock::now() - started;

	// The same sentence, and the same duration: a failure that answered
	// quickly would be as much of a tell as one that said something else.
	CHECK(summary_of(widget.get(), "reset-summary") ==
	      "If that account has a confirmed email address, a link is on its way. "
	      "It works once and expires in 7 days.");
	CHECK(elapsed >= std::chrono::milliseconds{200});
}

// ── Dates and times ────────────────────────────────────────────────────────

namespace
{
	std::vector<std::string> option_texts_of(Wt::WComboBox* box)
	{
		std::vector<std::string> out;
		for(int i = 0; i < box->count(); ++i)
		{
			out.push_back(box->itemText(i).toUTF8());
		}
		return out;
	}
} // namespace

TEST_CASE("a signed-in member sees the Dates and times section with the two choices")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfigured};

	const auto widget = f.render();
	REQUIRE(find_by_style_class(widget.get(), "display-preferences") != nullptr);

	auto* const clock = combo_box(widget.get(), "prefs-clock");
	auto* const order = combo_box(widget.get(), "prefs-date-order");
	CHECK(option_texts_of(clock) == std::vector<std::string>{"12-hour (5:57 pm)", "24-hour (17:57)"});
	CHECK(option_texts_of(order) ==
	      std::vector<std::string>{"Match my browser", "Month first (November 19, 2026)",
	                               "Day first (19 November 2026)", "Year first (2026 November 19)"});
	// The defaults.
	CHECK(clock->currentIndex() == 0);
	CHECK(order->currentIndex() == 0);

	const auto html = render(*widget);
	CHECK(html.find("Dates and times") != std::string::npos);
	CHECK(html.find("for=\"prefs-clock\"") != std::string::npos);
	CHECK(html.find("for=\"prefs-date-order\"") != std::string::npos);
}

TEST_CASE("the Dates and times section shows the member's saved choice")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfigured};
	REQUIRE(f.db.set_display_prefs(f.user_id, auth::display_prefs{.order     = display::order_setting::year_first,
	                                                                .clock_24h = true}));
	REQUIRE(sign_in_for_test(f.db, f.user_id, f.session));

	const auto widget = f.render();
	CHECK(combo_box(widget.get(), "prefs-clock")->currentIndex() == 1);
	CHECK(combo_box(widget.get(), "prefs-date-order")->currentIndex() == 3);
}

TEST_CASE("a parent account sees the Dates and times section too")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg;
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "pat", auth::role::parent, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("pat", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter,
	  "203.0.113.10", [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	CHECK(find_by_id(widget.get(), "prefs-clock") != nullptr);
	CHECK(find_by_id(widget.get(), "prefs-date-order") != nullptr);
}

TEST_CASE("a signed-out visitor sees no Dates and times section")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg;
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter,
	  "203.0.113.10", [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");

	CHECK(find_by_style_class(widget.get(), "display-preferences") == nullptr);
	CHECK(find_by_id(widget.get(), "prefs-clock") == nullptr);
	CHECK(find_by_id(widget.get(), "prefs-date-order") == nullptr);
}

TEST_CASE("saving Dates and times stores it, updates the session at once, and says so")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfigured};

	int        saved_calls = 0;
	const auto widget      = f.render([&] {
		// The session already holds the new choice when the app is told.
		CHECK(f.session.prefs.order == display::order_setting::day_first);
		CHECK(f.session.prefs.clock_24h);
		++saved_calls;
	});

	combo_box(widget.get(), "prefs-clock")->setCurrentIndex(1);
	combo_box(widget.get(), "prefs-date-order")->setCurrentIndex(2);
	change(widget.get(), "prefs-clock");

	CHECK(saved_calls == 1);
	CHECK(f.session.prefs.order == display::order_setting::day_first);
	CHECK(f.session.prefs.clock_24h);

	auth::session_data fresh;
	REQUIRE(sign_in_for_test(f.db, f.user_id, fresh));
	CHECK(fresh.prefs.order == display::order_setting::day_first);
	CHECK(fresh.prefs.clock_24h);

	CHECK(render(*widget).find("Saved.") != std::string::npos);
}

TEST_CASE("a nonsense posted index saves the defaults, not a crash")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfigured};
	REQUIRE(f.db.set_display_prefs(f.user_id, auth::display_prefs{.order     = display::order_setting::day_first,
	                                                                .clock_24h = true}));
	REQUIRE(sign_in_for_test(f.db, f.user_id, f.session));

	const auto widget = f.render();
	combo_box(widget.get(), "prefs-clock")->setCurrentIndex(-5);
	combo_box(widget.get(), "prefs-date-order")->setCurrentIndex(-5);
	change(widget.get(), "prefs-clock");

	auth::session_data fresh;
	REQUIRE(sign_in_for_test(f.db, f.user_id, fresh));
	CHECK(fresh.prefs.order == display::order_setting::browser);
	CHECK_FALSE(fresh.prefs.clock_24h);
}

// ── My account (layout overhaul, spec §5) ──────────────────────────────────

namespace
{
	std::vector<Wt::WWidget*> all_with_style_class(Wt::WWidget* widget, const std::string& style_class)
	{
		std::vector<Wt::WWidget*> found;
		if(widget->hasStyleClass(style_class))
		{
			found.push_back(widget);
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				const auto more = all_with_style_class(container->widget(i), style_class);
				found.insert(found.end(), more.begin(), more.end());
			}
		}
		return found;
	}

	std::string text_of(Wt::WWidget* root, const std::string& style_class)
	{
		auto* const text = dynamic_cast<Wt::WText*>(find_by_style_class(root, style_class));
		REQUIRE(text != nullptr);
		return text->text().toUTF8();
	}
} // namespace

TEST_CASE("signed in, the header card says who this is: initials, name, and one line")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfigured};

	const auto widget = f.render();

	CHECK(text_of(widget.get(), "account-identity") == "alice");
	CHECK(text_of(widget.get(), "account-summary") == "alice · Mentor · password set · no email address");

	// Decorative: the name is the heading beside them.
	auto* const badge = find_by_style_class(widget.get(), "account-initials");
	REQUIRE(badge != nullptr);
	CHECK(badge->attributeValue("aria-hidden") == "true");
	CHECK(render(*badge).find(">A<") != std::string::npos);

	CHECK(find_by_style_class(widget.get(), "account-sign-out") != nullptr);
}

TEST_CASE("the header card names a confirmed address, and an unconfirmed one as such")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	board_member_fixture confirmed{digest_mail_state::confirmed};
	CHECK(text_of(confirmed.render().get(), "account-summary") ==
	      "alice · Mentor · password set · alice@example.org");

	board_member_fixture unconfirmed{digest_mail_state::unconfirmed};
	REQUIRE(unconfirmed.db.set_email(unconfirmed.user_id, "alice@example.net", auth::actor::user(unconfirmed.user_id)) ==
	        auth::email_error::none);
	CHECK(text_of(unconfirmed.render().get(), "account-summary") ==
	      "alice · Mentor · password set · alice@example.net (not confirmed)");
}

TEST_CASE("a name with no letter gets the person icon, not an empty or punctuation badge")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg;
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	const auto created = db.create_user("wave", "\xF0\x9F\x91\x8B", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	REQUIRE(db.redeem_claim(created->claim_token, "a-fine-passphrase").error == auth::claim_error::none);
	auth::session_data session;
	REQUIRE(db.authenticate("wave", "a-fine-passphrase", session));
	db.create_session_token(session); // a real sign-in: card saves re-check it

	const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter, username_limiter,
	                                         email_limiter, reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, tasks_store, mail_service,
	                                         "https://northtownrobotics.com");

	auto* const badge = find_by_style_class(widget.get(), "account-initials");
	REQUIRE(badge != nullptr);
	CHECK(render(*badge).find("<svg") != std::string::npos);
}

TEST_CASE("a board member's My account has exactly three cards, and no account list")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f;

	const auto widget = f.render();
	const auto cards  = all_with_style_class(widget.get(), "account-card");
	REQUIRE(cards.size() == 3);
	CHECK(cards[0]->id() == "signin-card");
	CHECK(cards[1]->id() == "display-preferences");
	CHECK(cards[2]->id() == "task-preferences");
	// The Signing in card holds the address controls.
	CHECK(find_by_id(cards[0], "email-address") != nullptr);
	CHECK(find_by_style_class(widget.get(), "user-admin") == nullptr);
}

TEST_CASE("with JavaScript, a card has no Save: a change saves at once and says \"Saved.\"")
{
	Wt::Test::WTestEnvironment env; // Ajax by default
	Wt::WApplication           app{env};
	board_member_fixture       f;

	const auto widget = f.render();
	CHECK(find_by_id(widget.get(), "prefs-save") == nullptr);
	CHECK(find_by_id(widget.get(), "task-prefs-save") == nullptr);
	CHECK(count_by_style_class(widget.get(), "card-saved-note") == 2);

	auto* const assign = dynamic_cast<Wt::WCheckBox*>(find_by_id(widget.get(), "task-pref-watch-on-assign"));
	REQUIRE(assign != nullptr);
	assign->setChecked(false);
	change(widget.get(), "task-pref-watch-on-assign");
	CHECK_FALSE(f.tasks_store.prefs_for(f.user_id).watch_on_assign);

	const auto task_card = render(*find_by_id(widget.get(), "task-preferences"));
	CHECK(task_card.find("Saved.") != std::string::npos);

	combo_box(widget.get(), "prefs-date-order")->setCurrentIndex(3);
	change(widget.get(), "prefs-date-order");
	CHECK(f.session.prefs.order == display::order_setting::year_first);
	CHECK(render(*find_by_id(widget.get(), "display-preferences")).find("Saved.") != std::string::npos);
}

TEST_CASE("without JavaScript, each card has its own Save, and it saves")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication     app{env};
	board_member_fixture f;

	const auto widget = f.render();
	CHECK(count_by_style_class(widget.get(), "card-saved-note") == 0);
	REQUIRE(find_by_id(widget.get(), "prefs-save") != nullptr);
	REQUIRE(find_by_id(widget.get(), "task-prefs-save") != nullptr);
	// The email controls keep their own button.
	CHECK(find_by_id(widget.get(), "email-save") != nullptr);

	select_minutes(widget.get(), "task-pref-digest-at", 18 * 60);
	click(widget.get(), "task-prefs-save");
	CHECK(f.tasks_store.prefs_for(f.user_id).digest_at_minutes == 18 * 60);

	combo_box(widget.get(), "prefs-clock")->setCurrentIndex(1);
	click(widget.get(), "prefs-save");
	CHECK(f.session.prefs.clock_24h);
}

TEST_CASE("the digest's times follow the member's clock, and change with it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f;

	const auto widget = f.render();
	auto* const digest = combo_box(widget.get(), "task-pref-digest-at");
	select_minutes(widget.get(), "task-pref-digest-at", 18 * 60);
	CHECK(digest->currentText().toUTF8() == "6:00 pm");

	combo_box(widget.get(), "prefs-clock")->setCurrentIndex(1);
	change(widget.get(), "prefs-clock");
	// The same option, relabelled in place: the choice is not lost.
	CHECK(digest->currentText().toUTF8() == "18:00");
	CHECK(digest->itemText(0).toUTF8() == "Don't email me");
}

TEST_CASE("the page heading reads \"My account\" signed in and the page's title signed out, following a sign-in")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg;
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	Wt::WText          heading{"Members"};
	auto               owned = make_members_section(
    members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter,
    "203.0.113.10", [](const std::string&) {}, [] {}, tasks_store, mail_service, "https://northtownrobotics.com");
	// On the page, as northtown_app puts it: a widget off the page leaves
	// the document title alone (the next test).
	auto* const members = dynamic_cast<members_section*>(owned.get());
	app.root()->addWidget(std::move(owned));
	REQUIRE(members != nullptr);
	members->bind_page_heading(&heading, "Members");
	CHECK(heading.text().toUTF8() == "Members");

	type_into(members, "signin-username", "alice");
	type_into(members, "signin-password", "a-fine-passphrase");
	click(members, "button-primary");
	REQUIRE(session.logged_in);
	CHECK(heading.text().toUTF8() == "My account");
	CHECK(app.title().toUTF8() == "My account | Northtown Robotics");

	click(members, "account-sign-out");
	CHECK(heading.text().toUTF8() == "Members");
}

TEST_CASE("a sign-in that moves the tab elsewhere leaves that page's title alone")
{
	// northtown_app's on_signed_in may navigate to the page the tab was on
	// when its last sign-in ended. That retires this widget (moves it off
	// the page) inside its own handler, and the rebuild that follows must
	// not put "My account" over the new page's title.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg;
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data           session;
	Wt::WText                    heading{"Members"};
	std::unique_ptr<Wt::WWidget> retired;
	members_section*             members = nullptr;
	auto                         owned   = make_members_section(
    members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter,
    "203.0.113.10",
    [&](const std::string&) {
	    retired = app.root()->removeWidget(members);
	    app.setTitle("Task board | Northtown Robotics");
    },
    [] {}, tasks_store, mail_service, "https://northtownrobotics.com");
	members = dynamic_cast<members_section*>(owned.get());
	app.root()->addWidget(std::move(owned));
	REQUIRE(members != nullptr);
	members->bind_page_heading(&heading, "Members");

	type_into(members, "signin-username", "alice");
	type_into(members, "signin-password", "a-fine-passphrase");
	click(members, "button-primary");

	REQUIRE(retired != nullptr);
	REQUIRE(session.logged_in);
	CHECK(app.title().toUTF8() == "Task board | Northtown Robotics");
	// And it stopped there: no account panel built off the page, so nothing
	// retired read the account or ran anything of its own.
	CHECK(find_by_style_class(members, "account-panel") == nullptr);
	CHECK(find_by_id(members, "signin-username") != nullptr);
}

namespace
{
	// The text of every polite live region under `root`.
	void collect_live_text(Wt::WWidget* widget, std::vector<std::string>& out)
	{
		if(auto* const text = dynamic_cast<Wt::WText*>(widget);
		   text != nullptr && text->attributeValue("aria-live") == "polite")
		{
			out.push_back(text->text().toUTF8());
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				collect_live_text(container->widget(i), out);
			}
		}
	}

	bool live_region_says(Wt::WWidget* root, const std::string& text)
	{
		std::vector<std::string> said;
		collect_live_text(root, said);
		return std::any_of(said.begin(), said.end(), [&](const std::string& s) { return s.find(text) != std::string::npos; });
	}

	constexpr const char* signed_out_notice = "You've been signed out. Sign in again.";
} // namespace

TEST_CASE("the sign-in form shows the signed-out notice it is given")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg;
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	SECTION("given the notice, the polite live region says it, above the form")
	{
		const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter, username_limiter,
		                                         email_limiter, reset_limiter, "203.0.113.10",
		                                         [](const std::string&) {}, [] {}, tasks_store, mail_service,
		                                         "https://northtownrobotics.com", {}, signed_out_notice);
		CHECK(live_region_says(widget.get(), signed_out_notice));
		const auto html = render(*widget);
		const auto notice_at = html.find(signed_out_notice);
		REQUIRE(notice_at != std::string::npos);
		CHECK(notice_at < html.find("signin-username"));
	}

	SECTION("without it, nothing")
	{
		const auto widget = make_members_section(members_gate_section(), db, session, ip_limiter, username_limiter,
		                                         email_limiter, reset_limiter, "203.0.113.10",
		                                         [](const std::string&) {}, [] {}, tasks_store, mail_service,
		                                         "https://northtownrobotics.com");
		CHECK_FALSE(live_region_says(widget.get(), signed_out_notice));
		CHECK(render(*widget).find(signed_out_notice) == std::string::npos);
	}
}

TEST_CASE("signing in through the form gives the session a sign-in that refresh_session recognises")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg;
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	const auto         widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                                 username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                                 [](const std::string&) {}, [] {}, tasks_store, mail_service,
	                                                 "https://northtownrobotics.com");

	type_into(widget.get(), "signin-username", "alice");
	type_into(widget.get(), "signin-password", "a-fine-passphrase");
	click(widget.get(), "button-primary");

	REQUIRE(session.logged_in);
	CHECK_FALSE(session.token_hash.empty());
	CHECK(db.refresh_session(session) == auth::refresh_result::refreshed);
}

TEST_CASE("a signed-out notice is gone once the member signs in, and not shown again after they sign out")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db        tasks_store{":memory:"};
	mail::config          mail_cfg;
	mail::service         mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
	make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	const auto         widget = make_members_section(members_gate_section(), db, session, ip_limiter,
	                                                 username_limiter, email_limiter, reset_limiter, "203.0.113.10",
	                                                 [](const std::string&) {}, [] {}, tasks_store, mail_service,
	                                                 "https://northtownrobotics.com", {}, signed_out_notice);
	REQUIRE(live_region_says(widget.get(), signed_out_notice));

	type_into(widget.get(), "signin-username", "alice");
	type_into(widget.get(), "signin-password", "a-fine-passphrase");
	click(widget.get(), "button-primary");
	REQUIRE(session.logged_in);
	CHECK_FALSE(live_region_says(widget.get(), signed_out_notice));

	click(widget.get(), "account-sign-out");
	REQUIRE(find_by_id(widget.get(), "signin-username") != nullptr);
	CHECK_FALSE(live_region_says(widget.get(), signed_out_notice));
}

TEST_CASE("a Dates and times save after the sign-in ended writes nothing and touches no widget")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfigured};

	int        saved_calls      = 0;
	int        signed_out_calls = 0;
	const auto widget = f.render([&] { ++saved_calls; }, [&] { ++signed_out_calls; });

	// Another device ends this sign-in (a claim, a reset, a Sign out there).
	f.db.delete_session_token(f.raw_token);

	combo_box(widget.get(), "prefs-clock")->setCurrentIndex(1);
	change(widget.get(), "prefs-clock");

	CHECK(signed_out_calls == 1);
	CHECK(saved_calls == 0);
	CHECK_FALSE(f.session.logged_in);
	CHECK_FALSE(f.db.display_prefs_of(f.user_id).clock_24h);
	CHECK(render(*widget).find("Saved.") == std::string::npos);
}

TEST_CASE("Sign out after the sign-in ended elsewhere leaves the cookie, and is the ended sign-in's path")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfigured};

	int        sign_out_calls   = 0;
	int        signed_out_calls = 0;
	const auto widget           = make_members_section(
	  members_gate_section(), f.db, f.session, f.ip_limiter, f.username_limiter, f.email_limiter,
	  f.reset_limiter, "203.0.113.10", [](const std::string&) {}, [&] { ++sign_out_calls; }, f.tasks_store,
	  f.mail_service, "https://northtownrobotics.com", {}, {}, [&] { ++signed_out_calls; });

	// A password change in a sibling tab (or another browser's claim) ended
	// this sign-in; the cookie may now hold a newer one, which the stale
	// tab's Sign out must not remove.
	f.db.delete_session_token(f.raw_token);
	click(widget.get(), "account-sign-out");

	CHECK(signed_out_calls == 1);
	CHECK(sign_out_calls == 0);
	CHECK_FALSE(f.session.logged_in);
}

TEST_CASE("Sign out on a live sign-in is the ordinary Sign out")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfigured};

	int        sign_out_calls   = 0;
	int        signed_out_calls = 0;
	const auto widget           = make_members_section(
	  members_gate_section(), f.db, f.session, f.ip_limiter, f.username_limiter, f.email_limiter,
	  f.reset_limiter, "203.0.113.10", [](const std::string&) {}, [&] { ++sign_out_calls; }, f.tasks_store,
	  f.mail_service, "https://northtownrobotics.com", {}, {}, [&] { ++signed_out_calls; });

	click(widget.get(), "account-sign-out");

	CHECK(sign_out_calls == 1);
	CHECK(signed_out_calls == 0);
	CHECK_FALSE(f.session.logged_in);
	CHECK(find_by_id(widget.get(), "signin-username") != nullptr);
}

TEST_CASE("the Signing in card offers Change password, as a link to its own page without JavaScript")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication           app{env};
	board_member_fixture       f;
	const auto                 widget = f.render();

	auto* const card = find_by_id(widget.get(), "signin-card");
	REQUIRE(card != nullptr);
	CHECK(render(*card).find("Password: set") != std::string::npos);
	// No scripts, so the slot holds the link.
	CHECK(find_by_id(widget.get(), "change-password-open") == nullptr);
	auto* const link = dynamic_cast<Wt::WAnchor*>(find_by_id(widget.get(), "change-password-link"));
	REQUIRE(link != nullptr);
	INFO(link->link().url());
	CHECK(link->link().url().find("account/password") != std::string::npos);
	CHECK(link->text().toUTF8() == "Change password…");
	// The popup is built with the account panel, and starts closed and empty.
	auto* const dialog = find_by_id(widget.get(), "change-password-dialog");
	REQUIRE(dialog != nullptr);
	CHECK(render(*dialog).find("change-password-current") == std::string::npos);
}

TEST_CASE("with JavaScript, Change password opens the popup, and a change is confirmed on the card once it closes")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f;
	const auto                 widget = f.render();
	const auto                 other  = f.db.create_session_token(f.user_id);

	CHECK(find_by_id(widget.get(), "change-password-link") == nullptr);
	click(widget.get(), "change-password-open");
	auto* const dialog = dynamic_cast<ui::modal_dialog*>(find_by_id(widget.get(), "change-password-dialog"));
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());

	type_into(widget.get(), "change-password-current", "a-fine-passphrase");
	type_into(widget.get(), "change-password-new", "another-fine-passphrase");
	type_into(widget.get(), "change-password-again", "another-fine-passphrase");
	click(widget.get(), "change-password-submit");

	CHECK_FALSE(dialog->is_open());
	// Emptied on close: nothing typed stays in the closed popup.
	CHECK(find_by_id(widget.get(), "change-password-current") == nullptr);
	auto* const status = dynamic_cast<Wt::WText*>(find_by_id(widget.get(), "signin-card-status"));
	REQUIRE(status != nullptr);
	CHECK(status->text().toUTF8() == ui::change_password_form::success_message);

	auth::session_data check;
	CHECK(f.db.authenticate("alice", "another-fine-passphrase", check));
	CHECK(f.db.verify_session_token(f.raw_token, check));
	CHECK_FALSE(f.db.verify_session_token(other, check));
}

namespace
{
	// The text of the plain WText carrying `id`.
	std::string text_of_id(Wt::WWidget* root, const std::string& id)
	{
		auto* const text = dynamic_cast<Wt::WText*>(find_by_id(root, id));
		REQUIRE(text != nullptr);
		return text->text().toUTF8();
	}

	// The letters drawn in the header card's badge.
	std::string badge_letters(Wt::WWidget* root)
	{
		auto* const badge = find_by_style_class(root, "account-initials");
		REQUIRE(badge != nullptr);
		return render(*badge);
	}

	// A coach takes alice's name permission away, and alice's session is read
	// again, as her next page load would.
	void remove_name_permission(board_member_fixture& f)
	{
		const auto coach = make_signed_up_user(f.db, "coach", auth::role::coach, "a-steady-river-phrase");
		REQUIRE(f.db.set_name_self_service(auth::actor::user(coach), f.user_id, false));
		REQUIRE(f.db.verify_session_token(f.raw_token, f.session));
		REQUIRE_FALSE(auth::can(f.session.capabilities, auth::capability::change_own_name));
	}
} // namespace

TEST_CASE("Signing in shows the name and 'Change name…'")
{
	SECTION("with JavaScript, a button that opens the popup")
	{
		Wt::Test::WTestEnvironment env;
		Wt::WApplication           app{env};
		board_member_fixture       f;
		const auto                 widget = f.render();

		CHECK(text_of_id(widget.get(), "signin-name") == "alice");
		auto* const open = dynamic_cast<Wt::WPushButton*>(find_by_id(widget.get(), "change-name-open"));
		REQUIRE(open != nullptr);
		CHECK(open->text().toUTF8() == "Change name…");
		CHECK(find_by_id(widget.get(), "change-name-link") == nullptr);
		CHECK(find_by_id(widget.get(), "change-name-coach-note") == nullptr);
		// The popup is there, closed and empty.
		auto* const dialog = dynamic_cast<ui::modal_dialog*>(find_by_id(widget.get(), "change-name-dialog"));
		REQUIRE(dialog != nullptr);
		CHECK_FALSE(dialog->is_open());
		CHECK(dialog->title() == "Change name");
		CHECK(find_by_id(widget.get(), "change-name-field") == nullptr);
	}
	SECTION("without JavaScript, a link to /account/name")
	{
		Wt::Test::WTestEnvironment env;
		env.setAjax(false);
		Wt::WApplication     app{env};
		board_member_fixture f;
		const auto           widget = f.render();

		CHECK(text_of_id(widget.get(), "signin-name") == "alice");
		CHECK(find_by_id(widget.get(), "change-name-open") == nullptr);
		auto* const link = dynamic_cast<Wt::WAnchor*>(find_by_id(widget.get(), "change-name-link"));
		REQUIRE(link != nullptr);
		CHECK(link->text().toUTF8() == "Change name…");
		CHECK(link->link().url().find("account/name") != std::string::npos);
	}
}

TEST_CASE("without change_own_name the card says 'Your name can be changed by a coach.' and has no button")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f;
	remove_name_permission(f);
	const auto widget = f.render();

	CHECK(text_of_id(widget.get(), "signin-name") == "alice");
	CHECK(text_of_id(widget.get(), "change-name-coach-note") == "Your name can be changed by a coach.");
	CHECK(find_by_id(widget.get(), "change-name-open") == nullptr);
	CHECK(find_by_id(widget.get(), "change-name-link") == nullptr);
}

TEST_CASE("a refused name keeps the typing and shows the sentence")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f;
	const auto                 widget = f.render();

	click(widget.get(), "change-name-open");
	auto* const dialog = dynamic_cast<ui::modal_dialog*>(find_by_id(widget.get(), "change-name-dialog"));
	REQUIRE(dialog != nullptr);
	REQUIRE(dialog->is_open());
	auto* const field = dynamic_cast<Wt::WLineEdit*>(find_by_id(widget.get(), "change-name-field"));
	REQUIRE(field != nullptr);
	CHECK(field->text().toUTF8() == "alice");

	type_into(widget.get(), "change-name-field", "alice@example.org");
	click(widget.get(), "change-name-save");

	CHECK(dialog->is_open());
	CHECK(field->text().toUTF8() == "alice@example.org");
	CHECK(summary_of(widget.get(), "change-name-summary") == "A name cannot contain @.");
	CHECK(f.db.find_user_by_id(f.user_id)->display_name == "alice");
	CHECK(f.session.display_name == "alice");
	CHECK(text_of_id(widget.get(), "signin-name") == "alice");

	SECTION("a name another account holds gets the taken sentence, naming nobody")
	{
		make_signed_up_user(f.db, "samwise", auth::role::student, "a-third-passphrase");
		type_into(widget.get(), "change-name-field", "SAMWISE");
		click(widget.get(), "change-name-save");
		CHECK(dialog->is_open());
		CHECK(field->text().toUTF8() == "SAMWISE");
		CHECK(summary_of(widget.get(), "change-name-summary") == "That name is already in use. Choose another.");
	}
}

TEST_CASE("a saved name updates the header card's name and initials")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f;
	const auto                 widget = f.render();
	CHECK(badge_letters(widget.get()).find(">A<") != std::string::npos);

	click(widget.get(), "change-name-open");
	type_into(widget.get(), "change-name-field", "  Samwise   Gamgee ");
	click(widget.get(), "change-name-save");

	auto* const dialog = dynamic_cast<ui::modal_dialog*>(find_by_id(widget.get(), "change-name-dialog"));
	REQUIRE(dialog != nullptr);
	CHECK_FALSE(dialog->is_open());
	// Emptied on close.
	CHECK(find_by_id(widget.get(), "change-name-field") == nullptr);

	CHECK(f.db.find_user_by_id(f.user_id)->display_name == "Samwise Gamgee");
	CHECK(f.session.display_name == "Samwise Gamgee");
	auto* const who = dynamic_cast<Wt::WText*>(find_by_style_class(widget.get(), "account-identity"));
	REQUIRE(who != nullptr);
	CHECK(who->text().toUTF8() == "Samwise Gamgee");
	CHECK(badge_letters(widget.get()).find(">SG<") != std::string::npos);
	CHECK(text_of_id(widget.get(), "signin-name") == "Samwise Gamgee");
	CHECK(text_of_id(widget.get(), "signin-card-status") == "Name changed.");

	// One history row, by the account itself.
	const auto history = f.db.name_history(f.user_id);
	REQUIRE(history.size() == 1);
	CHECK(history.front().old_name == "alice");
	CHECK(history.front().new_name == "Samwise Gamgee");

	// Opened again, it holds the new name.
	click(widget.get(), "change-name-open");
	auto* const field = dynamic_cast<Wt::WLineEdit*>(find_by_id(widget.get(), "change-name-field"));
	REQUIRE(field != nullptr);
	CHECK(field->text().toUTF8() == "Samwise Gamgee");
}

TEST_CASE("Change name's Save re-checks the sign-in first, and saves nothing once it has ended")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f;
	int                        signed_out_calls = 0;
	const auto                 widget           = f.render({}, [&] { ++signed_out_calls; });

	click(widget.get(), "change-name-open");
	type_into(widget.get(), "change-name-field", "Samwise");
	f.db.delete_session_token(f.raw_token);
	click(widget.get(), "change-name-save");

	CHECK(signed_out_calls == 1);
	CHECK(f.db.find_user_by_id(f.user_id)->display_name == "alice");
}

TEST_CASE("Change name's Save after a coach removed the permission is refused with the coach sentence")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f;
	const auto                 widget = f.render();

	click(widget.get(), "change-name-open");
	type_into(widget.get(), "change-name-field", "Samwise");
	const auto coach = make_signed_up_user(f.db, "coach", auth::role::coach, "a-steady-river-phrase");
	REQUIRE(f.db.set_name_self_service(auth::actor::user(coach), f.user_id, false));
	click(widget.get(), "change-name-save");

	CHECK(summary_of(widget.get(), "change-name-summary") == "Your name can be changed by a coach.");
	CHECK(f.db.find_user_by_id(f.user_id)->display_name == "alice");
}

TEST_CASE("/account/name: the form, and once saved, Name changed. and a way back")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication     app{env};
	board_member_fixture f;
	const auto           page = ui::make_change_name_page(f.db, f.session, ui::make_actor_check(f.db, f.session, [] {}));

	auto* const heading = dynamic_cast<Wt::WText*>(find_by_style_class(page.get(), "page-title"));
	REQUIRE(heading != nullptr);
	CHECK(heading->text().toUTF8() == "Change name");
	auto* const cancel = dynamic_cast<Wt::WAnchor*>(find_by_id(page.get(), "change-name-cancel"));
	REQUIRE(cancel != nullptr);
	CHECK(cancel->link().url().find("members") != std::string::npos);
	CHECK(find_by_id(page.get(), "change-name-done-back") == nullptr);

	type_into(page.get(), "change-name-field", "Samwise");
	click(page.get(), "change-name-save");

	CHECK(f.db.find_user_by_id(f.user_id)->display_name == "Samwise");
	CHECK(f.session.display_name == "Samwise");
	auto* const live = dynamic_cast<ui::name_form*>(find_by_id(page.get(), "change-name-form"));
	REQUIRE(live != nullptr);
	CHECK(live->status().live()->text().toUTF8() == "Name changed.");
	auto* const back = dynamic_cast<Wt::WAnchor*>(find_by_id(page.get(), "change-name-done-back"));
	REQUIRE(back != nullptr);
	CHECK(back->text().toUTF8() == "Back to My account");
}

TEST_CASE("/account/name: Save on the drawn name keeps a coach's rename made since, and writes no history")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication     app{env};
	board_member_fixture f;
	const auto           page = ui::make_change_name_page(f.db, f.session, ui::make_actor_check(f.db, f.session, [] {}));

	// The page holds "alice"; a coach renames the account meanwhile.
	const auto coach = make_signed_up_user(f.db, "coach", auth::role::coach, "a-steady-river-phrase");
	REQUIRE(f.db.set_display_name(auth::actor::user(coach), f.user_id, "Alice Moss").has_value());
	const auto before = f.db.name_history(f.user_id).size();

	click(page.get(), "change-name-save");

	CHECK(f.db.find_user_by_id(f.user_id)->display_name == "Alice Moss");
	CHECK(f.db.name_history(f.user_id).size() == before);
	CHECK(find_by_id(page.get(), "change-name-done-back") == nullptr);
	// The page says so and now holds the stored name.
	CHECK(summary_of(page.get(), "change-name-summary") == "This name was changed to Alice Moss since you opened the form.");
	auto* const field = dynamic_cast<Wt::WLineEdit*>(find_by_id(page.get(), "change-name-field"));
	REQUIRE(field != nullptr);
	CHECK(field->text().toUTF8() == "Alice Moss");
}

TEST_CASE("Change name's Save on the drawn name after a coach's rename shows the new name, and saves when sent again")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f;
	const auto                 widget = f.render();

	click(widget.get(), "change-name-open");
	const auto coach = make_signed_up_user(f.db, "coach", auth::role::coach, "a-steady-river-phrase");
	REQUIRE(f.db.set_display_name(auth::actor::user(coach), f.user_id, "Alice Moss").has_value());

	type_into(widget.get(), "change-name-field", "alice");
	click(widget.get(), "change-name-save");
	CHECK(f.db.find_user_by_id(f.user_id)->display_name == "Alice Moss");
	CHECK(summary_of(widget.get(), "change-name-summary") == "This name was changed to Alice Moss since you opened the form.");
	auto* const field = dynamic_cast<Wt::WLineEdit*>(find_by_id(widget.get(), "change-name-field"));
	REQUIRE(field != nullptr);
	CHECK(field->text().toUTF8() == "Alice Moss");

	type_into(widget.get(), "change-name-field", "alice");
	click(widget.get(), "change-name-save");
	CHECK(f.db.find_user_by_id(f.user_id)->display_name == "alice");
	CHECK(f.db.name_history(f.user_id).front().actor_id == f.user_id);
}

TEST_CASE("/account/name without change_own_name says so and holds no form")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication     app{env};
	board_member_fixture f;
	remove_name_permission(f);
	const auto page = ui::make_change_name_page(f.db, f.session, ui::make_actor_check(f.db, f.session, [] {}));

	auto* const heading = dynamic_cast<Wt::WText*>(find_by_style_class(page.get(), "page-title"));
	REQUIRE(heading != nullptr);
	CHECK(heading->text().toUTF8() == "Change name");
	CHECK(text_of_id(page.get(), "change-name-coach-note") == "Your name can be changed by a coach.");
	CHECK(find_by_id(page.get(), "change-name-field") == nullptr);
	CHECK(find_by_id(page.get(), "change-name-save") == nullptr);
	CHECK(find_by_id(page.get(), "change-name-done-back") != nullptr);
}

TEST_CASE("a drafter and an uploader get Site admin, linking to /admin")
{
	// Their admin access comes from a grant, not from administer_site: the
	// drafter lands on the overview, the uploader on Photos (/admin sends
	// them there). Built by hand: the links follow capabilities.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter ip_limiter{100};
	contact::rate_limiter username_limiter{10};
	contact::rate_limiter email_limiter{5};
	contact::rate_limiter reset_limiter{5};
	tasks::task_db         tasks_store{":memory:"};
	mail::config           mail_cfg;
	mail::service          mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};

	for(const auto& held: {auth::to_set(auth::capability::draft_content) | auth::to_set(auth::capability::upload_photos),
	                       auth::to_set(auth::capability::upload_photos)})
	{
		auth::session_data session;
		session.logged_in    = true;
		session.user_id      = 1;
		session.username     = "ava";
		session.display_name = "Ava";
		session.user_role    = auth::role::student;
		session.capabilities = held;
		db.create_session_token(session);

		const auto widget = make_members_section(
		  members_gate_section(), db, session, ip_limiter, username_limiter, email_limiter, reset_limiter, "203.0.113.10", [](const std::string&) {}, [] {},
		  tasks_store, mail_service, "https://northtownrobotics.com");

		auto* const site = dynamic_cast<Wt::WAnchor*>(find_by_style_class(widget.get(), "account-site-admin"));
		REQUIRE(site != nullptr);
		CHECK(site->text().toUTF8() == "Site admin");
		CHECK(site->link().url().ends_with("admin"));
		CHECK(find_by_style_class(widget.get(), "account-manage") == nullptr);
	}
}

// ── Signing in with Google (spec 2026-12-08-google-sign-in) ──

namespace
{
	// A signed-out /members with Google on: the environment reads the three
	// google-oauth2 settings, as the server's does.
	struct google_gate_fixture
	{
		Wt::Test::WTestEnvironment               env{"", test_support::google_config_file()};
		Wt::WApplication                         app{env};
		std::unique_ptr<auth::google_sign_in>    google{auth::google_sign_in::from_config(std::nullopt)};
		auth::user_db                            db{":memory:"};
		auth::session_data                       session;
		contact::rate_limiter                    ip_limiter{100};
		contact::rate_limiter                    username_limiter{10};
		contact::rate_limiter                    email_limiter{5};
		contact::rate_limiter                    reset_limiter{5};
		tasks::task_db                           tasks_store{":memory:"};
		mail::config                             mail_cfg;
		mail::service                            mail_service{mail_cfg, ":memory:", "https://northtownrobotics.com"};
		std::vector<std::string>                 tokens;
		// The tab's return page the app hands a press (render_context::
		// google_return), and how often it was asked.
		auth::tab_return                         kept{"/tasks", 0};
		int                                      asked{0};

		std::unique_ptr<Wt::WWidget> render(bool with_google = true)
		{
			REQUIRE(google != nullptr);
			return make_members_section(members_gate_section(), db, session, ip_limiter, username_limiter,
			                            email_limiter, reset_limiter, "203.0.113.10",
			                            [this](const std::string& token) { tokens.push_back(token); }, [] {},
			                            tasks_store, mail_service, "https://northtownrobotics.com", {}, {}, {},
			                            with_google ? google.get() : nullptr, [this] {
				                            ++asked;
				                            return kept;
			                            });
		}
	};

	long long now_ms_for_test()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(
		         std::chrono::system_clock::now().time_since_epoch())
		  .count();
	}

	auth::google_answer google_said(const std::string& sub, const std::string& email)
	{
		return {auth::google_answer::kind::identity, {sub, email}};
	}

	auth::google_answer google_said(auth::google_answer::kind what)
	{
		return {what, {}};
	}
} // namespace

TEST_CASE("signed out, Sign in with Google sits above the form only when Google is on")
{
	google_gate_fixture f;

	const auto off = f.render(false);
	CHECK(find_by_id(off.get(), "signin-google") == nullptr);
	CHECK(render(*off).find("Google") == std::string::npos);

	const auto on     = f.render();
	auto* const button = dynamic_cast<Wt::WPushButton*>(find_by_id(on.get(), "signin-google"));
	REQUIRE(button != nullptr);
	CHECK(button->text().toUTF8() == "Sign in with Google");
	const auto html = render(*on);
	const auto at_google   = html.find("id=\"signin-google\"");
	const auto at_username = html.find("id=\"signin-username\"");
	REQUIRE(at_google != std::string::npos);
	REQUIRE(at_username != std::string::npos);
	CHECK(at_google < at_username);
	// The username field keeps the page's first focus.
	CHECK(find_by_id(on.get(), "signin-username")->hasFocus());
}

TEST_CASE("an unlinked Google account is refused in the sign-in form's summary")
{
	google_gate_fixture f;
	make_signed_up_user(f.db, "alice", auth::role::student, "a-fine-passphrase");
	const auto widget = f.render();
	auto* const section = dynamic_cast<members_section*>(widget.get());
	REQUIRE(section != nullptr);

	section->google_answered(google_said("sub-nobody", "nobody@school.example"));

	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(widget.get(), "signin-summary"));
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isHidden());
	CHECK(summary->text().toUTF8() ==
	      "That Google account isn't linked to an account here. Sign in with your password and link it in My "
	      "account, or ask a coach for a claim link.");
	CHECK(summary->hasFocus());
	CHECK_FALSE(f.session.logged_in);
	CHECK(f.tokens.empty());
	CHECK(find_by_id(widget.get(), "signin-username") != nullptr);
}

TEST_CASE("a Google answer that failed says so and signs nobody in")
{
	google_gate_fixture f;
	const auto widget = f.render();
	auto* const section = dynamic_cast<members_section*>(widget.get());
	REQUIRE(section != nullptr);

	section->google_answered(google_said(auth::google_answer::kind::failed));

	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(widget.get(), "signin-summary"));
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isHidden());
	CHECK(summary->text().toUTF8() == std::string{auth::google_failed_sentence});
	CHECK_FALSE(f.session.logged_in);
	CHECK(f.tokens.empty());
}

TEST_CASE("a cancel at Google says so and signs nobody in")
{
	google_gate_fixture f;
	const auto widget = f.render();
	auto* const section = dynamic_cast<members_section*>(widget.get());
	REQUIRE(section != nullptr);

	section->google_answered(google_said(auth::google_answer::kind::cancelled));

	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(widget.get(), "signin-summary"));
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isHidden());
	CHECK(summary->text().toUTF8() == "Google sign-in was cancelled. Nothing was changed.");
	CHECK_FALSE(f.session.logged_in);
	CHECK(f.tokens.empty());
}

TEST_CASE("a linked Google account is handed to the finish step, never signed in on this session")
{
	google_gate_fixture f;
	const auto id = make_signed_up_user(f.db, "alice", auth::role::student, "a-fine-passphrase");
	REQUIRE(f.db.link_google(id, "a-fine-passphrase", {"sub-alice", "alice@school.example"}).error ==
	        auth::credential_error::none);
	f.kept.user_id      = id;
	const auto widget   = f.render();
	auto* const section = dynamic_cast<members_section*>(widget.get());
	REQUIRE(section != nullptr);

	click(widget.get(), "signin-google");
	section->google_answered(google_said("sub-alice", "alice@school.example"));

	// This Wt session stays signed out, and no token is made here: only the
	// browser holding the press's nonce takes the sign-in, in a new session.
	CHECK_FALSE(f.session.logged_in);
	CHECK(f.tokens.empty());
	// Where it lands follows the return path's rule: the tab's page is asked
	// for once, and it is this account's.
	CHECK(f.asked == 1);
	auto* const link = dynamic_cast<Wt::WAnchor*>(find_by_id(widget.get(), "signin-google-continue-link"));
	REQUIRE(link != nullptr);
	CHECK(link->link().url().starts_with("/oauth2callback/finish?press="));
	CHECK(find_by_id(widget.get(), "signin-google-continue")->attributeValue("role").toUTF8() == "status");
	// What was handed over: this account, by this Google account, landing on
	// the return path's page.
	const auto handle  = link->link().url().substr(link->link().url().find("?press=") + 7);
	const auto waiting = auth::google_returns::shared().waiting_for(handle);
	REQUIRE(waiting.has_value());
	CHECK(waiting->user_id == id);
	CHECK(waiting->identity.sub == "sub-alice");
	CHECK(waiting->landing == "/tasks");
	// And handed on, for a finish that refuses.
	CHECK(waiting->kept.path == "/tasks");
	CHECK(waiting->kept.user_id == id);
	CHECK_FALSE(waiting->claimed);
}

TEST_CASE("a Google sign-in spends neither password limiter")
{
	google_gate_fixture f;
	const auto id = make_signed_up_user(f.db, "alice", auth::role::student, "a-fine-passphrase");
	REQUIRE(f.db.link_google(id, "a-fine-passphrase", {"sub-alice", "alice@school.example"}).error ==
	        auth::credential_error::none);
	// Limiters that refuse everything: a password sign-in would be refused.
	contact::rate_limiter spent_ip{0};
	contact::rate_limiter spent_username{0};
	REQUIRE_FALSE(spent_ip.allow("203.0.113.10", now_ms_for_test()));
	const auto widget = make_members_section(members_gate_section(), f.db, f.session, spent_ip, spent_username,
	                                         f.email_limiter, f.reset_limiter, "203.0.113.10",
	                                         [&f](const std::string& token) { f.tokens.push_back(token); }, [] {},
	                                         f.tasks_store, f.mail_service, "https://northtownrobotics.com", {}, {}, {},
	                                         f.google.get());
	click(widget.get(), "signin-google");
	dynamic_cast<members_section*>(widget.get())->google_answered(google_said("sub-alice", "alice@school.example"));
	CHECK(find_by_id(widget.get(), "signin-google-continue-link") != nullptr);
	CHECK(find_by_id(widget.get(), "signin-summary")->isHidden());
}

// ── My account's ways in (spec 2026-12-08-google-sign-in, Task 4) ──

namespace
{
	// google_gate_fixture, signed in as alice (a password) in this browser.
	struct google_account_fixture: google_gate_fixture
	{
		long long   user_id{0};
		std::string this_token;
		std::string other_token;

		google_account_fixture()
		{
			user_id = make_signed_up_user(db, "alice", auth::role::mentor, "a-fine-passphrase");
			REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));
			session.browser_id = "this-browser";
			this_token         = db.create_session_token(session);
			auth::session_data other;
			REQUIRE(db.authenticate("alice", "a-fine-passphrase", other));
			other.browser_id = "other-browser";
			other_token      = db.create_session_token(other);
		}

		bool signed_in(const std::string& token)
		{
			auth::session_data out;
			return db.verify_session_token(token, out);
		}
	};
} // namespace

TEST_CASE("My account offers Link Google account only while Google is on")
{
	google_account_fixture f;
	const auto             on = f.render();
	REQUIRE(find_by_id(on.get(), "google-link-open") != nullptr);
	CHECK(find_by_id(on.get(), "google-unlink-open") == nullptr);
	CHECK(find_by_id(on.get(), "password-remove-open") == nullptr);

	const auto off = f.render(false);
	CHECK(find_by_id(off.get(), "google-link-open") == nullptr);
	CHECK(render(*off).find("Google") == std::string::npos);
}

TEST_CASE("Unlink Google… asks for the password, then asks, and the card follows in place")
{
	google_account_fixture f;
	REQUIRE(f.db.link_google(f.user_id, "a-fine-passphrase", {"sub-alice", "alice@school.example"}).error ==
	        auth::credential_error::none);
	const auto widget = f.render();
	auto* const status = dynamic_cast<Wt::WText*>(find_by_id(widget.get(), "signin-google-status"));
	REQUIRE(status != nullptr);
	CHECK(status->text().toUTF8() == "Linked to alice@school.example");
	REQUIRE(find_by_id(widget.get(), "password-remove-open") != nullptr);

	click(widget.get(), "google-unlink-open");
	auto* const dialog = dynamic_cast<ui::modal_dialog*>(find_by_id(widget.get(), "signin-method-dialog"));
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	type_into(widget.get(), "google-unlink-current", "a-fine-passphrase");
	click(widget.get(), "google-unlink-submit");
	auto* const confirm = dynamic_cast<ui::modal_dialog*>(find_by_id(widget.get(), "account-page-confirm"));
	REQUIRE(confirm != nullptr);
	CHECK(confirm->is_open());
	CHECK(f.db.find_by_google("sub-alice").has_value());

	// A second press at once is ignored; one after the guard is not.
	click(widget.get(), "google-unlink-action");
	CHECK(f.db.find_by_google("sub-alice").has_value());
	std::this_thread::sleep_for(std::chrono::milliseconds{1100});
	click(widget.get(), "google-unlink-action");

	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
	CHECK(f.signed_in(f.this_token));
	CHECK_FALSE(f.signed_in(f.other_token));
	CHECK_FALSE(dialog->is_open());
	CHECK(find_by_id(widget.get(), "google-unlink-open") == nullptr);
	CHECK(find_by_id(widget.get(), "google-link-open") != nullptr);
	auto* const live = dynamic_cast<Wt::WText*>(find_by_id(widget.get(), "signin-card-status"));
	REQUIRE(live != nullptr);
	CHECK(live->text().toUTF8() ==
	      "Google unlinked. You've been signed out everywhere else; tabs in this browser stay signed in.");
}

TEST_CASE("a Google-only account has no Change password, says how to add one, and its summary says so")
{
	google_gate_fixture f;
	const auto          made = f.db.create_user("gina", "Gina", auth::role::student, auth::actor::system());
	REQUIRE(made.has_value());
	REQUIRE(f.db.redeem_claim_with_google(made->claim_token, {"sub-gina", "gina@school.example"}, std::nullopt).error ==
	        auth::claim_error::none);
	REQUIRE(sign_in_for_test(f.db, made->user_id, f.session));
	const auto widget = f.render();
	CHECK(find_by_id(widget.get(), "change-password-open") == nullptr);
	CHECK(find_by_id(widget.get(), "password-remove-open") == nullptr);
	CHECK(find_by_id(widget.get(), "google-unlink-open") == nullptr);
	CHECK(find_by_id(widget.get(), "signin-add-password-note") != nullptr);
	auto* const summary = dynamic_cast<Wt::WText*>(find_by_style_class(widget.get(), "account-summary"));
	REQUIRE(summary != nullptr);
	CHECK(summary->text().toUTF8().find("password not set") != std::string::npos);
}

TEST_CASE("signing out on the tab forgets a Link Google press, so a late answer links nothing")
{
	google_account_fixture f;
	const auto             widget  = f.render();
	auto* const            section = dynamic_cast<members_section*>(widget.get());
	REQUIRE(section != nullptr);
	auto mark = ui::prove(ui::sign_in_methods_deps{.users                  = f.db,
	                                               .session                = f.session,
	                                               .login_ip_limiter       = f.ip_limiter,
	                                               .login_username_limiter = f.username_limiter,
	                                               .source_ip              = "203.0.113.10",
	                                               .mail                   = f.mail_service,
	                                               .check                  = {},
	                                               .google                 = f.google.get(),
	                                               .clock                  = {}},
	                      "a-fine-passphrase");
	REQUIRE(mark.has_value());
	bool called = false;
	section->link_runner_for_test().start_for_test(*mark, [&](bool, std::string_view) { called = true; });

	REQUIRE(section->link_runner_for_test().pending());
	click(widget.get(), "account-sign-out");
	CHECK_FALSE(f.session.logged_in);
	// The proof is gone with the sign-in, not merely unusable.
	CHECK_FALSE(section->link_runner_for_test().pending());
	section->link_runner_for_test().answered({auth::google_answer::kind::identity, {"sub-alice", "a@school.example"}});
	CHECK_FALSE(called);
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
}

// Students have no email address (spec 2026-12-09-students-no-email): My
// account offers a Student no address and no daily summary, and says who to
// ask instead.

TEST_CASE("a Student's My account offers no email panel and no digest time, and says to ask a coach")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfirmed, auth::role::student};

	const auto widget = f.render();

	CHECK(find_by_id(widget.get(), "email-address") == nullptr);
	CHECK(find_by_id(widget.get(), "email-save") == nullptr);
	CHECK(find_by_id(widget.get(), "email-status") == nullptr);
	CHECK(find_by_style_class(widget.get(), "account-email") == nullptr);
	CHECK(find_by_id(widget.get(), "task-pref-digest-at") == nullptr);
	CHECK(find_by_id(widget.get(), "task-pref-digest-note") == nullptr);
	// The bell's two watch settings stay: they need no mail.
	CHECK(find_by_id(widget.get(), "task-pref-watch-on-assign") != nullptr);
	CHECK(find_by_id(widget.get(), "task-pref-watch-on-create") != nullptr);

	auto* const note = dynamic_cast<Wt::WText*>(find_by_id(widget.get(), "signin-student-note"));
	REQUIRE(note != nullptr);
	CHECK(note->text().toUTF8() == "Ask a coach if you need a new link to sign in.");
	// Inside the Signing in card, under its heading.
	auto* const card = find_by_id(widget.get(), "signin-card");
	REQUIRE(card != nullptr);
	CHECK(find_by_id(card, "signin-student-note") == note);
}

TEST_CASE("a Student's note is shown when mail is not configured too")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfigured, auth::role::student};

	const auto widget = f.render();
	CHECK(find_by_id(widget.get(), "signin-student-note") != nullptr);
	CHECK(find_by_id(widget.get(), "email-address") == nullptr);
}

TEST_CASE("a mentor keeps the email panel and the digest time, with no Student note")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfirmed};

	const auto widget = f.render();
	CHECK(find_by_id(widget.get(), "email-address") != nullptr);
	CHECK(find_by_id(widget.get(), "task-pref-digest-at") != nullptr);
	CHECK(find_by_id(widget.get(), "signin-student-note") == nullptr);
}

TEST_CASE("saving a Student's task preferences leaves a stored digest time alone")
{
	// A digest time chosen before (as a mentor, say) is no mail now: a Student
	// has no verified address. Saving the watch boxes must not rewrite it.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfirmed, auth::role::student};

	tasks::user_prefs_entry chosen;
	chosen.digest_at_minutes = 7 * 60;
	f.tasks_store.set_prefs(f.user_id, chosen);

	const auto  widget     = f.render();
	auto* const assign_box = dynamic_cast<Wt::WCheckBox*>(find_by_id(widget.get(), "task-pref-watch-on-assign"));
	REQUIRE(assign_box != nullptr);
	assign_box->setChecked(false);
	change(widget.get(), "task-pref-watch-on-assign");

	const auto after = f.tasks_store.prefs_for(f.user_id);
	CHECK(after.digest_at_minutes == 420);
	CHECK_FALSE(after.watch_on_assign);
}

TEST_CASE("a Student's header line names no email address")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfirmed, auth::role::student};

	CHECK(text_of(f.render().get(), "account-summary") == "alice · Student · password set");
}

TEST_CASE("the Forgot your password form tells students to ask a coach")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfirmed};
	auth::session_data         signed_out;

	const auto widget = make_members_section(members_gate_section(), f.db, signed_out, f.ip_limiter,
	                                         f.username_limiter, f.email_limiter, f.reset_limiter, "203.0.113.10",
	                                         [](const std::string&) {}, [] {}, f.tasks_store, f.mail_service,
	                                         "https://northtownrobotics.com");

	auto* const note = dynamic_cast<Wt::WText*>(find_by_id(widget.get(), "reset-student-note"));
	REQUIRE(note != nullptr);
	CHECK(note->text().toUTF8() == "Students: ask a coach for a new link.");
	CHECK(note->hasStyleClass("field-help"));
	// After the explanation, before the username field.
	const auto html = render(*widget);
	CHECK(html.find("ask a coach for a new link instead.") < html.find("id=\"reset-student-note\""));
	CHECK(html.find("id=\"reset-student-note\"") < html.find("id=\"reset-username\""));
}

TEST_CASE("an address saved from a page drawn before the account became a Student is refused with the sentence")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	board_member_fixture       f{digest_mail_state::unconfirmed};
	const auto coach = make_signed_up_user(f.db, "coach", auth::role::coach, "another-passphrase");

	const auto widget = f.render();
	REQUIRE(find_by_id(widget.get(), "email-address") != nullptr);
	REQUIRE(f.db.change_role(f.user_id, auth::role::student, auth::actor::user(coach)) == auth::admin_error::none);

	type_into(widget.get(), "email-address", "alice@example.org");
	click(widget.get(), "email-save");

	CHECK(summary_of(widget.get(), "email-summary") == std::string{auth::student_email_sentence});
	CHECK(f.db.email_for(f.user_id).address.empty());
}
