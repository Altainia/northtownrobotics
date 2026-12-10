#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>

#include "auth/google_returns.hpp"

namespace
{
	auth::google_returns::sign_in member(long long id, std::string landing = "/members")
	{
		auth::google_returns::sign_in what;
		what.identity = {"sub-" + std::to_string(id), "m@school.example"};
		what.user_id  = id;
		what.landing  = std::move(landing);
		return what;
	}
} // namespace

TEST_CASE("a press gets a fresh handle and nonce each time")
{
	auth::google_returns returns;
	const auto           a = returns.begin("http://localhost/members?wtd=one", "http://localhost/?wtd=w1&resource=r1");
	const auto           b = returns.begin("http://localhost/members?wtd=two", "http://localhost/?wtd=w2&resource=r2");
	CHECK(a.handle.size() == 16);
	CHECK(a.nonce.size() == 64);
	CHECK(a.handle != b.handle);
	CHECK(a.nonce != b.nonce);
	CHECK(returns.outcome_of(a.handle) == auth::google_returns::outcome::waiting);
}

TEST_CASE("a sign-in is taken once, and only with its own press's nonce")
{
	auth::google_returns returns;
	const auto           a = returns.begin("http://localhost/members", "state-a");
	const auto           b = returns.begin("http://localhost/members", "state-b");
	CHECK_FALSE(returns.take(a.handle, a.nonce).has_value());
	returns.ready(a.handle, member(7, "/tasks"));
	// Another press's nonce, an empty one, another handle: nothing.
	CHECK_FALSE(returns.take(a.handle, b.nonce).has_value());
	CHECK_FALSE(returns.take(a.handle, "").has_value());
	CHECK_FALSE(returns.take(b.handle, a.nonce).has_value());
	const auto taken = returns.take(a.handle, a.nonce);
	REQUIRE(taken.has_value());
	CHECK(taken->user_id == 7);
	CHECK(taken->landing == "/tasks");
	CHECK_FALSE(returns.take(a.handle, a.nonce).has_value());
}

TEST_CASE("a cancel needs the press's own state and nonce, and goes back to its page")
{
	auth::google_returns returns;
	const auto           victim   = returns.begin("http://localhost/claim/abc?wtd=one", "state-victim");
	const auto           attacker = returns.begin("http://localhost/members?wtd=evil", "state-attacker");

	// The state names a press.
	REQUIRE(returns.handle_for_state("state-victim") == victim.handle);
	REQUIRE(returns.handle_for_state("state-attacker") == attacker.handle);
	CHECK_FALSE(returns.handle_for_state("state-nobody").has_value());

	// The attacker's state with the victim's cookie: nothing happens.
	CHECK_FALSE(returns.come_back(attacker.handle, victim.nonce, auth::google_returns::outcome::cancelled));
	CHECK(returns.outcome_of(victim.handle) == auth::google_returns::outcome::waiting);
	CHECK(returns.outcome_of(attacker.handle) == auth::google_returns::outcome::waiting);

	// The press's own state and nonce: back to its page, marked.
	const auto back = returns.come_back(victim.handle, victim.nonce, auth::google_returns::outcome::cancelled);
	REQUIRE(back.has_value());
	CHECK(*back == "http://localhost/claim/abc?wtd=one");
	CHECK(returns.outcome_of(victim.handle) == auth::google_returns::outcome::cancelled);
}

TEST_CASE("a press is forgotten after its lifetime")
{
	auth::google_returns returns;
	const auto           start = auth::google_returns::clock::now();
	const auto           press = returns.begin("http://localhost/members", "state", {}, start);
	returns.ready(press.handle, member(7), start);
	const auto later = start + auth::google_returns::lifetime + std::chrono::seconds{1};
	CHECK_FALSE(returns.take(press.handle, press.nonce, later).has_value());
	CHECK_FALSE(returns.handle_for_state("state", later).has_value());
	CHECK_FALSE(returns.come_back(press.handle, press.nonce, auth::google_returns::outcome::cancelled, later));
}

TEST_CASE("a forgotten press takes nothing")
{
	auth::google_returns returns;
	const auto           press = returns.begin("http://localhost/members", "state");
	returns.ready(press.handle, member(7));
	returns.forget(press.handle);
	CHECK_FALSE(returns.take(press.handle, press.nonce).has_value());
}

