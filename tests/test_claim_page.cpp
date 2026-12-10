#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WAnchor.h>
#include <Wt/WEvent.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPasswordEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "auth/google_sign_in.hpp"
#include "auth/password_rules.hpp"
#include "auth/user_db.hpp"
#include "google_config.hpp"
#include "pages/claim_page.hpp"

namespace
{
	int count_headings(Wt::WWidget* widget, const std::string& tag)
	{
		int found = 0;
		if(auto* const text = dynamic_cast<Wt::WText*>(widget); text != nullptr && text->htmlTagName() == tag)
		{
			++found;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				found += count_headings(container->widget(i), tag);
			}
		}
		return found;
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

	// Both password fields, as a person who typed the same thing twice.
	void fill_passwords(Wt::WWidget* page, const std::string& value, const std::string& again)
	{
		dynamic_cast<Wt::WLineEdit*>(find_by_id(page, "claim-password"))->setValueText(value);
		dynamic_cast<Wt::WLineEdit*>(find_by_id(page, "claim-password-again"))->setValueText(again);
	}

	void fill_passwords(Wt::WWidget* page, const std::string& value)
	{
		fill_passwords(page, value, value);
	}

	Wt::WWidget* find_by_style_class(Wt::WWidget* widget, const std::string& style_class)
	{
		if(widget->styleClass().toUTF8().find(style_class) != std::string::npos)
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
} // namespace

// Every state of this page must carry exactly one <h1>. Under the e2e suite's
// now-unfiltered axe rule set, a page with none is a page-has-heading-one
// violation -- and the state where it went missing was the worst possible one
// for a screen-reader user to land in.

TEST_CASE("the claim form has exactly one h1")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page page{created->claim_token, db, [] {}};
	CHECK(count_headings(&page, "h1") == 1);
	CHECK(find_by_id(&page, "claim-password") != nullptr);
}

TEST_CASE("the claim password field is a password input, not a text input")
{
	// A text input would show the new password on screen. WPasswordEdit rather
	// than WLineEdit::setEchoMode, which Wt 4.13 deprecates.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page  page{created->claim_token, db, [] {}};
	auto* const password = dynamic_cast<Wt::WPasswordEdit*>(find_by_id(&page, "claim-password"));
	REQUIRE(password != nullptr);
	CHECK(password->attributeValue("autocomplete").toUTF8() == "new-password");

	std::stringstream out;
	page.htmlText(out);
	const auto input = input_element(out.str(), "claim-password");
	REQUIRE_FALSE(input.empty());
	CHECK(input.find(R"(type="password")") != std::string::npos);
	CHECK(input.find(R"(required="required")") != std::string::npos);
	// No Wt validator tooltip: required-ness is reported by this project's
	// own error element, not by a second, competing message from Wt. Wt
	// leaves an empty title="" behind, which says nothing to anyone.
	INFO(input);
	const auto title = input.find(R"(title=")");
	CHECK((title == std::string::npos || input.compare(title, 8, R"(title="")") == 0));
}

TEST_CASE("an invalid claim link still has an h1")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};

	claim_page page{std::string(64, '0'), db, [] {}};
	CHECK(count_headings(&page, "h1") == 1);
}

TEST_CASE("a claim link invalidated while the form sits open still leaves an h1")
{
	// The regression. The page rebuilds itself in place -- clear() then
	// build_X() -- and build_done() re-added the heading after its clear()
	// while the invalid-token branch did not. So a member whose account was
	// deleted or re-provisioned between opening the form and submitting it
	// got a page with no <h1> at all.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    admin_id = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    created  = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page page{created->claim_token, db, [] {}};
	REQUIRE(find_by_id(&page, "claim-password") != nullptr);

	// The link stops working while the form is on screen. Deletion is one way
	// in; re-issuing the link (the reset path) is the other, and both land on
	// exactly this branch.
	REQUIRE(db.remove_user(created->user_id, auth::actor::user(admin_id)) == auth::admin_error::none);

	fill_passwords(&page, "a-fine-passphrase");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});

	CHECK(count_headings(&page, "h1") == 1);
	CHECK(find_by_id(&page, "claim-password") == nullptr);
}

