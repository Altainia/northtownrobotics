#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <thread>
#include <vector>

#include "contact/contact_guard.hpp"

namespace
{
	contact::submission_input valid_input()
	{
		contact::submission_input in;
		in.name                = "A. Parent";
		in.email               = "parent@example.com";
		in.subject             = "Joining the team";
		in.body                = "How does my student join?";
		in.form_rendered_at_ms = 1'000'000;
		in.submitted_at_ms     = 1'030'000; // 30 seconds later
		in.source_ip           = "203.0.113.10";
		return in;
	}
} // namespace

TEST_CASE("a well-formed submission is accepted")
{
	REQUIRE(contact::validate(valid_input(), contact::limits{}) == contact::reject_reason::none);
}

TEST_CASE("a filled honeypot is rejected")
{
	auto in     = valid_input();
	in.honeypot = "http://spam.example";
	REQUIRE(contact::validate(in, contact::limits{}) == contact::reject_reason::honeypot);
}

TEST_CASE("a submission faster than a human could type is rejected")
{
	auto in            = valid_input();
	in.submitted_at_ms = in.form_rendered_at_ms + 500;
	REQUIRE(contact::validate(in, contact::limits{}) == contact::reject_reason::too_fast);
}

TEST_CASE("a submission at exactly the minimum time is accepted")
{
	contact::limits lim;
	auto            in = valid_input();
	in.submitted_at_ms = in.form_rendered_at_ms + lim.min_submit_ms;
	REQUIRE(contact::validate(in, lim) == contact::reject_reason::none);
}

TEST_CASE("an oversized field is rejected")
{
	contact::limits lim;

	auto long_body = valid_input();
	long_body.body = std::string(lim.max_body + 1, 'x');
	REQUIRE(contact::validate(long_body, lim) == contact::reject_reason::field_too_long);

	auto long_name = valid_input();
	long_name.name = std::string(lim.max_name + 1, 'x');
	REQUIRE(contact::validate(long_name, lim) == contact::reject_reason::field_too_long);

	auto long_subject    = valid_input();
	long_subject.subject = std::string(lim.max_subject + 1, 'x');
	REQUIRE(contact::validate(long_subject, lim) == contact::reject_reason::field_too_long);
}

TEST_CASE("a field at exactly the limit is accepted")
{
	contact::limits lim;
	auto            in = valid_input();
	in.body            = std::string(lim.max_body, 'x');
	REQUIRE(contact::validate(in, lim) == contact::reject_reason::none);
}

TEST_CASE("missing required fields are rejected")
{
	for(const auto& mutate: {+[](contact::submission_input& in) { in.name.clear(); },
	                         +[](contact::submission_input& in) { in.email.clear(); },
	                         +[](contact::submission_input& in) { in.body.clear(); }})
	{
		auto in = valid_input();
		mutate(in);
		REQUIRE(contact::validate(in, contact::limits{}) == contact::reject_reason::missing_required);
	}
}

TEST_CASE("an empty subject is allowed")
{
	auto in = valid_input();
	in.subject.clear();
	REQUIRE(contact::validate(in, contact::limits{}) == contact::reject_reason::none);
}

TEST_CASE("an implausible email address is rejected")
{
	for(const auto* const bad: {"nope", "no-at-sign.example.com", "@example.com", "user@", "user@host"})
	{
		auto in  = valid_input();
		in.email = bad;
		REQUIRE(contact::validate(in, contact::limits{}) == contact::reject_reason::bad_email);
	}
}

