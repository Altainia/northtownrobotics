#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "pages/verify_page.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}
} // namespace

TEST_CASE("a valid verification link confirms the address and says so")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());
	REQUIRE(db.set_email(created->user_id, "ada@example.org", auth::actor::user(created->user_id)) ==
	        auth::email_error::none);
	const auto token =
	  db.mint_verification_token(created->user_id, auth::actor::user(created->user_id), "ada@example.org");
	REQUIRE(token.has_value());

	verify_page page{*token, db};

	CHECK(db.email_for(created->user_id).verified);
	CHECK(render(page).find("confirmed") != std::string::npos);
}

TEST_CASE("an invalid verification link explains itself rather than 404ing")
{
	// Same reasoning claim_page's own comment gives: the person following the
	// link did nothing wrong, and a 404 reads as "this site is broken".
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};

	verify_page page{"not-a-real-token", db};

	const auto html = render(page);
	CHECK(html.find("no longer valid") != std::string::npos);
	CHECK(html.find("confirmed") == std::string::npos);
}

TEST_CASE("the page never prints the token it was given")
{
	// A verification link is a capability. Echoing it into the page puts it in
	// browser history, in a screenshot, and in any referrer that follows.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());
	REQUIRE(db.set_email(created->user_id, "ada@example.org", auth::actor::user(created->user_id)) ==
	        auth::email_error::none);
	const auto token =
	  db.mint_verification_token(created->user_id, auth::actor::user(created->user_id), "ada@example.org");
	REQUIRE(token.has_value());

	verify_page page{*token, db};

	CHECK(render(page).find(*token) == std::string::npos);
}

TEST_CASE("the page never prints the address either")
{
	// It is person-identifying data, and the person reading this page already
	// knows which address they used — printing it only helps whoever else is
	// looking at the screen.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());
	REQUIRE(db.set_email(created->user_id, "ada@example.org", auth::actor::user(created->user_id)) ==
	        auth::email_error::none);
	const auto token =
	  db.mint_verification_token(created->user_id, auth::actor::user(created->user_id), "ada@example.org");
	REQUIRE(token.has_value());

	verify_page page{*token, db};

	CHECK(render(page).find("ada@example.org") == std::string::npos);
}

TEST_CASE("the verify page is a form page in both states")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    created = db.create_user("ada", "Ada", auth::role::mentor, auth::actor::system());
	REQUIRE(created.has_value());
	REQUIRE(db.set_email(created->user_id, "ada@example.org", auth::actor::user(created->user_id)) ==
	        auth::email_error::none);
	const auto token =
	  db.mint_verification_token(created->user_id, auth::actor::user(created->user_id), "ada@example.org");
	REQUIRE(token.has_value());

	verify_page good{*token, db};
	CHECK(good.hasStyleClass("form-page"));
	verify_page bad{"not-a-real-token", db};
	CHECK(bad.hasStyleClass("form-page"));
}