TEST_CASE("the finished page has exactly one h1, not two")
{
	// build_done() adds its own heading after clear(). If the constructor's
	// heading ever came back alongside it, this state would carry two <h1>s
	// -- also an axe violation, and the mirror image of the bug above.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page page{created->claim_token, db, [] {}};

	fill_passwords(&page, "a-fine-passphrase");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});

	CHECK(count_headings(&page, "h1") == 1);
	CHECK(db.has_usable_credential(created->user_id));
}

TEST_CASE("a rejected password leaves the form, and its single h1, in place")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page page{created->claim_token, db, [] {}};

	fill_passwords(&page, "short");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});

	CHECK(count_headings(&page, "h1") == 1);
	// The link is not consumed, so the member can simply try again.
	CHECK(find_by_id(&page, "claim-password") != nullptr);
	CHECK(db.claim_token_user(created->claim_token) == created->user_id);
}

TEST_CASE("a successful claim calls on_redeemed once, before the done state")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	int        calls = 0;
	claim_page page{created->claim_token, db, [&calls] { ++calls; }};

	fill_passwords(&page, "a-fine-passphrase");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});

	CHECK(calls == 1);
	CHECK(db.has_usable_credential(created->user_id));
}

TEST_CASE("a refused claim never calls on_redeemed")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    admin_id = db.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
	const auto    created  = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	int        calls = 0;
	claim_page page{created->claim_token, db, [&calls] { ++calls; }};

	// A weak password.
	fill_passwords(&page, "short");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});
	CHECK(calls == 0);

	// A link that stopped working while the form sat open.
	REQUIRE(db.remove_user(created->user_id, auth::actor::user(admin_id)) == auth::admin_error::none);
	fill_passwords(&page, "a-fine-passphrase");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});
	CHECK(calls == 0);

	// A spent token never builds a form to submit.
	claim_page spent{std::string(64, '0'), db, [&calls] { ++calls; }};
	CHECK(find_by_id(&spent, "claim-password") == nullptr);
	CHECK(calls == 0);
}

TEST_CASE("the done text says other browsers were signed out")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page page{created->claim_token, db, [] {}};
	fill_passwords(&page, "a-fine-passphrase");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});

	std::stringstream out;
	page.htmlText(out);
	CHECK(out.str().find("Any other browser signed in to this account has been signed out.") != std::string::npos);
}

// ── Choosing a name when claiming an account ──

namespace
{
	Wt::WLineEdit* line_edit(Wt::WWidget* page, const std::string& id)
	{
		return dynamic_cast<Wt::WLineEdit*>(find_by_id(page, id));
	}

	void submit_claim(claim_page& page, const std::string& password, const std::string& name)
	{
		fill_passwords(&page, password);
		auto* const field = line_edit(&page, "claim-name-field");
		REQUIRE(field != nullptr);
		field->setValueText(Wt::WString::fromUTF8(name));
		dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});
	}

	std::string rendered(claim_page& page)
	{
		std::stringstream out;
		page.htmlText(out);
		return out.str();
	}
} // namespace

TEST_CASE("the claim page shows Display name pre-filled with the current name")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice Moss", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page  page{created->claim_token, db, [] {}};
	auto* const field = line_edit(&page, "claim-name-field");
	REQUIRE(field != nullptr);
	CHECK(field->valueText().toUTF8() == "Alice Moss");
	CHECK(find_by_id(&page, "claim-name-hint") != nullptr);
	CHECK(field->attributeValue("aria-describedby").toUTF8() == "claim-name-hint claim-name-field-error");

	const auto html = rendered(page);
	CHECK(html.find("Display name") != std::string::npos);
	CHECK(html.find("Up to 40 characters. No @.") != std::string::npos);
	// Below the password field.
	CHECK(html.find(R"(id="claim-password")") < html.find(R"(id="claim-name-field")"));
	CHECK(html.find("Your name on the site") == std::string::npos);
}

