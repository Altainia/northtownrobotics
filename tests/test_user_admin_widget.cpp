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

	// Builds the widget for actor_id and returns its rendered markup, on top
	// of render() above. Callers still construct their own WTestEnvironment
	// and WApplication first (widget construction needs an application
	// context to exist), the same as every other TEST_CASE in this file.
	std::string render_user_admin(auth::user_db& db, long long actor_id)
	{
		auth::session_data session;
		session.user_id = actor_id;
		const auto widget = make_user_admin_widget(db, session);
		return render(*widget);
	}
} // namespace

TEST_CASE("every role picker names the person it changes")
{
	// Commit 7bc5425 fixed two axe-found violations in the same pass (see
	// docs/known-issues.md): a roster of fifteen accounts renders fifteen
	// <select> elements all announced identically as "Role" to a screen
	// reader, which cannot tell them apart; and this widget's own "Accounts"
	// heading was an <h3> with nothing above it at an <h2> (members_gate's
	// own heading is always empty in production — see the comment on
	// members_section.cpp's sibling "Sign-in methods" heading, which the same
	// commit fixed for the same reason). Until now the only thing pinning
	// either fix was a full Playwright run.
	//
	// The aria-label is asserted per-row on two distinctly-named accounts
	// rather than with a single find() on the whole document: a single-user
	// test would pass against a shared, non-per-row label just as easily as
	// against the real fix, and this branch has already caught tests
	// satisfied by the wrong part of a rendered page. This render already
	// includes the "Accounts" heading — the acting session holds
	// manage_users, which is what makes the role/aria-label assertions below
	// possible in the first place — so the heading check rides along rather
	// than needing a fixture of its own.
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

	// The other half of 7bc5425: "Accounts" is an <h2>, and — same reasoning
	// as members_section.cpp's equivalent check — presence alone would be
	// satisfied by a regression that added an h2 elsewhere while this
	// widget's own heading stayed broken, so absence of any <h3> is asserted
	// too.
	CHECK(html.find("<h2") != std::string::npos);
	CHECK(html.find("<h3") == std::string::npos);
}

TEST_CASE("the members list shows whether an account can receive mail")
{
	// So a coach can answer "why did X not get the reset link" without opening
	// the database. Read-only: an address is the member's own to set, and a
	// coach who could set one could point it at themselves.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    admin = db.create_user("boss", "The Boss", auth::role::admin, 0);
	REQUIRE(admin.has_value());

	const auto none_yet = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(none_yet.has_value());

	const auto unconfirmed = db.create_user("grace", "Grace", auth::role::student, 0);
	REQUIRE(unconfirmed.has_value());
	REQUIRE(db.set_email(unconfirmed->user_id, "grace@example.org", unconfirmed->user_id) ==
	        auth::email_error::none);

	const auto confirmed = db.create_user("kath", "Katherine", auth::role::student, 0);
	REQUIRE(confirmed.has_value());
	REQUIRE(db.set_email(confirmed->user_id, "kath@example.org", confirmed->user_id) ==
	        auth::email_error::none);
	const auto token = db.mint_verification_token(confirmed->user_id, confirmed->user_id, "kath@example.org");
	REQUIRE(token.has_value());
	REQUIRE(db.redeem_verification(*token));

	const auto html = render_user_admin(db, admin->user_id);

	CHECK(html.find("No address") != std::string::npos);
	CHECK(html.find("Not confirmed") != std::string::npos);
	CHECK(html.find("Confirmed") != std::string::npos);
}

TEST_CASE("the members list never prints a member's actual address")
{
	// It is tier-2 person-identifying data. A coach needs to know whether mail
	// can reach someone, not what their address is — and this screen is on a
	// laptop in a shop with other people in the room.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    admin = db.create_user("boss", "The Boss", auth::role::admin, 0);
	REQUIRE(admin.has_value());
	const auto member = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(member.has_value());
	REQUIRE(db.set_email(member->user_id, "ada@example.org", member->user_id) == auth::email_error::none);

	CHECK(render_user_admin(db, admin->user_id).find("ada@example.org") == std::string::npos);
}
