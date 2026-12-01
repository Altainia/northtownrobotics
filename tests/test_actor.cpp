#include <catch2/catch_test_macros.hpp>

#include <type_traits>

#include "auth/actor.hpp"

using auth::actor;

TEST_CASE("the system is the system and has no user id")
{
	constexpr auto sys = actor::system();
	CHECK(sys.is_system());
	CHECK_FALSE(sys.user_id().has_value());
	CHECK_FALSE(sys.is_valid_user());
	CHECK(sys.stored_id() == 0);
}

TEST_CASE("a user actor carries its id")
{
	constexpr auto someone = actor::user(42);
	CHECK_FALSE(someone.is_system());
	CHECK(someone.user_id() == 42);
	CHECK(someone.is_valid_user());
	CHECK(someone.stored_id() == 42);
}

// A signed-out session's user id is 0. It used to mean the system, which
// passes every authority check; it must now be neither the system nor a user.
TEST_CASE("a zero or negative user id is not the system and not valid")
{
	for(const long long id: {0LL, -1LL})
	{
		const auto stray = actor::user(id);
		CHECK_FALSE(stray.is_system());
		CHECK_FALSE(stray.is_valid_user());
		CHECK(stray != actor::system());
	}
}

TEST_CASE("an integer does not convert to an actor")
{
	STATIC_REQUIRE_FALSE(std::is_convertible_v<long long, actor>);
	STATIC_REQUIRE_FALSE(std::is_constructible_v<actor, long long>);
	STATIC_REQUIRE_FALSE(std::is_convertible_v<int, actor>);
}