TEST_CASE("a claim with the name blank or unchanged keeps the name and writes no history")
{
	for(const std::string typed: {"", "   ", "Alice Moss", " Alice   Moss "})
	{
		Wt::Test::WTestEnvironment env;
		Wt::WApplication           app{env};

		auth::user_db db{":memory:"};
		const auto    created = db.create_user("alice", "Alice Moss", auth::role::student, auth::actor::system());
		REQUIRE(created.has_value());

		claim_page page{created->claim_token, db, [] {}};
		submit_claim(page, "a-fine-passphrase", typed);

		CHECK(db.has_usable_credential(created->user_id));
		CHECK(db.find_user_by_id(created->user_id)->display_name == "Alice Moss");
		CHECK(db.name_history(created->user_id).empty());
	}
}

TEST_CASE("a claim with a changed name stores it and records the account as actor")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice Moss", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	int        calls = 0;
	claim_page page{created->claim_token, db, [&calls] { ++calls; }};
	submit_claim(page, "a-fine-passphrase", "  Ally   Moss ");

	CHECK(calls == 1);
	CHECK(db.has_usable_credential(created->user_id));
	CHECK(db.find_user_by_id(created->user_id)->display_name == "Ally Moss");
	const auto history = db.name_history(created->user_id);
	REQUIRE(history.size() == 1);
	CHECK(history.front().actor_id == created->user_id);
	CHECK(history.front().new_name == "Ally Moss");
}

TEST_CASE(
  "a refused name refuses the claim, keeps the token unspent, keeps the typed name and clears the passwords")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice Moss", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	int        calls = 0;
	claim_page page{created->claim_token, db, [&calls] { ++calls; }};
	submit_claim(page, "a-fine-passphrase", "alice@example.org");

	CHECK(calls == 0);
	CHECK(count_headings(&page, "h1") == 1);
	CHECK(db.claim_token_user(created->claim_token) == created->user_id);
	CHECK_FALSE(db.has_usable_credential(created->user_id));
	CHECK(db.find_user_by_id(created->user_id)->display_name == "Alice Moss");
	CHECK(db.name_history(created->user_id).empty());

	auto* const name = line_edit(&page, "claim-name-field");
	REQUIRE(name != nullptr);
	CHECK(name->valueText().toUTF8() == "alice@example.org");
	CHECK(name->attributeValue("aria-invalid").toUTF8() == "true");
	CHECK(line_edit(&page, "claim-password")->valueText().empty());

	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(&page, "claim-summary"));
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isHidden());
	CHECK(summary->text().toUTF8() == "A name cannot contain @.");

	// The same page, another name: the claim goes through.
	submit_claim(page, "a-fine-passphrase", "Ally Moss");
	CHECK(calls == 1);
	CHECK(db.find_user_by_id(created->user_id)->display_name == "Ally Moss");
}

TEST_CASE("a taken name on the claim page gives the taken sentence")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	REQUIRE(db.create_user("bob", "Bob Okafor", auth::role::student, auth::actor::system()).has_value());
	const auto created = db.create_user("alice", "Alice Moss", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page page{created->claim_token, db, [] {}};
	submit_claim(page, "a-fine-passphrase", "bob okafor");

	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(&page, "claim-summary"));
	REQUIRE(summary != nullptr);
	CHECK(summary->text().toUTF8() == "That name is already in use. Choose another.");
	CHECK(line_edit(&page, "claim-name-field")->valueText().toUTF8() == "bob okafor");
	CHECK(db.claim_token_user(created->claim_token) == created->user_id);
}

TEST_CASE("without change_own_name the claim page has no name field and says the name")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    coach = db.create_user("cass", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(coach.has_value());
	const auto created = db.create_user("alice", "Alice Moss", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	REQUIRE(db.set_name_self_service(auth::actor::user(coach->user_id), created->user_id, false));

	claim_page page{created->claim_token, db, [] {}};
	CHECK(find_by_id(&page, "claim-name-field") == nullptr);
	CHECK(rendered(page).find("Your name on the site: Alice Moss.") != std::string::npos);

	fill_passwords(&page, "a-fine-passphrase");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});
	CHECK(db.has_usable_credential(created->user_id));
	CHECK(db.name_history(created->user_id).empty());
}

