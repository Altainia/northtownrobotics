#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Value.h>

#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <format>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "attendance/attendance_db.hpp"
#include "attendance/team_clock.hpp"
#include "attendance/terminal_resource.hpp"
#include "auth/user_db.hpp"
#include "db/migrator.hpp"

// The door terminal's endpoint (attendance spec §4), driven through
// answer_terminal: everything handleRequest does but copy the request in and
// the reply out, which Wt::Http cannot be constructed to test.
namespace
{
	using namespace std::chrono_literals;
	using attendance::sys_seconds;

	class temp_db_file
	{
	public:
		explicit temp_db_file(const std::string& stem):
		  m_path{std::filesystem::temp_directory_path() / (stem + "-" + std::to_string(::getpid()) + ".sqlite3")}
		{
			std::filesystem::remove(m_path);
		}
		~temp_db_file() { std::filesystem::remove(m_path); }

		temp_db_file(const temp_db_file&)            = delete;
		temp_db_file& operator=(const temp_db_file&) = delete;

		std::string path() const { return m_path.string(); }

	private:
		std::filesystem::path m_path;
	};

	long long count_rows(const std::string& path, const std::string& sql)
	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{raw};
		return raw.query<long long>(sql).resultValue();
	}

	void execute(const std::string& path, const std::string& sql)
	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{raw};
		raw.execute(sql);
		t.commit();
	}

	const attendance::time_zone* chicago()
	{
		return *attendance::zone_named("America/Chicago");
	}

	// "2026-11-21T22:14:03Z"
	std::string iso(sys_seconds at)
	{
		return std::format("{:%FT%TZ}", at);
	}

	// A fixed UUID per small integer, so a resend names the same entry.
	std::string uuid(int n)
	{
		return std::format("3f2b8c4e-1d7a-4b5e-9c3f-{:012d}", n);
	}

	struct entry
	{
		std::string id;
		std::string number;
		sys_seconds at;
	};

	std::string body_of(long long roster_after, const std::vector<entry>& entries)
	{
		std::string out = std::format(R"({{"roster_after": {}, "entries": [)", roster_after);
		for(std::size_t i = 0; i < entries.size(); ++i)
		{
			out += std::format(R"({}{{"id": "{}", "number": "{}", "at": "{}"}})", i == 0 ? "" : ", ", entries[i].id,
			                   entries[i].number, iso(entries[i].at));
		}
		return out + "]}";
	}

	// A user_db and an attendance_db on one file; Sam (number 001234) and Ria
	// (number 000088) are students. The site's clock is `now`; the terminal was
	// registered at `registered`.
	struct fixture
	{
		explicit fixture(const std::string& stem): file{stem}
		{
			attendance::attendance_db::install_hooks(users, [this] { return clock; });
			store.set_clock([this] { return clock; });
			admin = users.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
			sam   = users.create_user("sam", "Sam Student", auth::role::student, auth::actor::system())->user_id;
			ria   = users.create_user("ria", "Ria", auth::role::student, auth::actor::system())->user_id;
			REQUIRE_FALSE(store.assign_number(sam, "001234").has_value());
			REQUIRE_FALSE(store.assign_number(ria, "000088").has_value());
			registered = clock;
			terminal   = store.register_terminal("Front door");
			// An evening a few days after registration.
			clock += 72h;
		}

		attendance::terminal_reply post(const std::string& body, std::optional<std::string> key = std::nullopt)
		{
			return attendance::answer_terminal(
			  attendance::terminal_request{
			    .method = "POST", .authorization = "Bearer " + key.value_or(terminal.plaintext_key), .body = body},
			  store, clock, chicago());
		}

		temp_db_file              file;
		auth::user_db             users{file.path()};
		attendance::attendance_db store{file.path(), attendance::people_from(users)};
		// 2026-11-20, 18:00 UTC (noon in Chicago).
		sys_seconds                     clock{std::chrono::sys_days{std::chrono::year{2026} / 11 / 20} + 18h};
		sys_seconds                     registered{};
		attendance::registered_terminal terminal;
		long long                       admin{0};
		long long                       sam{0};
		long long                       ria{0};
	};

	Wt::Json::Object parse(const attendance::terminal_reply& reply)
	{
		Wt::Json::Object out;
		Wt::Json::parse(reply.body, out);
		return out;
	}

	struct result_view
	{
		std::string id;
		std::string status;
		std::string name;
		std::string reason;
	};

	std::vector<result_view> results_of(const attendance::terminal_reply& reply)
	{
		std::vector<result_view> out;
		const auto               body    = parse(reply);
		const Wt::Json::Array&   results = body.get("results");
		for(const auto& value: results)
		{
			const Wt::Json::Object& r = value;
			out.push_back(result_view{.id     = r.get("id").orIfNull(std::string{}),
			                          .status = r.get("status").orIfNull(std::string{}),
			                          .name   = r.get("name").orIfNull(std::string{}),
			                          .reason = r.get("reason").orIfNull(std::string{})});
		}
		return out;
	}

	std::string header(const attendance::terminal_reply& reply, const std::string& name)
	{
		for(const auto& [n, v]: reply.headers)
		{
			if(n == name)
			{
				return v;
			}
		}
		return {};
	}
} // namespace

