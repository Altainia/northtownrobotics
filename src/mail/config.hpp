#pragma once

#include <functional>
#include <optional>
#include <string>

namespace mail
{
	// Read from the environment, never from wt_config.xml. That file has a
	// <properties> block that would be the natural home, but the Dockerfile
	// copies it INTO the image — so a credential there ships inside the image,
	// and any change to it needs a rebuild. See the spec's Future work: once
	// the file is mounted rather than baked, this moves.
	struct config
	{
		std::string smtp_host;
		int         smtp_port{587};
		std::string smtp_user;
		std::string smtp_password;
		std::string from_address;

		// "starttls" (default), "tls", or "none" — case-insensitive. Read
		// here as a plain string, not mapped to Wt's enum, so this header
		// never needs a Wt Mail include; see smtp_transport.hpp's
		// encryption_from() for the mapping and its fallback rule.
		std::string smtp_encryption{"starttls"};

		// The team address contact digests go to. Part A sends to this and to
		// nothing else — no member data is involved anywhere in this part.
		std::string contact_notify_to;

		// "HH:MM", 24-hour. The contact digest's own time (that digest goes to
		// a team address, which has no preferences), and the time a member's
		// preference will start at when Part D adds one.
		std::string contact_digest_at{"07:30"};
		std::string digest_default_at{"07:30"};

		// One zone for the whole site — see the spec on why this is not
		// per-member. NORTHTOWN_DIGEST_TZ, then NORTHTOWN_TIMEZONE, then this.
		std::string digest_timezone{"America/Chicago"};

		// The host is the single load-bearing setting: without somewhere to
		// connect, nothing else can be used for anything. Everything in this
		// module asks this before acting, and answers false by doing nothing
		// rather than by throwing.
		bool configured() const { return !smtp_host.empty(); }
	};

	// `read` is injected rather than calling std::getenv directly so tests
	// never mutate this process's environment: Catch2 runs many cases in one
	// binary, and a test that set a variable would leak into the next.
	config config_from(const std::function<std::string(const char*)>& read);

	// Composes the two places a setting may come from into the single reader
	// config_from() takes: the environment first, the wt_config.xml properties
	// behind it.
	//
	// The environment wins deliberately. wt_config.xml is seeded into the data
	// volume so an operator can edit it, which makes it the natural home for
	// settings they want written down — but a deployment that already passes
	// these as `docker run -e` must keep behaving exactly as it did, and the
	// more immediate source is the one to honour when both are present.
	//
	// A BLANK environment value counts as unset and falls through to the
	// file. getenv() cannot distinguish "set to empty" from "not set" through
	// the std::string reader this module uses, and treating blank as a real
	// value would let `-e NORTHTOWN_SMTP_HOST=` silently disable mail while
	// the file plainly says otherwise.
	std::function<std::string(const char*)> prefer_environment(std::function<std::string(const char*)> environment,
	                                                           std::function<std::string(const char*)> file);

	// Minutes from midnight for a strict "HH:MM", or nullopt.
	//
	// Strict on purpose. Coercing "8am" or "25:00" to a default would send a
	// digest at an hour nobody chose, and give them no way to notice it had
	// happened.
	std::optional<int> minutes_from_midnight(const std::string& hhmm);
} // namespace mail
