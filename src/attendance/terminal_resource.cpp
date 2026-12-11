#include "attendance/terminal_resource.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>
#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Serializer.h>
#include <Wt/Json/Value.h>
#include <Wt/WString.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <iostream>
#include <istream>
#include <limits>

#include "attendance/attendance_db.hpp"
#include "text.hpp"
#include "db/shared_connection.hpp"

namespace attendance
{
	namespace
	{
		Wt::Json::Value json_string(const std::string& value)
		{
			return Wt::Json::Value{Wt::WString::fromUTF8(value)};
		}

		terminal_reply json_reply(int status, const Wt::Json::Object& body)
		{
			return terminal_reply{.status  = status,
			                      .body    = Wt::Json::serialize(body, 0),
			                      .headers = {{"Content-Type", "application/json; charset=utf-8"}}};
		}

		// A 400, 503 or 500 says what was wrong in a short machine-readable
		// `error` and a sentence for whoever is reading the terminal's log.
		terminal_reply error_reply(int status, std::string_view error, std::string_view detail)
		{
			Wt::Json::Object body;
			body["error"]  = json_string(std::string{error});
			body["detail"] = json_string(std::string{detail});
			return json_reply(status, body);
		}

		const Wt::Json::Value* member(const Wt::Json::Object& object, const std::string& name)
		{
			const auto found = object.find(name);
			return found == object.end() ? nullptr : &found->second;
		}

		std::optional<std::string> string_member(const Wt::Json::Object& object, const std::string& name)
		{
			const auto* const value = member(object, name);
			if(value == nullptr || value->type() != Wt::Json::Type::String)
			{
				return std::nullopt;
			}
			return static_cast<std::string>(*value);
		}

		// Two digits, or nullopt.
		std::optional<int> digits(std::string_view text, std::size_t at, std::size_t count)
		{
			int value = 0;
			for(std::size_t i = at; i < at + count; ++i)
			{
				if(text[i] < '0' || text[i] > '9')
				{
					return std::nullopt;
				}
				value = value * 10 + (text[i] - '0');
			}
			return value;
		}

		// One entry of the request, read. Anything wrong makes it malformed,
		// which is a per-entry refusal rather than a failed batch: one bad
		// entry must not hold back the queue behind it.
		struct read_entry
		{
			// What the reply's `id` echoes: the entry's id if it sent a
			// string, valid or not, so the terminal can match it.
			std::string echo_id;
			// The id the store keys on: set only when it is a valid UUID,
			// and lowercased, so a resend whose hex digits changed case
			// still matches the entry it repeats.
			std::string                client_id;
			std::string                number;
			std::optional<sys_seconds> at;
			bool                       malformed{false};
		};

		read_entry read(const Wt::Json::Value& value)
		{
			read_entry entry;
			if(value.type() != Wt::Json::Type::Object)
			{
				entry.malformed = true;
				return entry;
			}
			const Wt::Json::Object& object = value;

			if(const auto id = string_member(object, "id"); id.has_value())
			{
				entry.echo_id = *id;
				if(valid_entry_id(*id))
				{
					entry.client_id = text::to_lower(*id);
				}
			}
			if(const auto number = string_member(object, "number"); number.has_value())
			{
				entry.number = *number;
			}
			if(const auto at = string_member(object, "at"); at.has_value())
			{
				entry.at = parse_utc_time(*at);
			}
			entry.malformed = entry.client_id.empty() || !valid_number(entry.number) || !entry.at.has_value();
			return entry;
		}

		Wt::Json::Object result_json(const std::string& id, const record_result& result)
		{
			Wt::Json::Object out;
			out["id"]     = json_string(id);
			out["status"] = json_string(std::string{to_string(result.status)});
			if(result.status != entry_status::refused && !result.name.empty())
			{
				out["name"] = json_string(result.name);
			}
			if(result.reason.has_value())
			{
				out["reason"] = json_string(std::string{to_string(*result.reason)});
			}
			return out;
		}

		Wt::Json::Object roster_json(const roster_page& page)
		{
			Wt::Json::Array changes;
			for(const auto& change: page.changes)
			{
				Wt::Json::Object c;
				c["seq"]    = Wt::Json::Value{change.seq};
				c["kind"]   = json_string(std::string{to_string(change.kind)});
				c["number"] = json_string(change.number);
				if(change.kind == roster_kind::upsert)
				{
					c["name"] = json_string(change.name);
				}
				changes.push_back(Wt::Json::Value{std::move(c)});
			}
			Wt::Json::Object roster;
			roster["full"]    = Wt::Json::Value{page.full};
			roster["through"] = Wt::Json::Value{page.through};
			roster["changes"] = Wt::Json::Value{std::move(changes)};
			return roster;
		}

