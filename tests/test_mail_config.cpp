#include <catch2/catch_test_macros.hpp>

#include <map>
#include <string>

#include "mail/config.hpp"

namespace
{
	// A stand-in for getenv, so no test mutates this process's real
	// environment — two Catch2 tests in one binary share it, and a test that
	// set a variable would leak into whichever ran next.
	auto env_from(std::map<std::string, std::string> values)
	{
		return [values = std::move(values)](const char* name) -> std::string {
			const auto found = values.find(name);
			return found == values.end() ? std::string{} : found->second;
		};
	}
} // namespace

TEST_CASE("mail is unconfigured when no SMTP host is set")
{
	// The supported state that today's deployment and every dev machine are
	// in. Not an error: nothing may throw, and every caller must be able to
	// ask and get on with its day.
	const auto cfg = mail::config_from(env_from({}));

	CHECK_FALSE(cfg.configured());
}

TEST_CASE("a host alone is enough to be configured, and the port defaults")
{
	const auto cfg = mail::config_from(env_from({{"NORTHTOWN_SMTP_HOST", "smtp.example.org"}}));

	CHECK(cfg.configured());
	CHECK(cfg.smtp_host == "smtp.example.org");
	// 587 rather than 25: submission with STARTTLS is what a real provider
	// offers, and a default of 25 would silently try an unauthenticated relay.
	CHECK(cfg.smtp_port == 587);
}

TEST_CASE("transport encryption defaults to starttls, and is read when supplied")
{
	// Finding 1: the transport used to hard-code StartTLS with no
	// configuration path at all, which fails against an implicit-TLS
	// provider (port 465) and against any server that does not advertise
	// STARTTLS support — mailpit, the deployment script's SMTP sink, among
	// them.
	const auto defaults = mail::config_from(env_from({{"NORTHTOWN_SMTP_HOST", "h"}}));
	CHECK(defaults.smtp_encryption == "starttls");

	const auto supplied =
	  mail::config_from(env_from({{"NORTHTOWN_SMTP_HOST", "h"}, {"NORTHTOWN_SMTP_ENCRYPTION", "none"}}));
	CHECK(supplied.smtp_encryption == "none");
}

TEST_CASE("digest times default, and are read when supplied")
{
	const auto defaults = mail::config_from(env_from({{"NORTHTOWN_SMTP_HOST", "h"}}));
	CHECK(defaults.digest_timezone == "America/Chicago");
	CHECK(defaults.contact_digest_at == "07:30");
	CHECK(defaults.digest_default_at == "07:30");

	const auto supplied = mail::config_from(env_from({{"NORTHTOWN_SMTP_HOST", "h"},
	                                                  {"NORTHTOWN_CONTACT_DIGEST_AT", "18:00"},
	                                                  {"NORTHTOWN_DIGEST_TZ", "America/Denver"}}));
	CHECK(supplied.contact_digest_at == "18:00");
	CHECK(supplied.digest_timezone == "America/Denver");
}

TEST_CASE("the digest zone: NORTHTOWN_DIGEST_TZ wins, then NORTHTOWN_TIMEZONE, then America/Chicago")
{
	CHECK(mail::config_from(
	        env_from({{"NORTHTOWN_DIGEST_TZ", "America/Denver"}, {"NORTHTOWN_TIMEZONE", "America/New_York"}}))
	        .digest_timezone == "America/Denver");
	CHECK(mail::config_from(env_from({{"NORTHTOWN_TIMEZONE", "America/New_York"}})).digest_timezone ==
	      "America/New_York");
	CHECK(mail::config_from(env_from({})).digest_timezone == "America/Chicago");
}

TEST_CASE("a time of day parses to minutes from midnight")
{
	CHECK(mail::minutes_from_midnight("00:00") == 0);
	CHECK(mail::minutes_from_midnight("07:30") == 450);
	CHECK(mail::minutes_from_midnight("23:45") == 1425);
}

TEST_CASE("an unparseable time of day is refused rather than coerced")
{
	// Coercing "8am" or "25:00" to some default would send a member's digest
	// at an hour they did not choose and give them no way to notice.
	for(const auto* const bad: {"", "8am", "25:00", "07:60", "7:30", "07-30", "07:30:00"})
	{
		INFO("input: " << bad);
		CHECK_FALSE(mail::minutes_from_midnight(bad).has_value());
	}
}

// --- prefer_environment: the config file as a fallback store ---------------
//
// wt_config.xml is seeded into the data volume and edited by the operator, so
// settings may live there instead of in the environment. The environment wins
// where both are present, which is what keeps every existing deployment
// behaving exactly as it did before the file could carry these at all.

TEST_CASE("a value set only in the config file is used")
{
	const auto read =
	  mail::prefer_environment(env_from({}), env_from({{"NORTHTOWN_SMTP_HOST", "smtp.file.example"}}));
	const auto c = mail::config_from(read);
	CHECK(c.smtp_host == "smtp.file.example");
	CHECK(c.configured());
}

TEST_CASE("the environment beats the config file for the same setting")
{
	const auto read = mail::prefer_environment(env_from({{"NORTHTOWN_SMTP_HOST", "smtp.env.example"}}),
	                                           env_from({{"NORTHTOWN_SMTP_HOST", "smtp.file.example"}}));
	CHECK(mail::config_from(read).smtp_host == "smtp.env.example");
}

TEST_CASE("the two sources combine per setting, not all-or-nothing")
{
	// The case an operator actually lands in: credentials kept out of the
	// image in the environment, everything else written down in the file.
	const auto read = mail::prefer_environment(env_from({{"NORTHTOWN_SMTP_PASSWORD", "from-the-environment"}}),
	                                           env_from({{"NORTHTOWN_SMTP_HOST", "smtp.file.example"},
	                                                     {"NORTHTOWN_SMTP_USER", "site@example.org"},
	                                                     {"NORTHTOWN_SMTP_PASSWORD", "from-the-file"}}));
	const auto c    = mail::config_from(read);
	CHECK(c.smtp_host == "smtp.file.example");
	CHECK(c.smtp_user == "site@example.org");
	CHECK(c.smtp_password == "from-the-environment");
}

TEST_CASE("an empty environment value does not mask the config file")
{
	// getenv returns "" for a variable that is set but blank, and the reader
	// this module already uses cannot tell that from unset. Treating blank as
	// "not set" is what makes `docker run -e NORTHTOWN_SMTP_HOST=` fall
	// through to the file rather than silently disabling mail.
	const auto read = mail::prefer_environment(env_from({{"NORTHTOWN_SMTP_HOST", ""}}),
	                                           env_from({{"NORTHTOWN_SMTP_HOST", "smtp.file.example"}}));
	CHECK(mail::config_from(read).smtp_host == "smtp.file.example");
}

TEST_CASE("with neither source set, mail stays unconfigured")
{
	const auto read = mail::prefer_environment(env_from({}), env_from({}));
	CHECK_FALSE(mail::config_from(read).configured());
}