TEST_CASE("a bad key, a missing key and a revoked key each get 401 with no body")
{
	fixture    f{"ntr-test-terminal-auth"};
	const auto body = body_of(0, {});

	CHECK(f.post(body).status == 200);

	const auto bad = f.post(body, "not-the-key");
	CHECK(bad.status == 401);
	CHECK(bad.body.empty());
	CHECK(header(bad, "WWW-Authenticate") == "Bearer");

	const auto none = attendance::answer_terminal(attendance::terminal_request{.method = "POST", .body = body},
	                                              f.store, f.clock, chicago());
	CHECK(none.status == 401);
	CHECK(none.body.empty());

	REQUIRE(f.store.revoke_terminal(f.terminal.id));
	const auto revoked = f.post(body);
	CHECK(revoked.status == 401);
	CHECK(revoked.body.empty());
	// Revoking twice is no change.
	CHECK_FALSE(f.store.revoke_terminal(f.terminal.id));
	CHECK(f.store.terminals().front().revoked_at.has_value());
}

TEST_CASE("only POST is answered")
{
	fixture    f{"ntr-test-terminal-method"};
	const auto reply = attendance::answer_terminal(
	  attendance::terminal_request{.method = "GET", .authorization = "Bearer " + f.terminal.plaintext_key}, f.store,
	  f.clock, chicago());
	CHECK(reply.status == 405);
	CHECK(header(reply, "Allow") == "POST");
}

TEST_CASE("a malformed body gets 400 and records nothing")
{
	fixture f{"ntr-test-terminal-malformed-body"};
	for(const auto* body: {"", "not json", "[]", R"({"roster_after": 0})", R"({"entries": {}})",
	                       R"({"roster_after": -1, "entries": []})", R"({"roster_after": 1.5, "entries": []})",
	                       R"({"roster_after": "3", "entries": []})"})
	{
		INFO(body);
		const auto reply = f.post(body);
		CHECK(reply.status == 400);
		CHECK(std::string{parse(reply).get("error").orIfNull(std::string{})} == "malformed_body");
	}

	auto too_large = attendance::terminal_request{
	  .method = "POST", .authorization = "Bearer " + f.terminal.plaintext_key, .body = body_of(0, {})};
	too_large.body_too_large = true;
	CHECK(attendance::answer_terminal(too_large, f.store, f.clock, chicago()).status == 400);

	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == 0);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_refused") == 0);
}

TEST_CASE("an unset time zone gets 503 and records nothing, but the terminal still counts as seen")
{
	fixture    f{"ntr-test-terminal-no-zone"};
	const auto reply = attendance::answer_terminal(
	  attendance::terminal_request{.method        = "POST",
	                               .authorization = "Bearer " + f.terminal.plaintext_key,
	                               .body          = body_of(0, {{uuid(1), "001234", f.clock - 1h}})},
	  f.store, f.clock, std::nullopt);
	CHECK(reply.status == 503);
	CHECK(std::string{parse(reply).get("error").orIfNull(std::string{})} == "time_zone_not_configured");
	CHECK(reply.body.find("NORTHTOWN_TIMEZONE") != std::string::npos);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == 0);
	CHECK(f.store.terminals().front().last_seen_at == f.clock);
}

TEST_CASE("every authenticated request stamps last_seen_at, an empty roster poll included")
{
	fixture f{"ntr-test-terminal-last-seen"};
	CHECK_FALSE(f.store.terminals().front().last_seen_at.has_value());
	REQUIRE(f.post(R"({"entries": []})").status == 200);
	CHECK(f.store.terminals().front().last_seen_at == f.clock);

	// A refused request still counts: the terminal is talking.
	f.clock += 10min;
	REQUIRE(f.post("not json").status == 400);
	CHECK(f.store.terminals().front().last_seen_at == f.clock);

	// A rejected key is not this terminal.
	f.clock += 10min;
	REQUIRE(f.post("{}", "wrong").status == 401);
	CHECK(f.store.terminals().front().last_seen_at == f.clock - 10min);
}