		// roster_after: omitted or null is 0; otherwise a whole number, 0 or
		// more. Anything else is a malformed body.
		std::optional<long long> read_roster_after(const Wt::Json::Object& body)
		{
			const auto* const value = member(body, "roster_after");
			if(value == nullptr || value->isNull())
			{
				return 0;
			}
			if(value->type() != Wt::Json::Type::Number)
			{
				return std::nullopt;
			}
			const double number = *value;
			// 2^53: past it a double no longer holds every whole number.
			constexpr double largest = 9007199254740992.0;
			if(!std::isfinite(number) || number < 0 || number > largest || std::floor(number) != number)
			{
				return std::nullopt;
			}
			return static_cast<long long>(number);
		}
	} // namespace

	std::optional<std::string> bearer_key(std::string_view authorization)
	{
		const auto                 trimmed = text::trim(authorization);
		constexpr std::string_view scheme  = "bearer";
		if(trimmed.size() <= scheme.size() || !text::istarts_with(trimmed, scheme) ||
		   (trimmed[scheme.size()] != ' ' && trimmed[scheme.size()] != '\t'))
		{
			return std::nullopt;
		}
		const auto key = text::trim(trimmed.substr(scheme.size()));
		if(key.empty())
		{
			return std::nullopt;
		}
		return std::string{key};
	}

	std::optional<sys_seconds> parse_utc_time(std::string_view text)
	{
		// YYYY-MM-DDTHH:MM:SS, then an optional .fraction, then Z.
		constexpr std::size_t base = 19;
		if(text.size() < base + 1 || text.back() != 'Z' || text[4] != '-' || text[7] != '-' || text[10] != 'T' ||
		   text[13] != ':' || text[16] != ':')
		{
			return std::nullopt;
		}
		const auto fraction = text.substr(base, text.size() - base - 1);
		if(!fraction.empty())
		{
			if(fraction.size() < 2 || fraction.front() != '.' ||
			   !std::ranges::all_of(fraction.substr(1), [](char c) { return c >= '0' && c <= '9'; }))
			{
				return std::nullopt;
			}
		}

		const auto year   = digits(text, 0, 4);
		const auto month  = digits(text, 5, 2);
		const auto day    = digits(text, 8, 2);
		const auto hour   = digits(text, 11, 2);
		const auto minute = digits(text, 14, 2);
		const auto second = digits(text, 17, 2);
		if(!year || !month || !day || !hour || !minute || !second || *hour > 23 || *minute > 59 || *second > 59)
		{
			return std::nullopt;
		}
		const std::chrono::year_month_day date{std::chrono::year{*year},
		                                       std::chrono::month{static_cast<unsigned>(*month)},
		                                       std::chrono::day{static_cast<unsigned>(*day)}};
		if(!date.ok())
		{
			return std::nullopt;
		}
		return std::chrono::sys_days{date} + std::chrono::hours{*hour} + std::chrono::minutes{*minute} +
		       std::chrono::seconds{*second};
	}

	namespace
	{
		// A bad, missing or revoked key gets a 401 and nothing else: no
		// sentence that could tell a guesser which.
		terminal_reply unauthorized()
		{
			return terminal_reply{.status = 401, .headers = {{"WWW-Authenticate", "Bearer"}}};
		}
	} // namespace

	std::optional<terminal_reply> refuse_before_store(const terminal_request& request)
	{
		if(request.method != "POST")
		{
			auto reply = error_reply(405, "method_not_allowed", "This endpoint answers POST only.");
			reply.headers.emplace_back("Allow", "POST");
			return reply;
		}
		if(!bearer_key(request.authorization).has_value())
		{
			return unauthorized();
		}
		return std::nullopt;
	}

