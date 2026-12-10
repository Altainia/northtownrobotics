#include <catch2/catch_test_macros.hpp>

#include <Wt/WDateTime.h>

#include <optional>
#include <string>
#include <vector>

#include "contact/contact.hpp"
#include "display/date_format.hpp"
#include "mail/contact_digest.hpp"

namespace
{
	contact_submission_entry make_submission(long long id, const std::string& name, int day)
	{
		contact_submission_entry e;
		e.id          = id;
		e.name        = name;
		e.email       = name + "@example.org";
		e.subject     = "A question";
		e.body        = "Please tell me about the robot we are not going to repeat in mail.";
		e.received_at = Wt::WDateTime{Wt::WDate{2026, 3, day}, Wt::WTime{10, 0}};
		return e;
	}
} // namespace

TEST_CASE("with no watermark, every stored submission counts as new")
{
	const std::vector<contact_submission_entry> all{make_submission(1, "ada", 1), make_submission(2, "grace", 2)};

	CHECK(mail::submissions_since(all, std::nullopt).size() == 2);
}

TEST_CASE("only submissions after the watermark count as new")
{
	const std::vector<contact_submission_entry> all{make_submission(1, "ada", 1), make_submission(2, "grace", 2),
	                                                make_submission(3, "katherine", 3)};

	const auto since = mail::submissions_since(all, Wt::WDateTime{Wt::WDate{2026, 3, 2}, Wt::WTime{10, 0}});

	// Strictly after: the submission AT the watermark was in the last digest,
	// and reporting it again would make every digest overlap the one before.
	REQUIRE(since.size() == 1);
	CHECK(since.front().name == "katherine");
}

TEST_CASE("nothing new composes no message at all")
{
	// Not an empty message. A digest that arrives every morning saying
	// 'nothing happened' is the fastest way to teach someone to filter this
	// sender to trash.
	CHECK_FALSE(mail::compose_contact_digest({}, "team@example.org", "https://northtownrobotics.com", "UTC",
	                                         display::date_format{})
	              .has_value());
}

TEST_CASE("a digest names who wrote in, counts them, and links to the inbox")
{
	const std::vector<contact_submission_entry> since{make_submission(1, "ada", 1), make_submission(2, "grace", 2)};

	const auto composed = mail::compose_contact_digest(since, "team@example.org", "https://northtownrobotics.com",
	                                                   "UTC", display::date_format{});

	REQUIRE(composed.has_value());
	CHECK(composed->to == "team@example.org");
	CHECK(composed->kind == mail::message_kind::digest);
	// The count belongs in the subject: it is the whole message for someone
	// reading a notification on a phone.
	CHECK(composed->subject.find("2") != std::string::npos);
	CHECK(composed->body.find("ada") != std::string::npos);
	CHECK(composed->body.find("grace") != std::string::npos);
	CHECK(composed->body.find("https://northtownrobotics.com/admin/inbox") != std::string::npos);
}

TEST_CASE("a digest never carries a submission's body or address")
{
	// The rule this whole composition exists to keep. A stored submission is
	// person-identifying data the team chose to keep in ONE place; copying it
	// into mail spreads it to every inbox that address forwards to.
	const std::vector<contact_submission_entry> since{make_submission(1, "ada", 1)};

	const auto composed = mail::compose_contact_digest(since, "team@example.org", "https://northtownrobotics.com",
	                                                   "UTC", display::date_format{});

	REQUIRE(composed.has_value());
	CHECK(composed->body.find("Please tell me about the robot") == std::string::npos);
	CHECK(composed->body.find("ada@example.org") == std::string::npos);
	CHECK(composed->subject.find("Please tell me") == std::string::npos);
}

TEST_CASE("one submission reads as one, not as '1 submissions'")
{
	const std::vector<contact_submission_entry> since{make_submission(1, "ada", 1)};

	const auto composed = mail::compose_contact_digest(since, "team@example.org", "https://northtownrobotics.com",
	                                                   "UTC", display::date_format{});

	REQUIRE(composed.has_value());
	CHECK(composed->subject.find("submissions") == std::string::npos);
	CHECK(composed->subject.find("submission") != std::string::npos);
}

TEST_CASE("a digest's times are in the site's default format and the display zone")
{
	auto evening = make_submission(1, "ada", 1);
	// 01:30 UTC on the 20th is 7:30 pm on the 19th in Chicago.
	evening.received_at = Wt::WDateTime{Wt::WDate{2026, 11, 20}, Wt::WTime{1, 30}};

	const auto composed = mail::compose_contact_digest(
	  {evening}, "team@example.org", "https://northtownrobotics.com", "America/Chicago", display::date_format{});

	REQUIRE(composed.has_value());
	CHECK(composed->body.find("  - ada, Nov 19") != std::string::npos);
	CHECK(composed->body.find("7:30 pm\n") != std::string::npos);
	CHECK(composed->body.find("2026-11-19 19:30") == std::string::npos);
}