TEST_CASE("the first contact gets a full roster; roster_after=n gets the later changes only")
{
	fixture f{"ntr-test-terminal-roster"};

	const auto  first  = parse(f.post(R"({"entries": []})"));
	const auto& roster = static_cast<const Wt::Json::Object&>(first.get("roster"));
	CHECK(static_cast<bool>(roster.get("full")));
	const long long        through = roster.get("through");
	const Wt::Json::Array& changes = roster.get("changes");
	REQUIRE(changes.size() == 2);
	for(const auto& value: changes)
	{
		const Wt::Json::Object& c = value;
		CHECK(static_cast<std::string>(c.get("kind")) == "upsert");
		const std::string number = c.get("number");
		CHECK(static_cast<std::string>(c.get("name")) == (number == "001234" ? "Sam Student" : "Ria"));
	}

	// Nothing since: an empty page, not a full one.
	const auto  same      = parse(f.post(body_of(through, {})));
	const auto& unchanged = static_cast<const Wt::Json::Object&>(same.get("roster"));
	CHECK_FALSE(static_cast<bool>(unchanged.get("full")));
	CHECK(static_cast<long long>(unchanged.get("through")) == through);
	CHECK(static_cast<const Wt::Json::Array&>(unchanged.get("changes")).empty());

	// Ria's number is taken away: exactly that remove, with no name.
	f.store.remove_number(f.ria);
	const auto  later = parse(f.post(body_of(through, {})));
	const auto& delta = static_cast<const Wt::Json::Object&>(later.get("roster"));
	CHECK_FALSE(static_cast<bool>(delta.get("full")));
	const Wt::Json::Array& removed = delta.get("changes");
	REQUIRE(removed.size() == 1);
	const Wt::Json::Object& remove = removed.front();
	CHECK(static_cast<std::string>(remove.get("kind")) == "remove");
	CHECK(static_cast<std::string>(remove.get("number")) == "000088");
	CHECK(static_cast<long long>(remove.get("seq")) == through + 1);
	CHECK(remove.find("name") == remove.end());

	// A terminal whose own database was reset names a seq beyond the latest:
	// the whole list again, now without Ria.
	const auto  reset = parse(f.post(body_of(through + 100, {})));
	const auto& full  = static_cast<const Wt::Json::Object&>(reset.get("roster"));
	CHECK(static_cast<bool>(full.get("full")));
	CHECK(static_cast<const Wt::Json::Array&>(full.get("changes")).size() == 1);
}

TEST_CASE("arrived then left for two entries; a third within 60 s is duplicate")
{
	fixture    f{"ntr-test-terminal-arrived-left"};
	const auto arrive = f.clock - 3h;
	const auto reply  = f.post(body_of(
    0, {{uuid(1), "001234", arrive}, {uuid(2), "001234", arrive + 2h}, {uuid(3), "001234", arrive + 2h + 30s}}));
	REQUIRE(reply.status == 200);
	CHECK(header(reply, "Content-Type").starts_with("application/json"));
	const auto results = results_of(reply);
	REQUIRE(results.size() == 3);
	CHECK(results[0].id == uuid(1));
	CHECK(results[0].status == "arrived");
	CHECK(results[0].name == "Sam Student");
	CHECK(results[0].reason.empty());
	CHECK(results[1].id == uuid(2));
	CHECK(results[1].status == "left");
	CHECK(results[2].id == uuid(3));
	CHECK(results[2].status == "duplicate");
	CHECK(results[2].name == "Sam Student");
	// The double press is recorded, as everything the terminal sends is; it
	// just never counts.
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == 3);

	// The next arrival starts a new visit.
	const auto again = results_of(f.post(body_of(0, {{uuid(4), "001234", arrive + 2h + 10min}})));
	REQUIRE(again.size() == 1);
	CHECK(again[0].status == "arrived");
}

TEST_CASE("a resent batch returns duplicate for every entry and records nothing new")
{
	fixture                  f{"ntr-test-terminal-resend"};
	const auto               t = f.clock - 4h;
	const std::vector<entry> batch{{uuid(1), "001234", t},
	                               {uuid(2), "000088", t + 5min},
	                               {uuid(3), "001234", t + 3h},
	                               {uuid(4), "000088", t + 3h + 1min}};

	const auto first = results_of(f.post(body_of(0, batch)));
	REQUIRE(first.size() == 4);
	CHECK(first[0].status == "arrived");
	CHECK(first[1].status == "arrived");
	CHECK(first[2].status == "left");
	CHECK(first[3].status == "left");
	const auto entries = count_rows(f.file.path(), "select count(*) from attendance_entry");
	CHECK(entries == 4);

	// The reply was lost; the terminal sends the same batch again.
	f.clock += 15min;
	const auto again = results_of(f.post(body_of(0, batch)));
	REQUIRE(again.size() == 4);
	for(std::size_t i = 0; i < again.size(); ++i)
	{
		INFO(i);
		CHECK(again[i].id == batch[i].id);
		CHECK(again[i].status == "duplicate");
		CHECK(again[i].name == (batch[i].number == "001234" ? "Sam Student" : "Ria"));
	}
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == entries);
	// The counts are unchanged: Sam's day is still one 3-hour visit.
	const auto day          = attendance::local_day(t, chicago());
	const auto [start, end] = attendance::day_bounds(day, chicago());
	const auto record = attendance::derive_day(day, f.store.entries_for(f.sam, start, end), f.clock, chicago());
	CHECK(record.counted == 3h);
}