TEST_CASE("a coach's rename after the claim page rendered survives a claim with the name untouched")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    coach = db.create_user("cass", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(coach.has_value());
	const auto created = db.create_user("alice", "Alice Moss", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page page{created->claim_token, db, [] {}};
	// The page holds "Alice Moss"; the coach renames the account meanwhile.
	REQUIRE(db.set_display_name(auth::actor::user(coach->user_id), created->user_id, "Ally Moss").has_value());
	const auto before = db.name_history(created->user_id).size();

	// The rendered name, as the field holds it (typed again with other
	// spacing, which normalizes to the same).
	fill_passwords(&page, "a-fine-passphrase");
	line_edit(&page, "claim-name-field")->setValueText(" Alice  Moss ");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});

	CHECK(db.has_usable_credential(created->user_id));
	CHECK(db.find_user_by_id(created->user_id)->display_name == "Ally Moss");
	CHECK(db.name_history(created->user_id).size() == before);
}

TEST_CASE("a weak password and a refused name are reported together, and the password is cleared")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice Moss", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page page{created->claim_token, db, [] {}};
	submit_claim(page, "short", "alice@example.org");

	CHECK(db.claim_token_user(created->claim_token) == created->user_id);
	CHECK(line_edit(&page, "claim-password")->attributeValue("aria-invalid").toUTF8() == "true");
	CHECK(line_edit(&page, "claim-name-field")->attributeValue("aria-invalid").toUTF8() == "true");
	CHECK(line_edit(&page, "claim-name-field")->valueText().toUTF8() == "alice@example.org");
	CHECK(line_edit(&page, "claim-password")->valueText().empty());

	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(&page, "claim-summary"));
	REQUIRE(summary != nullptr);
	const auto text = summary->text().toUTF8();
	CHECK(text.find(auth::password_message(auth::password_problem::too_short)) != std::string::npos);
	CHECK(text.find("A name cannot contain @.") != std::string::npos);
}

TEST_CASE("a weak password with a taken name reports both")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	REQUIRE(db.create_user("bob", "Bob Okafor", auth::role::student, auth::actor::system()).has_value());
	const auto created = db.create_user("alice", "Alice Moss", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page page{created->claim_token, db, [] {}};
	submit_claim(page, "short", "bob okafor");

	CHECK(line_edit(&page, "claim-name-field")->attributeValue("aria-invalid").toUTF8() == "true");
	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(&page, "claim-summary"));
	REQUIRE(summary != nullptr);
	CHECK(summary->text().toUTF8().find("That name is already in use. Choose another.") != std::string::npos);
}

TEST_CASE("a weak password alone clears the password field too")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice Moss", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page page{created->claim_token, db, [] {}};
	submit_claim(page, "short", "Alice Moss");

	CHECK(line_edit(&page, "claim-password")->valueText().empty());
	CHECK(line_edit(&page, "claim-name-field")->attributeValue("aria-invalid").toUTF8() != "true");
	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(&page, "claim-summary"));
	REQUIRE(summary != nullptr);
	CHECK(summary->text().toUTF8() == std::string{auth::password_message(auth::password_problem::too_short)});
}

// ── Setting up with Google (spec 2026-12-08-google-sign-in, "The claim page") ──

namespace
{
	struct google_claim_fixture
	{
		Wt::Test::WTestEnvironment            env{"", test_support::google_config_file()};
		Wt::WApplication                      app{env};
		std::unique_ptr<auth::google_sign_in> google{auth::google_sign_in::from_config(std::nullopt)};
		auth::user_db                         db{":memory:"};
		int                                   redeemed{0};

		std::unique_ptr<claim_page> open(const std::string& token)
		{
			REQUIRE(google != nullptr);
			return std::make_unique<claim_page>(token, db, [this] { ++redeemed; }, google.get());
		}
	};

	auth::google_answer google_said(const std::string& sub, const std::string& email)
	{
		return {auth::google_answer::kind::identity, {sub, email}};
	}

	Wt::WPushButton* google_button(Wt::WWidget* page)
	{
		return dynamic_cast<Wt::WPushButton*>(find_by_id(page, "claim-google"));
	}
} // namespace