	terminal_reply answer_terminal(const terminal_request& request, attendance_db& store, sys_seconds now,
	                               std::optional<const time_zone*> zone)
	{
		if(auto refused = refuse_before_store(request); refused.has_value())
		{
			return *refused;
		}

		const auto terminal = store.terminal_for_key(*bearer_key(request.authorization));
		if(!terminal.has_value())
		{
			return unauthorized();
		}

		// Every authenticated request, whatever happens next: a terminal that
		// is talking but being refused shows as seen on the terminals screen,
		// which is what tells an admin the problem is its requests, not its
		// network.
		store.mark_seen(terminal->id, now);

		if(!zone.has_value())
		{
			return error_reply(503, "time_zone_not_configured",
			                   std::string{timezone_setting} +
			                     " is not set on the site, so it cannot tell which day an entry belongs to. Retry "
			                     "later; nothing was recorded.");
		}

		if(request.body_too_large)
		{
			return error_reply(400, "malformed_body", "The body is larger than 256 KB. Send at most 500 entries.");
		}

		Wt::Json::Value      parsed;
		Wt::Json::ParseError parse_error;
		if(!Wt::Json::parse(request.body, parsed, parse_error, true) || parsed.type() != Wt::Json::Type::Object)
		{
			return error_reply(400, "malformed_body", "The body is not a JSON object.");
		}
		const Wt::Json::Object& body = parsed;

		const auto roster_after = read_roster_after(body);
		if(!roster_after.has_value())
		{
			return error_reply(400, "malformed_body", "roster_after must be a whole number, 0 or more.");
		}

		const auto* const entries_value = member(body, "entries");
		if(entries_value == nullptr || entries_value->type() != Wt::Json::Type::Array)
		{
			return error_reply(400, "malformed_body", "entries must be an array (empty to only fetch the roster).");
		}
		const Wt::Json::Array& entries = *entries_value;
		if(entries.size() > max_entries_per_request)
		{
			return error_reply(400, "malformed_body", "At most 500 entries per request; send the rest after.");
		}

		// In request order, one per entry, refusals included.
		Wt::Json::Array results;
		for(const auto& value: entries)
		{
			const auto entry  = read(value);
			const auto result = entry.malformed
			                      ? store.refuse_malformed(terminal->id, entry.client_id, entry.number, entry.at, now)
			                      : store.record(terminal->id, entry.client_id, entry.number, *entry.at, now, *zone);
			results.push_back(Wt::Json::Value{result_json(entry.echo_id, result)});
		}

		Wt::Json::Object reply;
		reply["results"] = Wt::Json::Value{std::move(results)};
		reply["roster"]  = Wt::Json::Value{roster_json(store.roster_after(*roster_after))};
		auto out         = json_reply(200, reply);
		return out;
	}
} // namespace attendance

terminal_resource::terminal_resource(std::string db_path): m_db_path{std::move(db_path)} {}

terminal_resource::~terminal_resource()
{
	beingDeleted();
}

void terminal_resource::handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response)
{
	// This thread's database sessions, put back to rest after whatever
	// ran on it last (db/shared_connection.hpp).
	db::settle_this_thread();
	attendance::terminal_reply reply;
	try
	{
		attendance::terminal_request in{.method = request.method()};
		if(const auto header = request.headerValue("Authorization"); !header.empty())
		{
			in.authorization = header;
		}

		if(auto refused = attendance::refuse_before_store(in); refused.has_value())
		{
			// Before any database is opened: a GET or a keyless POST from
			// anywhere on the internet costs no session and no migrator run.
			reply = std::move(*refused);
		}
		else
		{
			// Read at most one byte past the limit: enough to know it was passed,
			// never the whole of an oversized body.
			if(request.contentLength() > static_cast<::int64_t>(attendance::max_body_bytes))
			{
				in.body_too_large = true;
			}
			else
			{
				std::string body(attendance::max_body_bytes + 1, '\0');
				request.in().read(body.data(), static_cast<std::streamsize>(body.size()));
				body.resize(static_cast<std::size_t>(request.in().gcount()));
				in.body_too_large = body.size() > attendance::max_body_bytes;
				in.body           = std::move(body);
			}

			// One store per request, as attachment_resource opens its
			// user_db: a Wt::Dbo::Session is not thread-safe, and requests
			// arrive on the server's threads.
			attendance::attendance_db store{m_db_path};
			const auto now = std::chrono::time_point_cast<std::chrono::seconds>(std::chrono::system_clock::now());
			reply          = attendance::answer_terminal(in, store, now, attendance::team_zone());
		}
	}
	catch(const std::exception& e)
	{
		// Never the request: its Authorization header is the key.
		std::cerr << "attendance: the terminal endpoint failed: " << e.what() << "\n";
		reply = attendance::terminal_reply{
		  .status = 500,
		  .body = R"({"error":"server_error","detail":"The site could not answer. Retry later; resend everything."})",
		  .headers = {{"Content-Type", "application/json; charset=utf-8"}}};
	}

	response.setStatus(reply.status);
	// Never cached: every reply is about this request's entries.
	response.addHeader("Cache-Control", "no-store");
	for(const auto& [name, value]: reply.headers)
	{
		if(name == "Content-Type")
		{
			response.setMimeType(value);
		}
		else
		{
			response.addHeader(name, value);
		}
	}
	response.out() << reply.body;
}