TEST_CASE("a resend whose UUID differs only in letter case is the same entry, echoed as sent")
{
	fixture    f{"ntr-test-terminal-resend-case"};
	const auto t     = f.clock - 4h;
	const auto lower = uuid(7);
	auto       upper = lower;
	for(auto& c: upper)
	{
		if(c >= 'a' && c <= 'f')
		{
			c = static_cast<char>(c - ('a' - 'A'));
		}
	}
	REQUIRE(upper != lower);

	const auto first = results_of(f.post(body_of(0, {{upper, "001234", t}})));
	REQUIRE(first.size() == 1);
	CHECK(first[0].id == upper);
	CHECK(first[0].status == "arrived");
	const auto entries = count_rows(f.file.path(), "select count(*) from attendance_entry");

	f.clock += 15min;
	const auto again = results_of(f.post(body_of(0, {{lower, "001234", t}})));
	REQUIRE(again.size() == 1);
	CHECK(again[0].id == lower);
	CHECK(again[0].status == "duplicate");
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == entries);
}

TEST_CASE("refusals: each reason, stored once and listed newest first")
{
	fixture    f{"ntr-test-terminal-refusals"};
	const auto path  = f.file.path();
	const auto reply = f.post(R"({"roster_after": 0, "entries": [)"
	                          R"({"id": ")" +
	                          uuid(1) + R"(", "number": "005555", "at": ")" + iso(f.clock - 1h) +
	                          R"("},)"
	                          R"({"id": ")" +
	                          uuid(2) +
	                          R"(", "number": "001234", "at": "1970-01-01T00:00:07Z"},)"
	                          R"({"id": ")" +
	                          uuid(3) + R"(", "number": "001234", "at": ")" + iso(f.clock + 1h) +
	                          R"("},)"
	                          R"({"number": "001234", "at": ")" +
	                          iso(f.clock - 1h) +
	                          R"("},)"
	                          R"({"id": ")" +
	                          uuid(5) + R"(", "number": "12a456", "at": ")" + iso(f.clock - 1h) +
	                          R"("},)"
	                          R"({"id": ")" +
	                          uuid(6) +
	                          R"(", "number": "001234", "at": "yesterday"},)"
	                          R"("not an object",)"
	                          R"({"id": ")" +
	                          uuid(8) + R"(", "number": "001234", "at": ")" + iso(f.clock + 5min) + R"("}]})");
	REQUIRE(reply.status == 200);
	const auto results = results_of(reply);
	REQUIRE(results.size() == 8);
	CHECK(results[0].reason == "unknown_number");
	CHECK(results[1].reason == "before_terminal_registered");
	CHECK(results[2].reason == "in_future");
	CHECK(results[3].reason == "malformed");
	CHECK(results[3].id.empty());
	CHECK(results[4].reason == "malformed");
	CHECK(results[5].reason == "malformed");
	CHECK(results[6].reason == "malformed");
	for(std::size_t i = 0; i < 7; ++i)
	{
		INFO(i);
		CHECK(results[i].status == "refused");
		CHECK(results[i].name.empty());
	}
	// Exactly five minutes ahead is still accepted.
	CHECK(results[7].status == "arrived");


	CHECK(count_rows(path, "select count(*) from attendance_refused") == 7);
	CHECK(count_rows(path, "select count(*) from attendance_entry") == 1);
	CHECK(f.store.refused_count() == 7);

	const auto listed = f.store.refused_entries(100);
	REQUIRE(listed.size() == 7);
	// Newest first; one request shares a received time, so by id.
	CHECK(listed.front().reason == attendance::refusal_reason::malformed);
	CHECK(listed.back().reason == attendance::refusal_reason::unknown_number);
	CHECK(listed.back().number == "005555");
	CHECK(listed.back().occurred_at == f.clock - 1h);
	CHECK(listed.back().terminal_id == f.terminal.id);
	CHECK(listed.back().received_at == f.clock);
	// The 1970 entry keeps its time, so an admin sees the clock was wrong.
	CHECK(listed[listed.size() - 2].occurred_at == sys_seconds{7s});
	// A time that could not be read is listed without one.
	CHECK_FALSE(listed[1].occurred_at.has_value());
	CHECK(f.store.refused_entries(2).size() == 2);

	// The reply was lost and the refused entries come again: the same
	// answers, and nothing stored twice — except the one with no id, which
	// cannot be told from a new one.
	f.clock += 1min;
	const auto again =
	  results_of(f.post(R"({"entries": [)"
	                    R"({"id": ")" +
	                    uuid(1) + R"(", "number": "005555", "at": ")" + iso(f.clock - 1h) +
	                    R"("},)"
	                    R"({"id": ")" +
	                    uuid(2) +
	                    R"(", "number": "001234", "at": "1970-01-01T00:00:07Z"},)"
	                    R"({"id": ")" +
	                    uuid(5) + R"(", "number": "12a456", "at": ")" + iso(f.clock - 1h) + R"("}]})"));
	REQUIRE(again.size() == 3);
	CHECK(again[0].reason == "unknown_number");
	CHECK(again[1].reason == "before_terminal_registered");
	CHECK(again[2].reason == "malformed");
	CHECK(count_rows(path, "select count(*) from attendance_refused") == 7);

	// An id that is a string but not a UUID is malformed too, echoed back.
	const auto not_uuid = results_of(
	  f.post(R"({"entries": [{"id": "entry-1", "number": "001234", "at": ")" + iso(f.clock - 2h) + R"("}]})"));
	REQUIRE(not_uuid.size() == 1);
	CHECK(not_uuid[0].id == "entry-1");
	CHECK(not_uuid[0].reason == "malformed");
}

