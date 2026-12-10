#pragma once

#include <Wt/WResource.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "attendance/team_clock.hpp"

// The door terminal's endpoint, POST /attendance/terminal (attendance spec
// §4). docs/attendance-terminal-protocol.md is the same contract written for
// the terminal's builders; a change here is a change there.
//
// Mounted by main.cpp as a resource, so it answers before any session
// exists, and it must reach the app through the reverse proxy — never be
// file-served — or the key check never runs (CLAUDE.md, beside /attachment/).
namespace attendance
{
	class attendance_db;

	// Global constraints: at most 500 entries per request, and a body of at
	// most 256 KB, so a weekend's outage drains in a few requests and one
	// request can never be large.
	inline constexpr std::size_t max_entries_per_request = 500;
	inline constexpr std::size_t max_body_bytes          = 256 * 1024;

	// One request, as the answer needs it. Wt::Http::Request cannot be built
	// outside Wt, so handleRequest copies what matters into this and
	// everything below is testable without a server.
	struct terminal_request
	{
		std::string method;
		// The Authorization header, verbatim.
		std::string authorization;
		std::string body;
		// More than max_body_bytes arrived: `body` is then incomplete.
		bool body_too_large{false};
	};

	struct terminal_reply
	{
		int status{200};
		// JSON, or empty (a 401 carries no detail).
		std::string                                      body;
		std::vector<std::pair<std::string, std::string>> headers;
	};

	// What can be answered from the request alone, before any database is
	// opened: 405 for anything but POST, and 401 for an Authorization header
	// that is missing or is not "Bearer <something>". nullopt when the
	// request needs the store. handleRequest asks this first, so junk from
	// the internet never opens a session or runs the migrator.
	std::optional<terminal_reply> refuse_before_store(const terminal_request& request);

	// The whole exchange (refuse_before_store's answers included): authenticate, stamp last_seen_at, check the zone,
	// read the body, record each entry in request order, and add the
	// roster page. `zone` is team_zone(), passed in so a test can leave it
	// unset.
	terminal_reply answer_terminal(const terminal_request& request, attendance_db& store, sys_seconds now,
	                               std::optional<const time_zone*> zone);

	// The key from "Bearer <key>" (the scheme in any case, one or more
	// spaces), or nullopt.
	std::optional<std::string> bearer_key(std::string_view authorization);

	// "2026-11-21T22:14:03Z", optionally with a fraction of a second, which
	// is dropped. UTC only: the trailing Z is required and an offset is not
	// accepted, because a terminal that sends local time is a terminal whose
	// entries land on the wrong day.
	std::optional<sys_seconds> parse_utc_time(std::string_view text);

	// valid_entry_id (a UUID's text form) is attendance_db.hpp's: the store
	// refuses any other id too.
} // namespace attendance

class terminal_resource: public Wt::WResource
{
public:
	explicit terminal_resource(std::string db_path);
	~terminal_resource() override;

protected:
	void handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response) override;

private:
	std::string m_db_path;
};
