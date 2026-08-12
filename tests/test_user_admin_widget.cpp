#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "auth/user_db.hpp"
#include "widgets/user_admin_widget.hpp"

namespace
{
	// Raw rendered markup. aria-label is an attribute string, not a widget
	// property with its own getter path from outside the widget, so this
	// reads the same thing a screen reader (or axe) would: what actually
	// serialises.
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}
} // namespace

TEST_CASE("every role picker names the person it changes")
{
	// A real regression axe caught during sub-project 2 review (see
	// docs/known-issues.md): a roster of fifteen accounts renders fifteen
	// <select> elements all announced identically as "Role" to a screen
	// reader, which cannot tell them apart. Until now the only thing pinning
	// the per-row aria-label was a full Playwright run.
	//
	// Asserted per-row on two distinctly-named accounts rather than with a
	// single find() on the whole document: a single-user test would pass
	// against a shared, non-per-row label just as easily as against the real
	// fix, and this branch has already caught tests satisfied by the wrong
	// part of a rendered page.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};

	// list_users() re-derives the actor's authority from their own row in
	// the database (never from session_data), so the acting session needs a
	// real manage_users-holding account behind it, not just a hand-set
	// capability bit.
	const auto actor = db.create_user("coach", "Coach", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	// actor_id 0 is "the system", the same path --create-admin uses, and the
	// only one available before any account exists to act as.
	REQUIRE(db.create_user("first.member", "First Member", auth::role::student, 0).has_value());
	REQUIRE(db.create_user("second.member", "Second Member", auth::role::mentor, 0).has_value());

	auth::session_data session;
	session.user_id = actor->user_id;

	const auto widget = make_user_admin_widget(db, session);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("aria-label=\"Role for first.member\"") != std::string::npos);
	CHECK(html.find("aria-label=\"Role for second.member\"") != std::string::npos);
}