TEST_CASE("an entry whose number is not exactly six digits is malformed, beside an accepted six-digit one")
{
	fixture    f{"ntr-test-terminal-six-digits"};
	const auto t       = f.clock - 1h;
	const auto results = results_of(
	  f.post(body_of(0, {{uuid(1), "00123", t}, {uuid(2), "0012345", t + 1min}, {uuid(3), "001234", t + 2min}})));
	REQUIRE(results.size() == 3);
	CHECK(results[0].status == "refused");
	CHECK(results[0].reason == "malformed");
	CHECK(results[1].status == "refused");
	CHECK(results[1].reason == "malformed");
	CHECK(results[2].status == "arrived");
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == 1);
}

TEST_CASE("an hour-fast clock is refused as in_future and a reset one as before_terminal_registered")
{
	fixture f{"ntr-test-terminal-clocks"};
	// The second the terminal was registered is fine; the one before is not.
	const auto edge =
	  results_of(f.post(body_of(0, {{uuid(1), "001234", f.registered}, {uuid(2), "000088", f.registered - 1s}})));
	REQUIRE(edge.size() == 2);
	CHECK(edge[0].status == "arrived");
	CHECK(edge[1].reason == "before_terminal_registered");

	const auto fast = results_of(f.post(body_of(0, {{uuid(3), "000088", f.clock + 5min + 1s}})));
	REQUIRE(fast.size() == 1);
	CHECK(fast[0].reason == "in_future");
}

TEST_CASE("501 entries is a 400; 500 is accepted")
{
	fixture f{"ntr-test-terminal-limit"};
	// A long outage's worth: presses five minutes apart from registration
	// on, every one counting, none in the future.
	std::vector<entry> batch;
	for(int i = 0; i < 501; ++i)
	{
		batch.push_back(entry{uuid(i), "001234", f.registered + std::chrono::minutes{5 * i}});
	}

	const auto too_many = f.post(body_of(0, batch));
	CHECK(too_many.status == 400);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == 0);

	batch.pop_back();
	const auto fits = f.post(body_of(0, batch));
	CHECK(fits.status == 200);
	CHECK(results_of(fits).size() == 500);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == 500);
}

TEST_CASE("an entry for a number reassigned since it was typed credits the earlier holder")
{
	fixture f{"ntr-test-terminal-reassigned"};
	// Friday evening Sam types 001234 twice; the terminal is offline.
	const auto friday = f.clock - 48h;
	// Saturday a coach moves 001234 from Sam to Ria.
	f.clock -= 24h;
	f.store.remove_number(f.sam);
	f.store.remove_number(f.ria);
	REQUIRE_FALSE(f.store.assign_number(f.ria, "001234").has_value());
	// Monday the queue drains, alongside one of Ria's own presses.
	f.clock += 24h;
	const auto results = results_of(f.post(body_of(
	  0, {{uuid(1), "001234", friday}, {uuid(2), "001234", friday + 2h}, {uuid(3), "001234", f.clock - 1h}})));
	REQUIRE(results.size() == 3);
	CHECK(results[0].status == "arrived");
	CHECK(results[0].name == "Sam Student");
	CHECK(results[1].status == "left");
	CHECK(results[1].name == "Sam Student");
	CHECK(results[2].status == "arrived");
	CHECK(results[2].name == "Ria");

	const auto path = f.file.path();
	CHECK(count_rows(path, "select count(*) from attendance_entry where user_id = " + std::to_string(f.sam)) == 2);
	CHECK(count_rows(path, "select count(*) from attendance_entry where user_id = " + std::to_string(f.ria)) == 1);
}

TEST_CASE("record refuses an unknown terminal and an empty client id rather than recording")
{
	fixture f{"ntr-test-terminal-record-args"};
	CHECK_THROWS_AS(f.store.record(f.terminal.id + 7, uuid(1), "001234", f.clock, f.clock, chicago()),
	                std::invalid_argument);
	CHECK_THROWS_AS(f.store.record(f.terminal.id, "", "001234", f.clock, f.clock, chicago()), std::invalid_argument);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == 0);

	// record() checks the number's shape itself, not only the endpoint.
	const auto letters = f.store.record(f.terminal.id, uuid(1), "12a456", f.clock - 1h, f.clock, chicago());
	CHECK(letters.status == attendance::entry_status::refused);
	CHECK(letters.reason == attendance::refusal_reason::malformed);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == 0);
}