TEST_CASE("the claim page offers Google only when Google is on")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	auth::user_db              db{":memory:"};
	const auto created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page page{created->claim_token, db, [] {}, nullptr};
	CHECK(google_button(&page) == nullptr);
	CHECK(rendered(page).find("Google") == std::string::npos);
}

TEST_CASE("the claim page puts the password first and \"or set up with Google\" after it")
{
	STATIC_CHECK_FALSE(auth::claim_google_first);

	google_claim_fixture f;
	const auto           created = f.db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	const auto page = f.open(created->claim_token);

	auto* const button = google_button(page.get());
	REQUIRE(button != nullptr);
	CHECK(button->text().toUTF8() == "or set up with Google");
	const auto html        = rendered(*page);
	const auto at_heading  = html.find("Set up with a password");
	const auto at_password = html.find(R"(id="claim-password")");
	const auto at_submit   = html.find("claim-submit");
	const auto at_google   = html.find(R"(id="claim-google")");
	REQUIRE(at_heading != std::string::npos);
	REQUIRE(at_google != std::string::npos);
	CHECK(at_heading < at_password);
	CHECK(at_password < at_submit);
	CHECK(at_submit < at_google);
	// The display name is shared by both ways, so it comes before either.
	CHECK(html.find(R"(id="claim-name-field")") < at_heading);
	CHECK(count_headings(page.get(), "h1") == 1);
}

TEST_CASE("a password reset link offers no Google")
{
	google_claim_fixture f;
	const auto           created = f.db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());
	REQUIRE(f.db.redeem_claim(created->claim_token, "a-fine-passphrase").error == auth::claim_error::none);
	REQUIRE(f.db.set_email(created->user_id, "ada@example.org", auth::actor::user(created->user_id)) ==
	        auth::email_error::none);
	const auto verify =
	  f.db.mint_verification_token(created->user_id, auth::actor::user(created->user_id), "ada@example.org");
	REQUIRE(verify.has_value());
	REQUIRE(f.db.redeem_verification(*verify));
	const auto reset = f.db.begin_password_reset("ada");
	REQUIRE(reset.has_value());

	const auto page = f.open(reset->raw_token);
	CHECK(find_by_id(page.get(), "claim-password") != nullptr);
	CHECK(google_button(page.get()) == nullptr);
}

TEST_CASE("a reset link for an account whose password was removed is no longer valid at once")
{
	google_claim_fixture f;
	const auto           created = f.db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());
	const auto id = created->user_id;
	REQUIRE(f.db.redeem_claim(created->claim_token, "a-fine-passphrase").error == auth::claim_error::none);
	REQUIRE(f.db.set_email(id, "ada@example.org", auth::actor::user(id)) == auth::email_error::none);
	const auto verify = f.db.mint_verification_token(id, auth::actor::user(id), "ada@example.org");
	REQUIRE(verify.has_value());
	REQUIRE(f.db.redeem_verification(*verify));
	const auto reset = f.db.begin_password_reset("ada");
	REQUIRE(reset.has_value());
	REQUIRE(f.db.link_google(id, "a-fine-passphrase", {"sub-ada", "ada@school.example"}).error ==
	        auth::credential_error::none);
	REQUIRE(f.db.remove_password(id, "", "", "a-fine-passphrase").error == auth::credential_error::none);

	const auto page = f.open(reset->raw_token);
	CHECK(find_by_id(page.get(), "claim-password") == nullptr);
	CHECK(google_button(page.get()) == nullptr);
	const auto html = rendered(*page);
	CHECK(html.find("This link is no longer valid.") != std::string::npos);
	CHECK(html.find("Choose a password") == std::string::npos);
	CHECK(count_headings(page.get(), "h1") == 1);
	// Opening it spends nothing.
	CHECK(f.db.claim_token_purpose(reset->raw_token) == auth::claim_purpose::reset);
}

