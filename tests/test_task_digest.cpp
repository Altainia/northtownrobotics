#include <catch2/catch_test_macros.hpp>

#include <Wt/WDate.h>
#include <Wt/WTime.h>

#include <string>
#include <vector>

#include "display/date_format.hpp"
#include "mail/task_digest.hpp"

namespace
{
	mail::digest_item item(const std::string& title, const std::string& actor, const std::string& kind,
	                       int hour_utc)
	{
		mail::digest_item d;
		d.task_id     = 7;
		d.task_title  = title;
		d.actor_name  = actor;
		d.kind        = kind;
		d.occurred_at = Wt::WDateTime{Wt::WDate{2026, 8, 25}, Wt::WTime{hour_utc, 0}};
		return d;
	}

	std::vector<mail::digest_item> many(int count)
	{
		std::vector<mail::digest_item> items;
		for(int i = 0; i < count; ++i)
		{
			items.push_back(item("Task " + std::to_string(i), "Ada", "commented", 12));
		}
		return items;
	}
} // namespace

TEST_CASE("nothing to report composes no message at all")
{
	// Not an empty message, and not "nothing happened today" — a digest that
	// arrives every morning saying nothing is how a sender gets filtered to
	// trash. This is the same rule compose_contact_digest follows.
	CHECK_FALSE(mail::compose_task_digest({}, "ada@example.org",
	                                       "https://northtownrobotics.com", "America/Chicago", display::date_format{})
	              .has_value());
}

TEST_CASE("a digest names the task, the actor and what happened")
{
	const auto m = mail::compose_task_digest({item("Rebuild the intake", "Ada", "commented", 12)},
	                                          "ada@example.org", "https://northtownrobotics.com",
	                                          "America/Chicago", display::date_format{});
	REQUIRE(m.has_value());
	CHECK(m->to == "ada@example.org");
	CHECK(m->body.find("Rebuild the intake") != std::string::npos);
	CHECK(m->body.find("Ada") != std::string::npos);
	CHECK(m->body.find("commented") != std::string::npos);
}

TEST_CASE("every entry links back to its task rather than reproducing it")
{
	const auto m = mail::compose_task_digest({item("Rebuild the intake", "Ada", "commented", 12)},
	                                          "ada@example.org", "https://northtownrobotics.com",
	                                          "America/Chicago", display::date_format{});
	REQUIRE(m.has_value());
	CHECK(m->body.find("https://northtownrobotics.com/tasks/7") != std::string::npos);
}

TEST_CASE("times are shown in the display zone, not UTC")
{
	// 12:00 UTC is 07:00 in Chicago on this date. A digest printing UTC would
	// name an hour nothing happened at.
	const auto m = mail::compose_task_digest({item("Rebuild the intake", "Ada", "commented", 12)},
	                                          "ada@example.org", "https://northtownrobotics.com",
	                                          "America/Chicago", display::date_format{});
	REQUIRE(m.has_value());
	// In the site's default format (the recipient never chose one).
	CHECK(m->body.find("7:00 am") != std::string::npos);
	CHECK(m->body.find("12:00") == std::string::npos);
}

TEST_CASE("times follow the recipient's clock")
{
	const auto m = mail::compose_task_digest({item("Rebuild the intake", "Ada", "commented", 23)},
	                                          "ada@example.org", "https://northtownrobotics.com",
	                                          "America/Chicago",
	                                          display::date_format{display::date_order::day_first, true});
	REQUIRE(m.has_value());
	// 23:00 UTC is 18:00 in Chicago on this date (CDT).
	CHECK(m->body.find("Activity on tasks you watch that you have not read yet.\n\n25 Aug") != std::string::npos);
	CHECK(m->body.find("18:00  Ada commented") != std::string::npos);
	CHECK(m->body.find("6:00 pm") == std::string::npos);
}

TEST_CASE("each entry says which day it happened")
{
	// An item stays in every digest until it is read, so a first digest can
	// span weeks; a bare "2:15 pm" from Monday read on Thursday as Thursday
	// afternoon (review #26).
	auto monday        = item("Wire the intake", "Ada", "commented", 19);
	monday.occurred_at = Wt::WDateTime{Wt::WDate{2026, 8, 24}, Wt::WTime{19, 15}};
	const auto m       = mail::compose_task_digest({monday, item("Rebuild the intake", "Ada", "commented", 12)},
	                                                "ada@example.org", "https://northtownrobotics.com",
	                                                "America/Chicago", display::date_format{});
	REQUIRE(m.has_value());
	CHECK(m->body.find("Aug 24") != std::string::npos);
	CHECK(m->body.find("2:15 pm  Ada commented on \"Wire the intake\"") != std::string::npos);
	CHECK(m->body.find("Aug 25") != std::string::npos);
}

TEST_CASE("at most ten entries are listed")
{
	const auto m = mail::compose_task_digest(many(14), "ada@example.org",
	                                          "https://northtownrobotics.com", "America/Chicago", display::date_format{});
	REQUIRE(m.has_value());
	CHECK(m->body.find("Task 9") != std::string::npos);
	CHECK(m->body.find("Task 10") == std::string::npos);
}

TEST_CASE("a truncated digest says how many it left out")
{
	const auto m = mail::compose_task_digest(many(14), "ada@example.org",
	                                          "https://northtownrobotics.com", "America/Chicago", display::date_format{});
	REQUIRE(m.has_value());
	CHECK(m->body.find("and 4 more") != std::string::npos);
}

TEST_CASE("exactly ten entries are not truncated")
{
	// The off-by-one that would say "and 0 more".
	const auto m = mail::compose_task_digest(many(10), "ada@example.org",
	                                          "https://northtownrobotics.com", "America/Chicago", display::date_format{});
	REQUIRE(m.has_value());
	CHECK(m->body.find("more") == std::string::npos);
}

TEST_CASE("the subject says how much there is without naming any of it")
{
	const auto m = mail::compose_task_digest(many(3), "ada@example.org",
	                                          "https://northtownrobotics.com", "America/Chicago", display::date_format{});
	REQUIRE(m.has_value());
	CHECK(m->subject.find("3") != std::string::npos);
	CHECK(m->subject.find("Task 0") == std::string::npos);
}
