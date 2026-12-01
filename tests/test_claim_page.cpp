#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPasswordEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "auth/user_db.hpp"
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

	claim_page page{created->claim_token, db, [] {}};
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

	dynamic_cast<Wt::WLineEdit*>(find_by_id(&page, "claim-password"))->setValueText("a-fine-passphrase");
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

	dynamic_cast<Wt::WLineEdit*>(find_by_id(&page, "claim-password"))->setValueText("a-fine-passphrase");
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

	dynamic_cast<Wt::WLineEdit*>(find_by_id(&page, "claim-password"))->setValueText("short");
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

	dynamic_cast<Wt::WLineEdit*>(find_by_id(&page, "claim-password"))->setValueText("a-fine-passphrase");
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
	dynamic_cast<Wt::WLineEdit*>(find_by_id(&page, "claim-password"))->setValueText("short");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});
	CHECK(calls == 0);

	// A link that stopped working while the form sat open.
	REQUIRE(db.remove_user(created->user_id, auth::actor::user(admin_id)) == auth::admin_error::none);
	dynamic_cast<Wt::WLineEdit*>(find_by_id(&page, "claim-password"))->setValueText("a-fine-passphrase");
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
	dynamic_cast<Wt::WLineEdit*>(find_by_id(&page, "claim-password"))->setValueText("a-fine-passphrase");
	dynamic_cast<Wt::WPushButton*>(find_by_style_class(&page, "claim-submit"))->clicked().emit(Wt::WMouseEvent{});

	std::stringstream out;
	page.htmlText(out);
	CHECK(out.str().find("Any other browser signed in to this account has been signed out.") != std::string::npos);
}