TEST_CASE("setting up with Google spends the token, applies the typed name and signs in")
{
	google_claim_fixture f;
	const auto           created = f.db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	const auto page = f.open(created->claim_token);

	line_edit(page.get(), "claim-name-field")->setValueText("Alice Moss");
	auto* const button = google_button(page.get());
	REQUIRE(button != nullptr);
	button->clicked().emit(Wt::WMouseEvent{});
	// The process is under way: nothing is spent until Google answers.
	CHECK(f.db.claim_token_user(created->claim_token) == created->user_id);

	page->google_answered(google_said("sub-alice", "alice@school.example"));

	CHECK_FALSE(f.db.claim_token_user(created->claim_token).has_value());
	const auto linked = f.db.find_by_google("sub-alice");
	REQUIRE(linked.has_value());
	CHECK(linked->id == created->user_id);
	CHECK(linked->display_name == "Alice Moss");
	CHECK(f.redeemed == 1);
	CHECK(count_headings(page.get(), "h1") == 1);
	CHECK(find_by_id(page.get(), "claim-password") == nullptr);
	// On its way to the finish step, which signs this browser in.
	auto* const done = dynamic_cast<Wt::WText*>(find_by_id(page.get(), "claim-done"));
	REQUIRE(done != nullptr);
	CHECK(done->text().toUTF8() == "Your account is set up with Google. Signing you in…");
	auto* const link = dynamic_cast<Wt::WAnchor*>(find_by_id(page.get(), "claim-done-link"));
	REQUIRE(link != nullptr);
	CHECK(link->link().url().starts_with("/oauth2callback/finish?press="));
	// What was handed over: the claimed account, by this Google account, to
	// land on My account saying it was set up.
	const auto handle  = link->link().url().substr(link->link().url().find("?press=") + 7);
	const auto waiting = auth::google_returns::shared().waiting_for(handle);
	REQUIRE(waiting.has_value());
	CHECK(waiting->user_id == created->user_id);
	CHECK(waiting->identity.sub == "sub-alice");
	CHECK(waiting->landing == "/members");
	CHECK(waiting->claimed);
}

TEST_CASE("a Google account linked elsewhere refuses the claim, spends nothing and keeps the typed name")
{
	google_claim_fixture f;
	const auto           other = f.db.create_user("bob", "Bob", auth::role::student, auth::actor::system());
	REQUIRE(other.has_value());
	REQUIRE(f.db.redeem_claim_with_google(other->claim_token, {"sub-taken", "bob@school.example"}).error ==
	        auth::claim_error::none);
	const auto created = f.db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	const auto page = f.open(created->claim_token);

	line_edit(page.get(), "claim-name-field")->setValueText("Alice Moss");
	google_button(page.get())->clicked().emit(Wt::WMouseEvent{});
	page->google_answered(google_said("sub-taken", "bob@school.example"));

	CHECK(f.db.claim_token_user(created->claim_token) == created->user_id);
	CHECK(f.redeemed == 0);
	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(page.get(), "claim-summary"));
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isHidden());
	CHECK(summary->text().toUTF8().find("Bob") == std::string::npos);
	CHECK_FALSE(summary->text().empty());
	REQUIRE(line_edit(page.get(), "claim-name-field") != nullptr);
	CHECK(line_edit(page.get(), "claim-name-field")->valueText().toUTF8() == "Alice Moss");
	CHECK(f.db.find_user_by_id(created->user_id)->display_name == "Alice");
}

TEST_CASE("a refused name refuses a Google claim, marked on the name field")
{
	google_claim_fixture f;
	const auto           created = f.db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	const auto page = f.open(created->claim_token);

	line_edit(page.get(), "claim-name-field")->setValueText("alice@school");
	google_button(page.get())->clicked().emit(Wt::WMouseEvent{});
	page->google_answered(google_said("sub-alice", "alice@school.example"));

	CHECK(f.db.claim_token_user(created->claim_token) == created->user_id);
	CHECK_FALSE(f.db.find_by_google("sub-alice").has_value());
	CHECK(line_edit(page.get(), "claim-name-field")->attributeValue("aria-invalid").toUTF8() == "true");
	CHECK(line_edit(page.get(), "claim-name-field")->valueText().toUTF8() == "alice@school");
}