TEST_CASE("the rate limiter allows up to the cap then refuses")
{
	contact::rate_limiter limiter{3};
	const long long       now = 1'000'000;

	REQUIRE(limiter.allow("203.0.113.10", now));
	REQUIRE(limiter.allow("203.0.113.10", now + 1'000));
	REQUIRE(limiter.allow("203.0.113.10", now + 2'000));
	REQUIRE_FALSE(limiter.allow("203.0.113.10", now + 3'000));
}

TEST_CASE("the rate limiter tracks addresses independently")
{
	contact::rate_limiter limiter{1};
	const long long       now = 1'000'000;

	REQUIRE(limiter.allow("203.0.113.10", now));
	REQUIRE_FALSE(limiter.allow("203.0.113.10", now));
	REQUIRE(limiter.allow("198.51.100.7", now));
}

TEST_CASE("the rate limiter forgets submissions older than an hour")
{
	contact::rate_limiter limiter{1};
	const long long       now     = 1'000'000;
	const long long       an_hour = 60LL * 60LL * 1000LL;

	REQUIRE(limiter.allow("203.0.113.10", now));
	REQUIRE_FALSE(limiter.allow("203.0.113.10", now + an_hour - 1));
	REQUIRE(limiter.allow("203.0.113.10", now + an_hour + 1));
}

TEST_CASE("the rate limiter holds its cap under concurrent submissions")
{
	// Wt serves sessions from a thread pool, and one shared limiter sees every
	// visitor. Without synchronisation this races on the map and deque — UB, and
	// a silently wrong cap on the site's only unauthenticated surface.
	//
	// The assertion is exact, not approximate: whatever the interleaving, the
	// number of accepted submissions for one IP must equal the cap precisely.
	constexpr int         cap     = 5;
	constexpr int         threads = 8;
	constexpr int         each    = 25;
	contact::rate_limiter limiter{cap};

	std::atomic<int>         allowed{0};
	std::vector<std::thread> workers;
	workers.reserve(threads);

	for(int t = 0; t < threads; ++t)
	{
		workers.emplace_back(
		  [&limiter, &allowed] {
			  for(int i = 0; i < each; ++i)
			  {
				  if(limiter.allow("203.0.113.10", 1'000'000))
				  {
					  allowed.fetch_add(1, std::memory_order_relaxed);
				  }
			  }
		  });
	}
	for(auto& worker: workers)
	{
		worker.join();
	}

	REQUIRE(allowed.load() == cap);
}

TEST_CASE("rejection messages never reveal which control fired")
{
	// Telling a spammer they tripped the honeypot teaches them to avoid it.
	const auto honeypot = contact::message_for(contact::reject_reason::honeypot);
	const auto too_fast = contact::message_for(contact::reject_reason::too_fast);
	const auto limited  = contact::message_for(contact::reject_reason::rate_limited);

	REQUIRE(honeypot == too_fast);
	REQUIRE(too_fast == limited);

	// Genuine user errors do say what to fix.
	REQUIRE(contact::message_for(contact::reject_reason::bad_email) != honeypot);
	REQUIRE(contact::message_for(contact::reject_reason::missing_required) != honeypot);
}

TEST_CASE("the limiter forgets addresses that have gone quiet")
{
	// Without eviction this map grows by one entry per distinct address and
	// never shrinks. The site is meant to run for months, and sign-in is a far
	// busier caller than the contact form ever was.
	contact::rate_limiter limiter{5};

	constexpr long long hour = 3600LL * 1000;
	constexpr long long t0   = 1'000'000'000;

	for(int i = 0; i < 100; ++i)
	{
		limiter.allow("198.51.100." + std::to_string(i), t0);
	}
	CHECK(limiter.tracked_keys() == 100);

	// Two hours later a single new address arrives. The hundred stale entries
	// are gone by the time it is recorded.
	limiter.allow("203.0.113.1", t0 + (2 * hour));
	CHECK(limiter.tracked_keys() == 1);
}

TEST_CASE("a sweep does not forget an address that is still inside its window")
{
	contact::rate_limiter limiter{5};

	constexpr long long hour = 3600LL * 1000;
	constexpr long long t0   = 1'000'000'000;

	limiter.allow("198.51.100.1", t0);
	// Just over an hour later a sweep is due: .1's only attempt has aged out,
	// but .2's is being recorded right now and must survive it.
	limiter.allow("198.51.100.2", t0 + hour + 1);
	CHECK(limiter.tracked_keys() == 1);

	// And the surviving address still counts against its cap — an eviction
	// that quietly reset someone's counter would be a way around the limit.
	for(int i = 0; i < 4; ++i)
	{
		CHECK(limiter.allow("198.51.100.2", t0 + hour + 2 + i));
	}
	CHECK_FALSE(limiter.allow("198.51.100.2", t0 + hour + 10));
}

// ── NORTHTOWN_CONTACT_MAX_PER_HOUR ───────────────────────────────────────────
//
// Exists so the e2e suite (one IP, one shared server) can file more than five
// messages an hour. Unset is production: exactly the old cap, and silent.

TEST_CASE("an unset contact rate limit is the default 5, with nothing logged", "[contact_limit]")
{
	const auto resolved = contact::resolve_max_per_hour(nullptr);
	CHECK(resolved.max_per_hour == 5);
	CHECK(resolved.max_per_hour == contact::limits{}.max_per_ip_per_hour);
	CHECK_FALSE(resolved.message.has_value());
}

TEST_CASE("a positive contact rate limit overrides the default, and says so", "[contact_limit]")
{
	const auto resolved = contact::resolve_max_per_hour("1000");
	CHECK(resolved.max_per_hour == 1000);
	REQUIRE(resolved.message.has_value());
	CHECK(*resolved.message == "contact rate limit overridden to 1000 per hour (test-only; must not be set in production)");

	// The default spelled out is not an override.
	const auto same = contact::resolve_max_per_hour("5");
	CHECK(same.max_per_hour == 5);
	CHECK_FALSE(same.message.has_value());

	// The ceiling itself is still a limit.
	const auto ceiling = contact::resolve_max_per_hour("10000");
	CHECK(ceiling.max_per_hour == 10000);
	REQUIRE(ceiling.message.has_value());
	CHECK(ceiling.message->starts_with("contact rate limit overridden to 10000 per hour"));
}

TEST_CASE("an invalid contact rate limit falls back to 5 and warns, never unlimited", "[contact_limit]")
{
	for(const char* bad: {"", " ", "abc", "0", "-3", "12x", "1.5", " 7", "99999999999999999999",
	                       // Above the ceiling: large enough to be unlimited in effect.
	                       "10001", "2147483647"})
	{
		INFO("value: '" << bad << "'");
		const auto resolved = contact::resolve_max_per_hour(bad);
		CHECK(resolved.max_per_hour == 5);
		REQUIRE(resolved.message.has_value());
		CHECK(resolved.message->starts_with("warning:"));
		CHECK(resolved.message->find("NORTHTOWN_CONTACT_MAX_PER_HOUR") != std::string::npos);
		CHECK(resolved.message->find("using the default of 5 per hour") != std::string::npos);
	}
}

// ── NORTHTOWN_SIGNIN_MAX_PER_HOUR ────────────────────────────────────────────
//
// The sign-in per-address cap's override, by the contact cap's rule: the e2e
// suite signs in from 127.0.0.1 more than a hundred times within the hour.

TEST_CASE("an unset sign-in rate limit is the default 100, with nothing logged", "[contact_limit]")
{
	const auto resolved = contact::resolve_sign_in_max_per_hour(nullptr);
	CHECK(resolved.max_per_hour == 100);
	CHECK(resolved.max_per_hour == contact::sign_in_max_per_ip_per_hour);
	CHECK_FALSE(resolved.message.has_value());
	CHECK_FALSE(contact::resolve_sign_in_max_per_hour("100").message.has_value());
}

TEST_CASE("a positive sign-in rate limit overrides the default, and says so", "[contact_limit]")
{
	const auto resolved = contact::resolve_sign_in_max_per_hour("2000");
	CHECK(resolved.max_per_hour == 2000);
	REQUIRE(resolved.message.has_value());
	CHECK(*resolved.message
	      == "sign-in per-address rate limit overridden to 2000 per hour (test-only; must not be set in production)");
}

TEST_CASE("an invalid sign-in rate limit falls back to 100 and warns, never unlimited", "[contact_limit]")
{
	for(const char* bad: {"", "abc", "0", "-3", " 7", "10001", "2147483647"})
	{
		INFO("value: '" << bad << "'");
		const auto resolved = contact::resolve_sign_in_max_per_hour(bad);
		CHECK(resolved.max_per_hour == 100);
		REQUIRE(resolved.message.has_value());
		CHECK(resolved.message->starts_with("warning:"));
		CHECK(resolved.message->find("NORTHTOWN_SIGNIN_MAX_PER_HOUR") != std::string::npos);
		CHECK(resolved.message->find("using the default of 100 per hour") != std::string::npos);
	}
}
