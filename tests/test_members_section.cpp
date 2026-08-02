#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "auth/user_db.hpp"
#include "widgets/members_section.hpp"

namespace
{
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

	long long make_signed_up_user(auth::user_db&     db,
	                              const std::string& username,
	                              auth::role         user_role,
	                              const std::string& password)
	{
		const auto created = db.create_user(username, "Display Name", user_role, 0);
		REQUIRE(created.has_value());
		REQUIRE(db.redeem_claim(created->claim_token, password).error == auth::claim_error::none);
		return created->user_id;
	}
} // namespace

TEST_CASE("signed out, the gate renders a sign-in form and no account panel")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter limiter{10};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	REQUIRE(find_by_id(widget.get(), "signin-username") != nullptr);
	REQUIRE(find_by_id(widget.get(), "signin-password") != nullptr);
	CHECK(find_by_style_class(widget.get(), "account-panel") == nullptr);
}

TEST_CASE("the password field is a password input, not a text input")
{
	// A text input here would show the password on screen and offer it to a
	// password manager as a username.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter limiter{10};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	auto* const password = dynamic_cast<Wt::WLineEdit*>(find_by_id(widget.get(), "signin-password"));
	REQUIRE(password != nullptr);
	CHECK(password->echoMode() == Wt::EchoMode::Password);
	CHECK(password->attributeValue("autocomplete").toUTF8() == "current-password");
}

TEST_CASE("both sign-in controls have real labels bound to them")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter limiter{10};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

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
	contact::rate_limiter limiter{10};
	make_signed_up_user(db, "alice", auth::role::student, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	REQUIRE(find_by_style_class(widget.get(), "account-panel") != nullptr);
	CHECK(find_by_id(widget.get(), "signin-username") == nullptr);
	CHECK(find_by_id(widget.get(), "signin-password") == nullptr);
}

TEST_CASE("the account panel lists sign-in methods")
{
	// A list of exactly one row today: "Password — set". It is deliberately a
	// list, because that is where "Remove password" and "Link Google account"
	// appear later — so that work adds a row rather than redesigning the panel.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter limiter{10};
	make_signed_up_user(db, "alice", auth::role::student, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	REQUIRE(find_by_style_class(widget.get(), "signin-methods") != nullptr);
}

TEST_CASE("removing a password is never offered while it is the only credential")
{
	// The panel asks user_db::can_remove_credential() rather than deciding
	// for itself, so the day a second sign-in method makes removal legal, the
	// button appears without this widget changing.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter limiter{10};
	make_signed_up_user(db, "alice", auth::role::student, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", session));

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	CHECK(find_by_style_class(widget.get(), "remove-credential") == nullptr);
}

TEST_CASE("the admin user list appears only for a session holding manage_users")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter limiter{10};
	make_signed_up_user(db, "alice", auth::role::student, "a-fine-passphrase");
	make_signed_up_user(db, "coach", auth::role::coach, "another-passphrase");

	// A rendering bug here is an authorization bug, which is why this is
	// pinned at the widget level rather than left to the e2e suite.
	auth::session_data student;
	REQUIRE(db.authenticate("alice", "a-fine-passphrase", student));
	const auto student_view = make_members_section(
	  members_gate_section(), db, student, limiter, "203.0.113.10", [](const std::string&) {}, [] {});
	CHECK(find_by_style_class(student_view.get(), "user-admin") == nullptr);

	auth::session_data coach;
	REQUIRE(db.authenticate("coach", "another-passphrase", coach));
	const auto coach_view = make_members_section(
	  members_gate_section(), db, coach, limiter, "203.0.113.10", [](const std::string&) {}, [] {});
	CHECK(find_by_style_class(coach_view.get(), "user-admin") != nullptr);
}

TEST_CASE("a mentor sees no admin user list")
{
	// Mentors deliberately hold nothing. This is the rendering half of that
	// decision — the capability table alone would not catch a widget that
	// checked the role directly.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	contact::rate_limiter limiter{10};
	make_signed_up_user(db, "mentor", auth::role::mentor, "a-fine-passphrase");

	auth::session_data session;
	REQUIRE(db.authenticate("mentor", "a-fine-passphrase", session));

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	CHECK(find_by_style_class(widget.get(), "user-admin") == nullptr);
}

TEST_CASE("the sign-in form has an error summary that starts hidden")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db         db{":memory:"};
	auth::session_data    session;
	contact::rate_limiter limiter{10};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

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
	contact::rate_limiter limiter{10};

	const auto widget = make_members_section(
	  members_gate_section(), db, session, limiter, "203.0.113.10", [](const std::string&) {}, [] {});

	auto* const form = find_by_style_class(widget.get(), "members-form");
	REQUIRE(form != nullptr);
	auto* const container = dynamic_cast<Wt::WContainerWidget*>(form);
	REQUIRE(container != nullptr);
	CHECK(container->htmlTagName() != "form");
}