TEST_CASE("a Google answer that failed spends nothing and says so")
{
	google_claim_fixture f;
	const auto           created = f.db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	const auto page = f.open(created->claim_token);

	google_button(page.get())->clicked().emit(Wt::WMouseEvent{});
	page->google_answered({auth::google_answer::kind::failed, {}});

	CHECK(f.db.claim_token_user(created->claim_token) == created->user_id);
	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(page.get(), "claim-summary"));
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isHidden());
	CHECK(summary->text().toUTF8() == std::string{auth::google_failed_sentence});
}

TEST_CASE("a cancel at Google spends nothing, keeps the typed name and says so")
{
	google_claim_fixture f;
	const auto           created = f.db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	const auto page = f.open(created->claim_token);

	line_edit(page.get(), "claim-name-field")->setValueText("Alice Moss");
	google_button(page.get())->clicked().emit(Wt::WMouseEvent{});
	page->google_answered({auth::google_answer::kind::cancelled, {}});

	CHECK(f.db.claim_token_user(created->claim_token) == created->user_id);
	CHECK(f.redeemed == 0);
	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(page.get(), "claim-summary"));
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isHidden());
	CHECK(summary->text().toUTF8() == "Google sign-in was cancelled. Nothing was changed.");
	CHECK(line_edit(page.get(), "claim-name-field")->valueText().toUTF8() == "Alice Moss");
}

TEST_CASE("a claim with Google that cannot sign in from here says to sign in, never that a password is set")
{
	google_claim_fixture f;
	const auto           created = f.db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());
	const auto page = f.open(created->claim_token);

	// Answered with no press behind it: there is no browser to finish in.
	page->google_answered(google_said("sub-alice", "alice@school.example"));

	CHECK_FALSE(f.db.claim_token_user(created->claim_token).has_value());
	auto* const done = dynamic_cast<Wt::WText*>(find_by_id(page.get(), "claim-done"));
	REQUIRE(done != nullptr);
	CHECK(done->text().toUTF8() == "Your account is set up with Google. Sign in from the Members page.");
	CHECK(rendered(*page).find("password is set") == std::string::npos);
}

TEST_CASE("the claim page, form and invalid link alike, is a form page")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	claim_page form{created->claim_token, db, [] {}};
	CHECK(form.hasStyleClass("form-page"));
	claim_page invalid{std::string(64, '0'), db, [] {}};
	CHECK(invalid.hasStyleClass("form-page"));
}

TEST_CASE("a claim whose repeat differs is refused alone, keeps the name and spends nothing")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("alice", "Alice Moss", auth::role::student, auth::actor::system());
	REQUIRE(created.has_value());

	int        calls = 0;
	claim_page page{created->claim_token, db, [&calls] { ++calls; }};
	REQUIRE(find_by_id(&page, "claim-password-again") != nullptr);

	fill_passwords(&page, "a-fine-passphrase", "a-fine-passphrasf");
	line_edit(&page, "claim-name-field")->setValueText("Ally Moss");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});

	CHECK(calls == 0);
	CHECK(db.claim_token_user(created->claim_token) == created->user_id);
	CHECK(db.find_user_by_id(created->user_id)->display_name == "Alice Moss");
	CHECK(line_edit(&page, "claim-password")->valueText().empty());
	CHECK(line_edit(&page, "claim-password-again")->valueText().empty());
	CHECK(line_edit(&page, "claim-password-again")->attributeValue("aria-invalid").toUTF8() == "true");
	CHECK(line_edit(&page, "claim-password")->attributeValue("aria-invalid").toUTF8() != "true");
	CHECK(line_edit(&page, "claim-name-field")->valueText().toUTF8() == "Ally Moss");
	CHECK(line_edit(&page, "claim-name-field")->attributeValue("aria-invalid").toUTF8() != "true");
	auto* const summary = dynamic_cast<Wt::WText*>(find_by_id(&page, "claim-summary"));
	REQUIRE(summary != nullptr);
	CHECK(summary->text().toUTF8() == "The new passwords don't match.");

	// The same link, repeated correctly, still claims.
	fill_passwords(&page, "a-fine-passphrase");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});
	CHECK(calls == 1);
	CHECK(db.find_user_by_id(created->user_id)->display_name == "Ally Moss");
}