TEST_CASE("a terminal's key is 43 base64url characters, stored only as its SHA-256, and ids start at 1")
{
	temp_db_file              file{"ntr-test-terminal-register"};
	attendance::attendance_db store{file.path()};

	const auto first = store.register_terminal("  Front door  ");
	CHECK(first.id == 1);
	CHECK(first.plaintext_key.size() == 43);
	CHECK(first.plaintext_key.find_first_not_of(
	        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") == std::string::npos);
	const auto second = store.register_terminal("Shop");
	CHECK(second.id == 2);
	CHECK(second.plaintext_key != first.plaintext_key);

	// The plaintext is nowhere in the file; a 64-hex digest is.
	CHECK(count_rows(file.path(), "select count(*) from attendance_terminal where key_hash = '" +
	                                first.plaintext_key + "'") == 0);
	CHECK(count_rows(file.path(), "select count(*) from attendance_terminal where length(key_hash) = 64") == 2);
	CHECK(store.terminals().front().name == "Front door");

	CHECK(store.terminal_for_key(first.plaintext_key)->id == first.id);
	CHECK(store.terminal_for_key(second.plaintext_key)->id == second.id);
	CHECK_FALSE(store.terminal_for_key("").has_value());
	CHECK_FALSE(store.terminal_for_key(first.plaintext_key + "x").has_value());

	CHECK_THROWS_AS(store.register_terminal("   "), std::invalid_argument);

	// No terminal can be 0, where corrections are filed: the id is SQLite's
	// AUTOINCREMENT, which starts at 1 and never reuses an id, even after a
	// row is deleted.
	CHECK(count_rows(file.path(), "select count(*) from sqlite_master where name = 'attendance_terminal' and "
	                              "sql like '%autoincrement%'") == 1);
	execute(file.path(), "delete from attendance_terminal");
	CHECK(store.register_terminal("After a delete").id == 3);
}

TEST_CASE("a fresh attendance database matches resends on the client id alone, across terminals")
{
	temp_db_file file{"ntr-test-terminal-resend-indexes"};
	{
		attendance::attendance_db store{file.path()};
		CHECK(store.schema_version() == attendance::attendance_schema_version);
	}
	CHECK(count_rows(file.path(), "select count(*) from pragma_table_info('attendance_refused') where name = "
	                              "'client_entry_id'") == 1);
	for(const auto* index: {"idx_attendance_entry_client_id", "idx_attendance_refused_client_id"})
	{
		INFO(index);
		CHECK(count_rows(file.path(),
		                 std::string{"select count(*) from sqlite_master where name = '"} + index + "'") == 1);
	}
	// On the id alone: no terminal_id in either index.
	for(const auto* index: {"idx_attendance_entry_client_id", "idx_attendance_refused_client_id"})
	{
		INFO(index);
		CHECK(count_rows(file.path(), std::string{"select count(*) from pragma_index_info('"} + index + "')") == 1);
		CHECK(count_rows(file.path(), std::string{"select count(*) from pragma_index_info('"} + index +
		                                "') where name = 'client_entry_id'") == 1);
	}
}

TEST_CASE("the same UUID resent under a second terminal is a duplicate, or its stored refusal, and writes nothing")
{
	fixture    f{"ntr-test-terminal-rotation"};
	const auto path = f.file.path();
	// The terminal's first key: one entry recorded, one refused.
	const std::vector<entry> batch{{uuid(1), "001234", f.clock - 2h}, {uuid(2), "005555", f.clock - 2h}};
	const auto               first = results_of(f.post(body_of(0, batch)));
	REQUIRE(first.size() == 2);
	CHECK(first[0].status == "arrived");
	CHECK(first[1].reason == "unknown_number");

	// The key is rotated: a new registration, the old one revoked. The reply
	// was lost, so the same batch comes again under the new key.
	const auto rotated = f.store.register_terminal("Front door, new key");
	REQUIRE(f.store.revoke_terminal(f.terminal.id));
	const auto again = results_of(f.post(body_of(0, batch), rotated.plaintext_key));
	REQUIRE(again.size() == 2);
	CHECK(again[0].status == "duplicate");
	CHECK(again[0].name == "Sam Student");
	CHECK(again[1].status == "refused");
	CHECK(again[1].reason == "unknown_number");
	CHECK(count_rows(path, "select count(*) from attendance_entry") == 1);
	CHECK(count_rows(path, "select count(*) from attendance_refused") == 1);
}

TEST_CASE("a GET and a request with no usable Authorization header are answered before any store is opened")
{
	const auto get = attendance::refuse_before_store(attendance::terminal_request{.method = "GET"});
	REQUIRE(get.has_value());
	CHECK(get->status == 405);
	CHECK(header(*get, "Allow") == "POST");

	for(const auto* authorization: {"", "Basic abc", "Bearer", "Bearer    ", "Bearerabc"})
	{
		INFO(authorization);
		const auto refused = attendance::refuse_before_store(
		  attendance::terminal_request{.method = "POST", .authorization = authorization});
		REQUIRE(refused.has_value());
		CHECK(refused->status == 401);
		CHECK(refused->body.empty());
	}

	// A key-shaped header needs the store to judge.
	CHECK_FALSE(
	  attendance::refuse_before_store(attendance::terminal_request{.method = "POST", .authorization = "Bearer abc"})
	    .has_value());
}

TEST_CASE("record refuses a client id that is not a UUID, so it can never match a correction's")
{
	fixture f{"ntr-test-terminal-record-id"};
	CHECK_THROWS_AS(f.store.record(f.terminal.id, "correction-1", "001234", f.clock - 1h, f.clock, chicago()),
	                std::invalid_argument);
	CHECK_THROWS_AS(f.store.record(f.terminal.id, "entry-1", "001234", f.clock - 1h, f.clock, chicago()),
	                std::invalid_argument);
	CHECK(count_rows(f.file.path(), "select count(*) from attendance_entry") == 0);
}

TEST_CASE("bearer_key, parse_utc_time and valid_entry_id")
{
	CHECK(attendance::bearer_key("Bearer abc") == "abc");
	CHECK(attendance::bearer_key("bearer   abc  ") == "abc");
	CHECK_FALSE(attendance::bearer_key("Bearer").has_value());
	CHECK_FALSE(attendance::bearer_key("Bearer   ").has_value());
	CHECK_FALSE(attendance::bearer_key("Basic abc").has_value());
	CHECK_FALSE(attendance::bearer_key("Bearerabc").has_value());
	CHECK_FALSE(attendance::bearer_key("").has_value());

	const auto expected = std::chrono::sys_days{std::chrono::year{2026} / 11 / 21} + 22h + 14min + 3s;
	CHECK(attendance::parse_utc_time("2026-11-21T22:14:03Z") == expected);
	CHECK(attendance::parse_utc_time("2026-11-21T22:14:03.250Z") == expected);
	for(const auto* bad:
	    {"2026-11-21T22:14:03", "2026-11-21T22:14:03+00:00", "2026-11-21 22:14:03Z", "2026-02-30T10:00:00Z",
	     "2026-11-21T24:00:00Z", "2026-11-21T22:60:00Z", "2026-11-21T22:14:3Z", "2026-11-21T22:14:03.Z",
	     "2026-11-21T22:14:03.2xZ", "2026-11-21T22:14:03.25X", "yesterday", ""})
	{
		INFO(bad);
		CHECK_FALSE(attendance::parse_utc_time(bad).has_value());
	}

	CHECK(attendance::valid_entry_id("3f2b8c4e-1d7a-4b5e-9c3f-000000000001"));
	CHECK_FALSE(attendance::valid_entry_id("correction-1"));
	CHECK(attendance::valid_entry_id("3F2B8C4E-1D7A-4B5E-9C3F-00000000000A"));
	CHECK_FALSE(attendance::valid_entry_id("3f2b8c4e1d7a4b5e9c3f000000000001"));
	CHECK_FALSE(attendance::valid_entry_id("3f2b8c4e-1d7a-4b5e-9c3f-00000000000g"));
	CHECK_FALSE(attendance::valid_entry_id("3f2b8c4e-1d7a-4b5e-9c3f-0000000000011"));
	CHECK_FALSE(attendance::valid_entry_id(""));
}

TEST_CASE("the protocol document's Friday-to-Monday outage answers as the document says")
{
	// docs/attendance-terminal-protocol.md §13, entry for entry: the request
	// body is the document's, character for character in its fields.
	temp_db_file              file{"ntr-test-terminal-worked-example"};
	auth::user_db             users{file.path()};
	attendance::attendance_db store{file.path(), attendance::people_from(users)};
	using std::chrono::sys_days;
	using std::chrono::year;
	sys_seconds clock = sys_days{year{2026} / 11 / 1} + 12h;
	attendance::attendance_db::install_hooks(users, [&clock] { return clock; });
	store.set_clock([&clock] { return clock; });

	const auto sam = users.create_user("sam", "Sam", auth::role::student, auth::actor::system())->user_id;
	const auto ria = users.create_user("ria", "Ria", auth::role::student, auth::actor::system())->user_id;
	const auto max = users.create_user("max", "Max", auth::role::student, auth::actor::system())->user_id;
	REQUIRE_FALSE(store.assign_number(sam, "001234").has_value());
	REQUIRE_FALSE(store.assign_number(ria, "008800").has_value());
	const auto terminal = store.register_terminal("Front door");
	const auto post     = [&](const std::string& body) {
    return attendance::answer_terminal(
      attendance::terminal_request{
		        .method = "POST", .authorization = "Bearer " + terminal.plaintext_key, .body = body},
      store, clock, chicago());
	};

	// Friday 15:45 Chicago: Sam arrives, answered before the outage.
	clock = sys_days{year{2026} / 11 / 20} + 21h + 45min;
	REQUIRE(
	  results_of(
	    post(
	      R"({"entries": [{"id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a00", "number": "001234", "at": "2026-11-20T21:45:00Z"}]})"))
	    .front()
	    .status == "arrived");
	// Friday 17:29:50 Chicago: Sam leaves. The site records it; the reply is
	// lost as the connection drops.
	clock = sys_days{year{2026} / 11 / 20} + 23h + 29min + 50s;
	REQUIRE(
	  results_of(
	    post(
	      R"({"entries": [{"id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a01", "number": "001234", "at": "2026-11-20T23:29:50Z"}]})"))
	    .front()
	    .status == "left");
	const auto      friday_reply   = parse(post(R"({"entries": []})"));
	const long long friday_through = static_cast<const Wt::Json::Object&>(friday_reply.get("roster")).get("through");

	// Saturday 14:00 Chicago: 008800 moves from Ria to Max.
	clock = sys_days{year{2026} / 11 / 21} + 20h;
	store.remove_number(ria);
	REQUIRE_FALSE(store.assign_number(max, "008800").has_value());

	// Monday 07:50 Chicago: the queue drains.
	clock = sys_days{year{2026} / 11 / 23} + 13h + 50min;

	const std::string monday = std::format(R"({{ "roster_after": {},
  "entries": [
    {{ "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a01", "number": "001234", "at": "2026-11-20T23:29:50Z" }},
    {{ "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a02", "number": "008800", "at": "2026-11-21T00:15:00Z" }},
    {{ "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a03", "number": "001234", "at": "2026-11-21T15:00:00Z" }},
    {{ "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a04", "number": "005555", "at": "2026-11-21T15:01:00Z" }},
    {{ "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a05", "number": "001234", "at": "2026-11-21T18:00:00Z" }},
    {{ "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a06", "number": "001234", "at": "2026-11-21T18:00:20Z" }}
  ] }})",
	                                       friday_through);

	for(const int attempt: {1, 2})
	{
		// The second attempt is "if Monday's reply had been lost too".
		INFO("attempt " << attempt);
		const auto reply = post(monday);
		REQUIRE(reply.status == 200);
		const auto results = results_of(reply);
		REQUIRE(results.size() == 6);
		CHECK(results[0].status == "duplicate");
		CHECK(results[0].name == "Sam");
		CHECK(results[1].status == (attempt == 1 ? "arrived" : "duplicate"));
		CHECK(results[1].name == "Ria");
		CHECK(results[2].status == (attempt == 1 ? "arrived" : "duplicate"));
		CHECK(results[3].status == "refused");
		CHECK(results[3].reason == "unknown_number");
		CHECK(results[4].status == (attempt == 1 ? "left" : "duplicate"));
		CHECK(results[5].status == "duplicate");
		CHECK(results[5].name == "Sam");

		const auto              body    = parse(reply);
		const Wt::Json::Object& roster  = body.get("roster");
		const Wt::Json::Array&  changes = roster.get("changes");
		CHECK_FALSE(static_cast<bool>(roster.get("full")));
		REQUIRE(changes.size() == 2);
		const Wt::Json::Object& removed = changes[0];
		const Wt::Json::Object& added   = changes[1];
		CHECK(static_cast<std::string>(removed.get("kind")) == "remove");
		CHECK(static_cast<std::string>(removed.get("number")) == "008800");
		CHECK(static_cast<std::string>(added.get("kind")) == "upsert");
		CHECK(static_cast<std::string>(added.get("number")) == "008800");
		CHECK(static_cast<std::string>(added.get("name")) == "Max");
		CHECK(static_cast<long long>(roster.get("through")) == static_cast<long long>(added.get("seq")));
	}
	CHECK(count_rows(file.path(), "select count(*) from attendance_refused") == 1);

	// Sam's Friday is 15:45 to 17:29:50; Ria's Friday is a forgotten sign-out.
	const auto friday       = std::chrono::year_month_day{year{2026}, std::chrono::November, std::chrono::day{20}};
	const auto [start, end] = attendance::day_bounds(friday, chicago());
	const auto sams         = attendance::derive_day(friday, store.entries_for(sam, start, end), clock, chicago());
	CHECK(sams.counted == 1h + 44min + 50s);
	const auto rias = attendance::derive_day(friday, store.entries_for(ria, start, end), clock, chicago());
	CHECK(rias.forgot_sign_out);
	CHECK(store.entries_for(max, start, end).empty());
}

TEST_CASE("the protocol document's double-press example: 0 s, 50 s and 100 s are arrived, duplicate, left")
{
	// docs/attendance-terminal-protocol.md §8: the 60 seconds run from the
	// previous press that COUNTED, so the 50 s press does not restart them.
	fixture    f{"ntr-test-terminal-double-press-doc"};
	const auto t       = f.clock - 1h;
	const auto results = results_of(
	  f.post(body_of(0, {{uuid(1), "001234", t}, {uuid(2), "001234", t + 50s}, {uuid(3), "001234", t + 100s}})));
	REQUIRE(results.size() == 3);
	CHECK(results[0].status == "arrived");
	CHECK(results[1].status == "duplicate");
	CHECK(results[2].status == "left");
}