TEST_CASE("a notice is told once")
{
	auth::google_returns returns;
	const auto           token = returns.tell(auth::google_returns::notice::set_up);
	CHECK(token.size() == 64);
	CHECK_FALSE(returns.told("not-a-token").has_value());
	const auto heard = returns.told(token);
	REQUIRE(heard.has_value());
	CHECK(heard->what == auth::google_returns::notice::set_up);
	CHECK(heard->back.path.empty());
	CHECK_FALSE(returns.told(token).has_value());
}

TEST_CASE("a notice carries the pressing tab's return page, once")
{
	auth::google_returns returns;
	const auto token = returns.tell(auth::google_returns::notice::failed, {"/tasks/timeline", 7});
	const auto heard = returns.told(token);
	REQUIRE(heard.has_value());
	CHECK(heard->what == auth::google_returns::notice::failed);
	CHECK(heard->back.path == "/tasks/timeline");
	CHECK(heard->back.user_id == 7);
	CHECK_FALSE(returns.told(token).has_value());
}

TEST_CASE("a sign-in lands on the tab's return page only for the account it belongs to")
{
	CHECK(auth::landing_for({"/tasks/timeline", 7}, 7) == "/tasks/timeline");
	CHECK(auth::landing_for({"/tasks/timeline", 7}, 8) == "/members");
	CHECK(auth::landing_for({}, 7) == "/members");
	// Only a path this app could have been showing, never another site.
	CHECK(auth::landing_for({"//evil.example/x", 7}, 7) == "/members");
	CHECK(auth::landing_for({"https://evil.example/", 7}, 7) == "/members");
	CHECK(auth::landing_for({"/claim/abc", 7}, 7) == "/members");
}

TEST_CASE("a press's cookie is named after its handle")
{
	CHECK(auth::google_nonce_cookie_name("0123456789abcdef", false) == "northtown_google_0123456789abcdef");
	CHECK(auth::google_nonce_cookie_name("0123456789abcdef", true) == "__Host-northtown_google_0123456789abcdef");
}

TEST_CASE("a press bound to its browser answers only for that browser")
{
	using held_by = auth::google_returns::held_by;
	auth::google_returns returns;
	const std::string    mine   = std::string(64, 'a');
	const std::string    theirs = std::string(64, 'b');
	const auto           bound  = returns.begin("http://localhost/claim/x", "state-bound", mine);
	CHECK(returns.holds_from(bound.handle, bound.nonce, &mine) == held_by::ok);
	CHECK(returns.holds_from(bound.handle, bound.nonce, &theirs) == held_by::other_browser);
	CHECK(returns.holds_from(bound.handle, bound.nonce, nullptr) == held_by::other_browser);
	const std::string empty;
	CHECK(returns.holds_from(bound.handle, bound.nonce, &empty) == held_by::other_browser);
	// Without the press's nonce the browser is never asked.
	CHECK(returns.holds_from(bound.handle, "", &theirs) == held_by::not_held);
	CHECK(returns.holds_from(bound.handle, bound.nonce + "0", &theirs) == held_by::not_held);

	// A press nobody bound (Sign in with Google) answers for any browser.
	const auto unbound = returns.begin("http://localhost/members", "state-unbound");
	CHECK(returns.holds_from(unbound.handle, unbound.nonce, &theirs) == held_by::ok);
	CHECK(returns.holds_from(unbound.handle, unbound.nonce, nullptr) == held_by::ok);

	// An unknown press is nobody's.
	CHECK(returns.holds_from("0123456789abcdef", bound.nonce, &mine) == held_by::not_held);
}

TEST_CASE("an expired bound press is not held, never answered as another browser's")
{
	using held_by = auth::google_returns::held_by;
	auth::google_returns returns;
	const std::string    mine   = std::string(64, 'a');
	const std::string    theirs = std::string(64, 'b');
	const auto           start  = auth::google_returns::clock::now();
	const auto           bound  = returns.begin("http://localhost/claim/x", "state-bound", mine, start);
	const auto           later  = start + auth::google_returns::lifetime + std::chrono::seconds{1};
	CHECK(returns.holds_from(bound.handle, bound.nonce, &theirs, later) == held_by::not_held);
	CHECK(returns.holds_from(bound.handle, bound.nonce, &mine, later) == held_by::not_held);
}
