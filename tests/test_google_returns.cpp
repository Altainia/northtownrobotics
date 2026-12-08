#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>

#include "auth/google_returns.hpp"

namespace
{
	auth::session_data member(long long id)
	{
		auth::session_data who;
		who.logged_in = true;
		who.user_id   = id;
		who.username  = "alice";
		return who;
	}
} // namespace

TEST_CASE("a press gets a fresh 64-character nonce each time")
{
	auth::google_returns returns;
	const auto           a = returns.begin("http://localhost/members?wtd=one");
	const auto           b = returns.begin("http://localhost/members?wtd=two");
	CHECK(a.size() == 64);
	CHECK(b.size() == 64);
	CHECK(a != b);
	CHECK(returns.outcome_of(a) == auth::google_returns::outcome::waiting);
}

TEST_CASE("a sign-in is taken once, and only with its own nonce")
{
	auth::google_returns returns;
	const auto           nonce = returns.begin("http://localhost/members");
	CHECK_FALSE(returns.take(nonce).has_value());
	returns.ready(nonce, {member(7), "/tasks"});
	CHECK(returns.is_ready(nonce));
	CHECK_FALSE(returns.take(std::string(64, 'a')).has_value());
	CHECK_FALSE(returns.take("").has_value());
	const auto taken = returns.take(nonce);
	REQUIRE(taken.has_value());
	CHECK(taken->who.user_id == 7);
	CHECK(taken->landing == "/tasks");
	CHECK_FALSE(returns.take(nonce).has_value());
	CHECK_FALSE(returns.is_ready(nonce));
}

TEST_CASE("a cancel answers the pressing page's address and marks the press")
{
	auth::google_returns returns;
	const auto           nonce = returns.begin("http://localhost/claim/abc?wtd=one");
	const auto           back  = returns.come_back(nonce, auth::google_returns::outcome::cancelled);
	REQUIRE(back.has_value());
	CHECK(*back == "http://localhost/claim/abc?wtd=one");
	CHECK(returns.outcome_of(nonce) == auth::google_returns::outcome::cancelled);
	CHECK_FALSE(returns.come_back("not-a-nonce", auth::google_returns::outcome::failed).has_value());
}

TEST_CASE("a press is forgotten after its lifetime")
{
	auth::google_returns returns;
	const auto           start = auth::google_returns::clock::now();
	const auto           nonce = returns.begin("http://localhost/members", start);
	returns.ready(nonce, {member(7), "/members"}, start);
	const auto later = start + auth::google_returns::lifetime + std::chrono::seconds{1};
	CHECK_FALSE(returns.is_ready(nonce, later));
	CHECK_FALSE(returns.take(nonce, later).has_value());
	CHECK_FALSE(returns.come_back(nonce, auth::google_returns::outcome::cancelled, later).has_value());
}

TEST_CASE("a forgotten press takes nothing")
{
	auth::google_returns returns;
	const auto           nonce = returns.begin("http://localhost/members");
	returns.ready(nonce, {member(7), "/members"});
	returns.forget(nonce);
	CHECK_FALSE(returns.take(nonce).has_value());
}
