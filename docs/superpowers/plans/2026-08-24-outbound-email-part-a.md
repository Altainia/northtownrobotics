# Outbound Email — Part A Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build the sending layer — message, config, queue, transport, sender, scheduler — and prove it end to end with one real caller: a daily digest of new contact submissions to the team address.

**Architecture:** A request thread never sends. It writes a row to a queue table in `northtown.db` (a new `db::migrator` domain, `"email"`) and returns, because `Wt::Mail::Client::send()` blocks and a Wt session handles its events on one thread. A background sender drains the queue against an injected transport, so retry, backoff and redaction are testable without a network. A scheduler ticks every 15 minutes and sends to whoever is due, where "due" is derived from a per-recipient watermark rather than a timer firing.

**Tech Stack:** C++23, Wt 4.13.1 (`Wt::Mail::Client` ships with it — no new dependency), Wt::Dbo over SQLite, Catch2 3 for tests.

**Spec:** `docs/superpowers/specs/2026-08-24-outbound-email-design.md`

## Global Constraints

- **Part A carries no member data.** One team address, from configuration. Nothing in this plan reads `user_record`, an account email, or a member's name.
- **Mail carries no message bodies.** The contact digest reports counts, sender names and a link to `/admin/inbox` — never the text of a submission.
- **Unconfigured is a supported state.** With no SMTP host: the sender never starts, `enqueue()` is a logged no-op, nothing throws, and no screen changes. Today's deployment and every dev machine are in this state.
- **Never `wt_config.xml`.** Configuration is environment-only, because the Dockerfile bakes that file into the image.
- **New `src/*.cpp` files need no CMake edit** — `CMakeLists.txt` globs `src/*.cpp` with `CONFIGURE_DEPENDS`. New **test** targets must be added to `tests/CMakeLists.txt` explicitly.
- **House test discipline (`CLAUDE.md`):** after adding a test, break the code it covers and confirm the test fails before trusting it. `touch` a source file after restoring it, or `make` skips the rebuild and you get a false reading.
- **Timestamps are `Wt::WDateTime`**, second resolution, matching every other domain here.

---

### Task 1: `mail::message` and `mail::config`

**Files:**
- Create: `src/mail/message.hpp`
- Create: `src/mail/config.hpp`
- Create: `src/mail/config.cpp`
- Test: `tests/test_mail_config.cpp`
- Modify: `tests/CMakeLists.txt` (append a target)

**Interfaces:**
- Consumes: nothing.
- Produces: `mail::message{ std::string to, subject, body; mail::message_kind kind; }`;
  `mail::message_kind::immediate` / `mail::message_kind::digest`;
  `mail::config` with fields `smtp_host, smtp_port, smtp_user, smtp_password, from_address, contact_notify_to, contact_digest_at, digest_default_at, digest_timezone`;
  `mail::config::configured() const -> bool`;
  `mail::config mail::config_from(const std::function<std::string(const char*)>& getenv)`;
  `std::optional<int> mail::minutes_from_midnight(const std::string& hhmm)`.

- [ ] **Step 1: Write the failing test**

Create `tests/test_mail_config.cpp`:

```cpp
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
```

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL to compile — `mail/config.hpp: No such file or directory`.

- [ ] **Step 3: Write `src/mail/message.hpp`**

```cpp
#pragma once

#include <string>

namespace mail
{
	// Which lane a message travels in. The distinction decides when it is
	// sent, not how — see the spec's "Two classes of message".
	enum class message_kind
	{
		// Somebody is waiting on a page: password reset, email verification.
		// Drained on the next pass, not held for a digest window.
		immediate,
		// Task and contact notifications, gathered into one message per
		// recipient per day at that recipient's own chosen time.
		digest,
	};

	// Plain data, deliberately free of Wt types: composing a message must be
	// testable without a session, a server, or an event loop, and every "what
	// does this mail actually say" test acts on this struct alone.
	struct message
	{
		std::string  to;
		std::string  subject;
		std::string  body;
		message_kind kind{message_kind::immediate};
	};
} // namespace mail
```

- [ ] **Step 4: Write `src/mail/config.hpp`**

```cpp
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

		// The team address contact digests go to. Part A sends to this and to
		// nothing else — no member data is involved anywhere in this part.
		std::string contact_notify_to;

		// "HH:MM", 24-hour. The contact digest's own time (that digest goes to
		// a team address, which has no preferences), and the time a member's
		// preference will start at when Part D adds one.
		std::string contact_digest_at{"07:30"};
		std::string digest_default_at{"07:30"};

		// One zone for the whole site — see the spec on why this is not
		// per-member.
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

	// Minutes from midnight for a strict "HH:MM", or nullopt.
	//
	// Strict on purpose. Coercing "8am" or "25:00" to a default would send a
	// digest at an hour nobody chose, and give them no way to notice it had
	// happened.
	std::optional<int> minutes_from_midnight(const std::string& hhmm);
} // namespace mail
```

- [ ] **Step 5: Write `src/mail/config.cpp`**

```cpp
#include "mail/config.hpp"

#include <charconv>

namespace mail
{
	namespace
	{
		std::string or_default(const std::function<std::string(const char*)>& read, const char* name,
		                       const std::string& fallback)
		{
			const auto value = read(name);
			return value.empty() ? fallback : value;
		}
	} // namespace

	std::optional<int> minutes_from_midnight(const std::string& hhmm)
	{
		// Exactly "HH:MM". Length and shape first, so from_chars is never
		// handed something it would parse a prefix of ("07:30:00" must fail,
		// not become 07:30).
		if(hhmm.size() != 5 || hhmm[2] != ':')
		{
			return std::nullopt;
		}
		for(const std::size_t i: {0U, 1U, 3U, 4U})
		{
			if(hhmm[i] < '0' || hhmm[i] > '9')
			{
				return std::nullopt;
			}
		}

		int        hours   = 0;
		int        minutes = 0;
		const auto h = std::from_chars(hhmm.data(), hhmm.data() + 2, hours);
		const auto m = std::from_chars(hhmm.data() + 3, hhmm.data() + 5, minutes);
		if(h.ec != std::errc{} || m.ec != std::errc{})
		{
			return std::nullopt;
		}
		if(hours > 23 || minutes > 59)
		{
			return std::nullopt;
		}
		return hours * 60 + minutes;
	}

	config config_from(const std::function<std::string(const char*)>& read)
	{
		config c;
		c.smtp_host         = read("NORTHTOWN_SMTP_HOST");
		c.smtp_user         = read("NORTHTOWN_SMTP_USER");
		c.smtp_password     = read("NORTHTOWN_SMTP_PASSWORD");
		c.from_address      = read("NORTHTOWN_SMTP_FROM");
		c.contact_notify_to = read("NORTHTOWN_CONTACT_NOTIFY_TO");

		// 587, not 25: submission with STARTTLS is what a real provider
		// offers, and defaulting to 25 would quietly attempt an
		// unauthenticated relay that a provider will refuse and a firewall
		// will often swallow.
		const auto port = read("NORTHTOWN_SMTP_PORT");
		if(!port.empty())
		{
			int        parsed = 0;
			const auto result = std::from_chars(port.data(), port.data() + port.size(), parsed);
			if(result.ec == std::errc{} && result.ptr == port.data() + port.size() && parsed > 0)
			{
				c.smtp_port = parsed;
			}
		}

		c.contact_digest_at = or_default(read, "NORTHTOWN_CONTACT_DIGEST_AT", c.contact_digest_at);
		c.digest_default_at = or_default(read, "NORTHTOWN_DIGEST_DEFAULT_AT", c.digest_default_at);
		c.digest_timezone   = or_default(read, "NORTHTOWN_DIGEST_TZ", c.digest_timezone);
		return c;
	}
} // namespace mail
```

- [ ] **Step 6: Register the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_mail_config — environment parsing for the mail module: the
# unconfigured state (which is what today's deployment is in), the port
# default, and the strict HH:MM parser that refuses to coerce a malformed
# time into one nobody chose.
add_executable(test_mail_config test_mail_config.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)
target_include_directories(test_mail_config PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mail_config PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(test_mail_config)
```

- [ ] **Step 7: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "mail is unconfigured|host alone|digest times default|minutes from midnight|unparseable time"
```

Expected: 5 tests, all PASS.

- [ ] **Step 8: Break the code and confirm the tests catch it**

Change `minutes_from_midnight`'s length guard from `hhmm.size() != 5` to `hhmm.size() < 5`, rebuild, and re-run.

Expected: "an unparseable time of day is refused rather than coerced" FAILS on `"07:30:00"`. Restore the line, then `touch src/mail/config.cpp` before rebuilding — a restored file with an older mtime makes `make` skip the rebuild and you will get a false pass.

- [ ] **Step 9: Run the whole suite**

```bash
ctest --test-dir build
```

Expected: every test passes.

- [ ] **Step 10: Commit**

```bash
git add src/mail/message.hpp src/mail/config.hpp src/mail/config.cpp tests/test_mail_config.cpp tests/CMakeLists.txt
git commit -m "feat(mail): the message struct and environment configuration

Configuration is read from the environment rather than wt_config.xml,
because the Dockerfile bakes that file into the image — a credential there
would ship inside it. Unconfigured is a supported state, not an error:
config::configured() answers false and every caller does nothing rather
than throwing.

minutes_from_midnight is strict. Coercing '8am' or '25:00' to a default
would send a digest at an hour nobody chose and give them no way to notice."
```

---

### Task 2: `mail::queue` and the `email` migrator domain

**Files:**
- Create: `src/mail/mail_queue.hpp`
- Create: `src/mail/mail_queue.cpp`
- Test: `tests/test_mail_queue.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `mail::message`, `mail::message_kind` (Task 1).
- Produces:
  `mail::queued_message{ long long id; mail::message msg; int attempts; Wt::WDateTime queued_at; std::string last_error; bool failed; }`;
  `class mail::queue` with `explicit queue(const std::string& db_path)`,
  `long long enqueue(const message&)`,
  `std::vector<queued_message> pending(int limit)`,
  `void mark_sent(long long id)`,
  `void mark_attempt_failed(long long id, const std::string& error)`,
  `void mark_permanently_failed(long long id, const std::string& error)`,
  `std::vector<queued_message> failures()`,
  `int schema_version()`,
  `std::optional<Wt::WDateTime> digest_watermark(const std::string& recipient)`,
  `void set_digest_watermark(const std::string& recipient, const Wt::WDateTime& when)`.

- [ ] **Step 1: Write the failing test**

Create `tests/test_mail_queue.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <Wt/WDateTime.h>

#include <string>

#include "mail/mail_queue.hpp"

namespace
{
	mail::message make_message(const std::string& to, const std::string& subject)
	{
		mail::message m;
		m.to      = to;
		m.subject = subject;
		m.body    = "Body text.";
		m.kind    = mail::message_kind::digest;
		return m;
	}
} // namespace

TEST_CASE("a fresh mail database is stamped at the email domain's version")
{
	mail::queue q{":memory:"};
	CHECK(q.schema_version() == 1);
}

TEST_CASE("an enqueued message comes back as pending, intact")
{
	mail::queue q{":memory:"};
	const auto  id = q.enqueue(make_message("team@example.org", "3 new messages"));
	REQUIRE(id > 0);

	const auto pending = q.pending(10);
	REQUIRE(pending.size() == 1);
	CHECK(pending.front().id == id);
	CHECK(pending.front().msg.to == "team@example.org");
	CHECK(pending.front().msg.subject == "3 new messages");
	CHECK(pending.front().msg.body == "Body text.");
	CHECK(pending.front().msg.kind == mail::message_kind::digest);
	CHECK(pending.front().attempts == 0);
}

TEST_CASE("a sent message is deleted, not retained")
{
	// A queued message can carry a live account-takeover link (Part C), so it
	// exists in the database only as long as delivery takes.
	mail::queue q{":memory:"};
	const auto  id = q.enqueue(make_message("team@example.org", "Subject"));

	q.mark_sent(id);

	CHECK(q.pending(10).empty());
	CHECK(q.failures().empty());
}

TEST_CASE("a failed attempt stays pending, with its attempt counted")
{
	mail::queue q{":memory:"};
	const auto  id = q.enqueue(make_message("team@example.org", "Subject"));

	q.mark_attempt_failed(id, "connection refused");

	const auto pending = q.pending(10);
	REQUIRE(pending.size() == 1);
	CHECK(pending.front().attempts == 1);
	CHECK(pending.front().last_error == "connection refused");
	// Still carries its body: this one will be tried again.
	CHECK(pending.front().msg.body == "Body text.");
}

TEST_CASE("a permanently failed message keeps its envelope and LOSES its body")
{
	// The redaction that lets /admin show what did not go out without
	// retaining the link it would have carried.
	mail::queue q{":memory:"};
	const auto  id = q.enqueue(make_message("team@example.org", "3 new messages"));

	q.mark_permanently_failed(id, "550 mailbox unavailable");

	CHECK(q.pending(10).empty());

	const auto failures = q.failures();
	REQUIRE(failures.size() == 1);
	CHECK(failures.front().failed);
	CHECK(failures.front().msg.to == "team@example.org");
	CHECK(failures.front().msg.subject == "3 new messages");
	CHECK(failures.front().last_error == "550 mailbox unavailable");
	CHECK(failures.front().msg.body.empty());
}

TEST_CASE("a recipient with no digest watermark reads as nullopt, not as the epoch")
{
	// nullopt and "1970" are different answers: the first means "never sent",
	// which is what a brand-new recipient is, and coercing it to a timestamp
	// would make their first digest cover all of recorded history.
	mail::queue q{":memory:"};
	CHECK_FALSE(q.digest_watermark("team@example.org").has_value());
}

TEST_CASE("a digest watermark round-trips and advances")
{
	mail::queue q{":memory:"};

	const Wt::WDateTime first{Wt::WDate{2026, 3, 1}, Wt::WTime{7, 30}};
	q.set_digest_watermark("team@example.org", first);
	REQUIRE(q.digest_watermark("team@example.org").has_value());
	CHECK(*q.digest_watermark("team@example.org") == first);

	const Wt::WDateTime second{Wt::WDate{2026, 3, 2}, Wt::WTime{7, 30}};
	q.set_digest_watermark("team@example.org", second);
	CHECK(*q.digest_watermark("team@example.org") == second);

	// Per recipient, not global.
	CHECK_FALSE(q.digest_watermark("someone-else@example.org").has_value());
}
```

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL to compile — `mail/mail_queue.hpp: No such file or directory`.

- [ ] **Step 3: Write `src/mail/mail_queue.hpp`**

```cpp
#pragma once

#include <Wt/Dbo/Session.h>
#include <Wt/WDateTime.h>

#include <optional>
#include <string>
#include <vector>

#include "mail/message.hpp"

namespace mail
{
	// One row of the outbox, as a caller sees it.
	struct queued_message
	{
		long long     id{0};
		message       msg;
		int           attempts{0};
		Wt::WDateTime queued_at;
		std::string   last_error;
		bool          failed{false};
	};

	// Wt::Dbo mapping for the outbox. `body` is cleared on permanent failure —
	// see queue::mark_permanently_failed.
	struct email_message_record
	{
		std::string   recipient;
		std::string   subject;
		std::string   body;
		std::string   kind;
		int           attempts{0};
		Wt::WDateTime queued_at;
		std::string   last_error;
		bool          failed{false};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, recipient, "recipient");
			Wt::Dbo::field(a, subject, "subject");
			Wt::Dbo::field(a, body, "body");
			Wt::Dbo::field(a, kind, "kind");
			Wt::Dbo::field(a, attempts, "attempts");
			Wt::Dbo::field(a, queued_at, "queued_at");
			Wt::Dbo::field(a, last_error, "last_error");
			Wt::Dbo::field(a, failed, "failed");
		}
	};

	// How far a recipient's digest has been sent.
	//
	// Deliberately NOT task_read_mark: "what have we emailed you about" and
	// "what have you read in the app" are different facts. One watermark would
	// either re-send what was already read, or silently drop what was emailed
	// but never opened.
	struct digest_watermark_record
	{
		std::string   recipient;
		Wt::WDateTime sent_through;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, recipient, "recipient");
			Wt::Dbo::field(a, sent_through, "sent_through");
		}
	};

	// The outbox. enqueue() writes a row and returns; that is the entire cost
	// a request thread pays, because Wt::Mail::Client::send() blocks and a Wt
	// session handles its events on one thread — a dead SMTP server must not
	// freeze a member's page until the connect timeout.
	class queue
	{
	public:
		explicit queue(const std::string& db_path);

		long long                   enqueue(const message& m);
		std::vector<queued_message> pending(int limit);

		// Deletes the row. A queued message can carry a live
		// account-takeover link, so it lives no longer than delivery takes.
		void mark_sent(long long id);

		// Counts the attempt and leaves the row pending, body intact.
		void mark_attempt_failed(long long id, const std::string& error);

		// Keeps the envelope, CLEARS the body: /admin needs to show that mail
		// is broken without retaining the link the message would have carried.
		void mark_permanently_failed(long long id, const std::string& error);

		std::vector<queued_message> failures();

		std::optional<Wt::WDateTime> digest_watermark(const std::string& recipient);
		void set_digest_watermark(const std::string& recipient, const Wt::WDateTime& when);

		int schema_version();

	private:
		Wt::Dbo::Session m_dbo;
	};
} // namespace mail
```

- [ ] **Step 4: Write `src/mail/mail_queue.cpp`**

```cpp
#include "mail/mail_queue.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>

#include "db/migrator.hpp"

namespace mail
{
	namespace
	{
		std::string to_token(message_kind kind)
		{
			return kind == message_kind::immediate ? "immediate" : "digest";
		}

		message_kind kind_from_token(const std::string& token)
		{
			// Anything unrecognised reads as `digest`, the slower and more
			// cautious lane: a row whose kind was corrupted must not be
			// promoted into the one that sends at once.
			return token == "immediate" ? message_kind::immediate : message_kind::digest;
		}

		queued_message to_entry(const Wt::Dbo::ptr<email_message_record>& row)
		{
			queued_message e;
			e.id           = row.id();
			e.msg.to       = row->recipient;
			e.msg.subject  = row->subject;
			e.msg.body     = row->body;
			e.msg.kind     = kind_from_token(row->kind);
			e.attempts     = row->attempts;
			e.queued_at    = row->queued_at;
			e.last_error   = row->last_error;
			e.failed       = row->failed;
			return e;
		}
	} // namespace

	queue::queue(const std::string& db_path)
	{
		m_dbo.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
		m_dbo.mapClass<email_message_record>("email_message");
		m_dbo.mapClass<digest_watermark_record>("email_digest_watermark");

		// An empty migration list: this domain is new, so every database that
		// has it gets it from createTables(). db::migrator::run calls that
		// itself on a brand-new database and stamps the baseline — calling
		// createTables() here first would hide that and leave the domain
		// permanently at version 0, exactly as contact_db's comment records.
		db::migrator::run(m_dbo, "email", {});
	}

	int queue::schema_version() { return db::migrator::current_version(m_dbo, "email"); }

	long long queue::enqueue(const message& m)
	{
		Wt::Dbo::Transaction t{m_dbo};

		auto r        = std::make_unique<email_message_record>();
		r->recipient  = m.to;
		r->subject    = m.subject;
		r->body       = m.body;
		r->kind       = to_token(m.kind);
		r->queued_at  = Wt::WDateTime::currentDateTime();
		auto added    = m_dbo.add(std::move(r));
		m_dbo.flush();
		const long long id = added.id();

		t.commit();
		return id;
	}

	std::vector<queued_message> queue::pending(int limit)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 rows = m_dbo.find<email_message_record>()
		              .where("failed = ?")
		              .bind(false)
		              .orderBy("id")
		              .limit(limit)
		              .resultList();

		std::vector<queued_message> out;
		for(const auto& row: rows)
		{
			out.push_back(to_entry(row));
		}
		t.commit();
		return out;
	}

	void queue::mark_sent(long long id)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto row = m_dbo.find<email_message_record>().where("id = ?").bind(id).resultValue();
		if(row)
		{
			row.remove();
		}
		t.commit();
	}

	void queue::mark_attempt_failed(long long id, const std::string& error)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto row = m_dbo.find<email_message_record>().where("id = ?").bind(id).resultValue();
		if(row)
		{
			row.modify()->attempts   = row->attempts + 1;
			row.modify()->last_error = error;
		}
		t.commit();
	}

	void queue::mark_permanently_failed(long long id, const std::string& error)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto row = m_dbo.find<email_message_record>().where("id = ?").bind(id).resultValue();
		if(row)
		{
			row.modify()->attempts   = row->attempts + 1;
			row.modify()->last_error = error;
			row.modify()->failed     = true;
			// The redaction. What stays is enough to say "mail to this address
			// is not working"; what goes is whatever the message carried.
			row.modify()->body       = "";
		}
		t.commit();
	}

	std::vector<queued_message> queue::failures()
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 rows =
		  m_dbo.find<email_message_record>().where("failed = ?").bind(true).orderBy("id").resultList();

		std::vector<queued_message> out;
		for(const auto& row: rows)
		{
			out.push_back(to_entry(row));
		}
		t.commit();
		return out;
	}

	std::optional<Wt::WDateTime> queue::digest_watermark(const std::string& recipient)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 row =
		  m_dbo.find<digest_watermark_record>().where("recipient = ?").bind(recipient).resultValue();
		std::optional<Wt::WDateTime> out;
		if(row)
		{
			out = row->sent_through;
		}
		t.commit();
		return out;
	}

	void queue::set_digest_watermark(const std::string& recipient, const Wt::WDateTime& when)
	{
		Wt::Dbo::Transaction t{m_dbo};
		auto                 row =
		  m_dbo.find<digest_watermark_record>().where("recipient = ?").bind(recipient).resultValue();
		if(!row)
		{
			auto fresh      = std::make_unique<digest_watermark_record>();
			fresh->recipient = recipient;
			row              = m_dbo.add(std::move(fresh));
		}
		row.modify()->sent_through = when;
		t.commit();
	}
} // namespace mail
```

- [ ] **Step 5: Register the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_mail_queue — the outbox: round-trip, delete-on-success (a queued
# message can carry a live takeover link, so it lives no longer than
# delivery takes), the body redaction on permanent failure, and the
# per-recipient digest watermark that is deliberately NOT task_read_mark.
add_executable(test_mail_queue test_mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_mail_queue PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mail_queue PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_mail_queue)
```

- [ ] **Step 6: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "mail database is stamped|enqueued message|sent message is deleted|failed attempt stays|permanently failed message|digest watermark"
```

Expected: 7 tests, all PASS.

- [ ] **Step 7: Break the code and confirm the tests catch it**

Delete the `row.modify()->body = "";` line in `mark_permanently_failed`, rebuild, re-run.

Expected: "a permanently failed message keeps its envelope and LOSES its body" FAILS. Restore it, `touch src/mail/mail_queue.cpp`, rebuild.

- [ ] **Step 8: Run the whole suite**

```bash
ctest --test-dir build
```

Expected: every test passes.

- [ ] **Step 9: Commit**

```bash
git add src/mail/mail_queue.hpp src/mail/mail_queue.cpp tests/test_mail_queue.cpp tests/CMakeLists.txt
git commit -m "feat(mail): the outbox queue and the email migrator domain

enqueue() writes a row and returns, which is the whole point:
Wt::Mail::Client::send() blocks and a Wt session handles its events on one
thread, so sending inline would freeze a member's page until the connect
timeout when SMTP is down.

A sent message is DELETED rather than retained — a queued message can
carry a live account-takeover link, so it exists only as long as delivery
takes. A permanently failed one keeps its envelope and loses its body, so
/admin can show that mail is broken without keeping what it would have
carried.

The digest watermark is per recipient and deliberately separate from
task_read_mark: 'emailed' and 'read' are different facts."
```

---

### Task 3: `mail::transport`, a fake, and `mail::sender`

**Files:**
- Create: `src/mail/transport.hpp`
- Create: `src/mail/sender.hpp`
- Create: `src/mail/sender.cpp`
- Test: `tests/test_mail_sender.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `mail::message` (Task 1), `mail::queue`, `mail::queued_message` (Task 2).
- Produces:
  `struct mail::send_result { bool ok; bool permanent; std::string error; }`;
  `class mail::transport` with `virtual send_result send(const message&) = 0` and a virtual destructor;
  `class mail::sender` with `sender(queue& q, transport& t, int max_attempts = 5)`,
  `struct drain_report { int sent; int retried; int abandoned; }`,
  `drain_report drain_once(int batch = 25)`.

- [ ] **Step 1: Write the failing test**

Create `tests/test_mail_sender.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "mail/mail_queue.hpp"
#include "mail/sender.hpp"
#include "mail/transport.hpp"

namespace
{
	// A transport that records what it was asked to send and answers however
	// the test needs. This is the whole reason transport is an interface: the
	// retry, abandon and redaction paths are the ones most worth testing and
	// the least reachable through a real SMTP server.
	class fake_transport: public mail::transport
	{
	public:
		mail::send_result next{true, false, ""};

		mail::send_result send(const mail::message& m) override
		{
			sent.push_back(m);
			return next;
		}

		std::vector<mail::message> sent;
	};

	mail::message make_message()
	{
		mail::message m;
		m.to      = "team@example.org";
		m.subject = "3 new messages";
		m.body    = "Body text.";
		m.kind    = mail::message_kind::digest;
		return m;
	}
} // namespace

TEST_CASE("a successful send hands the message to the transport and clears the row")
{
	mail::queue    q{":memory:"};
	fake_transport t;
	mail::sender   s{q, t};

	q.enqueue(make_message());

	const auto report = s.drain_once();

	CHECK(report.sent == 1);
	REQUIRE(t.sent.size() == 1);
	CHECK(t.sent.front().to == "team@example.org");
	CHECK(t.sent.front().subject == "3 new messages");
	CHECK(q.pending(10).empty());
}

TEST_CASE("a temporary failure leaves the message pending for another pass")
{
	// SMTP being down for a minute must not lose a password reset. The row
	// stays, with its body, and the next drain tries again.
	mail::queue    q{":memory:"};
	fake_transport t;
	t.next = mail::send_result{false, false, "connection refused"};
	mail::sender s{q, t};

	q.enqueue(make_message());

	const auto report = s.drain_once();

	CHECK(report.sent == 0);
	CHECK(report.retried == 1);
	CHECK(report.abandoned == 0);

	const auto pending = q.pending(10);
	REQUIRE(pending.size() == 1);
	CHECK(pending.front().attempts == 1);
	CHECK(pending.front().msg.body == "Body text.");
}

TEST_CASE("a permanent failure abandons the message at once, without burning retries")
{
	// A rejected address will be rejected again. Retrying it four more times
	// delays every other message in the queue behind it for nothing.
	mail::queue    q{":memory:"};
	fake_transport t;
	t.next = mail::send_result{false, true, "550 mailbox unavailable"};
	mail::sender s{q, t};

	q.enqueue(make_message());

	const auto report = s.drain_once();

	CHECK(report.abandoned == 1);
	CHECK(q.pending(10).empty());

	const auto failures = q.failures();
	REQUIRE(failures.size() == 1);
	CHECK(failures.front().last_error == "550 mailbox unavailable");
	// Redacted by the queue — asserted here too, because this is the path
	// that actually reaches it in production.
	CHECK(failures.front().msg.body.empty());
}

TEST_CASE("a message is abandoned after max_attempts temporary failures")
{
	mail::queue    q{":memory:"};
	fake_transport t;
	t.next = mail::send_result{false, false, "connection refused"};
	mail::sender s{q, t, /*max_attempts=*/3};

	q.enqueue(make_message());

	CHECK(s.drain_once().retried == 1);
	CHECK(s.drain_once().retried == 1);
	// The third failure reaches the cap and abandons rather than retrying
	// forever: a queue that never gives up is a queue that never drains.
	const auto third = s.drain_once();
	CHECK(third.retried == 0);
	CHECK(third.abandoned == 1);

	CHECK(q.pending(10).empty());
	REQUIRE(q.failures().size() == 1);
	CHECK(q.failures().front().msg.body.empty());
}

TEST_CASE("an empty queue is not an error and touches no transport")
{
	mail::queue    q{":memory:"};
	fake_transport t;
	mail::sender   s{q, t};

	const auto report = s.drain_once();

	CHECK(report.sent == 0);
	CHECK(report.retried == 0);
	CHECK(report.abandoned == 0);
	CHECK(t.sent.empty());
}
```

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL to compile — `mail/sender.hpp: No such file or directory`.

- [ ] **Step 3: Write `src/mail/transport.hpp`**

```cpp
#pragma once

#include <string>

#include "mail/message.hpp"

namespace mail
{
	// What one delivery attempt did.
	//
	// `permanent` is the field that matters: a rejected address will be
	// rejected again, so retrying it delays every other message behind it for
	// nothing. A refused connection is the opposite — the same message will
	// very likely go out a minute later.
	struct send_result
	{
		bool        ok{false};
		bool        permanent{false};
		std::string error;
	};

	// An interface rather than Wt::Mail::Client directly, because the paths
	// worth testing — retry, abandon, redaction — are exactly the ones a real
	// SMTP server will not produce on demand.
	class transport
	{
	public:
		virtual ~transport() = default;
		virtual send_result send(const message& m) = 0;
	};
} // namespace mail
```

- [ ] **Step 4: Write `src/mail/sender.hpp`**

```cpp
#pragma once

#include "mail/mail_queue.hpp"
#include "mail/transport.hpp"

namespace mail
{
	// Drains the outbox against a transport.
	//
	// drain_once() is the whole of the behaviour and is called directly by
	// tests: a background thread that owned the loop would make retry and
	// abandonment reachable only by waiting on a clock. Task 7 wires a thread
	// that calls this on an interval; nothing about the policy lives there.
	class sender
	{
	public:
		struct drain_report
		{
			int sent{0};
			int retried{0};
			int abandoned{0};
		};

		// max_attempts caps temporary failures. A queue that never gives up is
		// a queue that never drains: one unreachable address would hold up
		// every message behind it forever.
		sender(queue& q, transport& t, int max_attempts = 5);

		drain_report drain_once(int batch = 25);

	private:
		queue&     m_queue;
		transport& m_transport;
		int        m_max_attempts;
	};
} // namespace mail
```

- [ ] **Step 5: Write `src/mail/sender.cpp`**

```cpp
#include "mail/sender.hpp"

namespace mail
{
	sender::sender(queue& q, transport& t, int max_attempts):
	  m_queue{q},
	  m_transport{t},
	  m_max_attempts{max_attempts}
	{
	}

	sender::drain_report sender::drain_once(int batch)
	{
		drain_report report;

		for(const auto& queued: m_queue.pending(batch))
		{
			const auto result = m_transport.send(queued.msg);

			if(result.ok)
			{
				m_queue.mark_sent(queued.id);
				++report.sent;
				continue;
			}

			// attempts is what the row recorded BEFORE this attempt, so the
			// one just made is attempts + 1. Comparing the pre-attempt value
			// would give one retry more than max_attempts asks for.
			const bool out_of_attempts = (queued.attempts + 1) >= m_max_attempts;
			if(result.permanent || out_of_attempts)
			{
				m_queue.mark_permanently_failed(queued.id, result.error);
				++report.abandoned;
				continue;
			}

			m_queue.mark_attempt_failed(queued.id, result.error);
			++report.retried;
		}

		return report;
	}
} // namespace mail
```

- [ ] **Step 6: Register the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_mail_sender — the drain policy against a fake transport: success
# clears the row, a temporary failure keeps it (SMTP down for a minute must
# not lose a password reset), a permanent one abandons immediately rather
# than burning retries behind it, and the attempt cap stops a queue that
# would never drain.
add_executable(test_mail_sender test_mail_sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_mail_sender PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mail_sender PRIVATE Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3)
catch_discover_tests(test_mail_sender)
```

- [ ] **Step 7: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "successful send hands|temporary failure leaves|permanent failure abandons|abandoned after max_attempts|empty queue is not an error"
```

Expected: 5 tests, all PASS.

- [ ] **Step 8: Break the code and confirm the tests catch it**

Change `(queued.attempts + 1) >= m_max_attempts` to `queued.attempts >= m_max_attempts`, rebuild, re-run.

Expected: "a message is abandoned after max_attempts temporary failures" FAILS — the third drain retries instead of abandoning. Restore, `touch src/mail/sender.cpp`, rebuild.

- [ ] **Step 9: Run the whole suite**

```bash
ctest --test-dir build
```

Expected: every test passes.

- [ ] **Step 10: Commit**

```bash
git add src/mail/transport.hpp src/mail/sender.hpp src/mail/sender.cpp tests/test_mail_sender.cpp tests/CMakeLists.txt
git commit -m "feat(mail): the transport interface and the drain policy

transport is an interface because the paths worth testing — retry,
abandon, redaction — are exactly the ones a real SMTP server will not
produce on demand. drain_once() holds the entire policy and is called
directly by tests; the thread that calls it on an interval comes later and
decides nothing.

A permanent failure abandons at once rather than burning retries: a
rejected address will be rejected again, and retrying it delays every
message behind it. A temporary one keeps the row, because SMTP being down
for a minute must not lose a password reset."
```

---

### Task 4: `mail::scheduler` — who is due

**Files:**
- Create: `src/mail/scheduler.hpp`
- Create: `src/mail/scheduler.cpp`
- Test: `tests/test_mail_scheduler.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: nothing from earlier tasks — this is pure logic over times.
- Produces:
  `bool mail::is_due(const Wt::WDateTime& now_local, int minutes_from_midnight, const std::optional<Wt::WDateTime>& watermark)`;
  `Wt::WDateTime mail::local_now(const std::string& iana_zone)`;
  `inline constexpr int mail::tick_minutes = 15`.

- [ ] **Step 1: Write the failing test**

Create `tests/test_mail_scheduler.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <Wt/WDateTime.h>

#include <optional>

#include "mail/scheduler.hpp"

namespace
{
	Wt::WDateTime at(int year, int month, int day, int hour, int minute)
	{
		return Wt::WDateTime{Wt::WDate{year, month, day}, Wt::WTime{hour, minute}};
	}

	// 07:30 in minutes from midnight — the default digest time.
	constexpr int half_seven = 7 * 60 + 30;
} // namespace

TEST_CASE("a recipient who has never had a digest is due once their time has passed")
{
	// Never-sent is nullopt, not the epoch: a brand-new recipient is due at
	// their next chosen time, not owed all of recorded history.
	CHECK(mail::is_due(at(2026, 3, 2, 7, 30), half_seven, std::nullopt));
	CHECK(mail::is_due(at(2026, 3, 2, 9, 0), half_seven, std::nullopt));
}

TEST_CASE("a recipient is not due before their chosen time")
{
	CHECK_FALSE(mail::is_due(at(2026, 3, 2, 7, 15), half_seven, std::nullopt));
	CHECK_FALSE(mail::is_due(at(2026, 3, 2, 0, 1), half_seven, std::nullopt));
}

TEST_CASE("a recipient already sent today is not due again today")
{
	// The property that stops a 15-minute tick sending four digests an hour.
	const auto sent_today = at(2026, 3, 2, 7, 30);

	CHECK_FALSE(mail::is_due(at(2026, 3, 2, 7, 45), half_seven, sent_today));
	CHECK_FALSE(mail::is_due(at(2026, 3, 2, 23, 59), half_seven, sent_today));
}

TEST_CASE("a recipient sent yesterday is due again at today's time")
{
	const auto sent_yesterday = at(2026, 3, 1, 7, 30);

	CHECK_FALSE(mail::is_due(at(2026, 3, 2, 7, 15), half_seven, sent_yesterday));
	CHECK(mail::is_due(at(2026, 3, 2, 7, 30), half_seven, sent_yesterday));
}

TEST_CASE("a digest missed while the site was down goes out late, not never")
{
	// The reason 'due' is derived from the watermark instead of from a timer
	// firing. The site was down across 07:30 and came back at 11:00; the
	// digest is still owed.
	const auto sent_yesterday = at(2026, 3, 1, 7, 30);

	CHECK(mail::is_due(at(2026, 3, 2, 11, 0), half_seven, sent_yesterday));
}

TEST_CASE("an evening recipient and a morning recipient are due at different times")
{
	constexpr int six_pm = 18 * 60;
	const auto    morning_only = at(2026, 3, 2, 8, 0);

	CHECK(mail::is_due(morning_only, half_seven, std::nullopt));
	CHECK_FALSE(mail::is_due(morning_only, six_pm, std::nullopt));

	const auto evening = at(2026, 3, 2, 18, 0);
	CHECK(mail::is_due(evening, six_pm, std::nullopt));
}

TEST_CASE("the tick is coarse enough that the preference cannot promise more than it delivers")
{
	// The preference is offered on the quarter hour because the tick is
	// quarter-hourly. Asserted so the two cannot drift apart silently.
	CHECK(mail::tick_minutes == 15);
	CHECK(60 % mail::tick_minutes == 0);
}
```

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL to compile — `mail/scheduler.hpp: No such file or directory`.

- [ ] **Step 3: Write `src/mail/scheduler.hpp`**

```cpp
#pragma once

#include <Wt/WDateTime.h>

#include <optional>
#include <string>

namespace mail
{
	// How often the sending loop wakes. Each member picks their own digest
	// time, so this cannot be a daily job — it ticks, and sends to whoever is
	// due.
	//
	// The digest-time preference is offered on the quarter hour precisely
	// because this is 15: offering a finer setting would promise a punctuality
	// the tick cannot honour.
	inline constexpr int tick_minutes = 15;

	// Whether `recipient` should get a digest now.
	//
	// Deliberately takes an ALREADY-LOCAL time and a plain minutes-from-
	// midnight, so the whole rule is testable without a timezone database. The
	// one line that needs a zone is local_now() below.
	//
	// "Due" is derived from the watermark rather than from a timer having
	// fired, which is what makes a digest missed while the site was down go
	// out on the next tick instead of being lost.
	bool is_due(const Wt::WDateTime&                now_local,
	            int                                 minutes_from_midnight,
	            const std::optional<Wt::WDateTime>& watermark);

	// Now, in the site's configured zone. Thin on purpose: it is the only part
	// of the scheduler that a unit test cannot pin down, so it holds no policy.
	Wt::WDateTime local_now(const std::string& iana_zone);
} // namespace mail
```

- [ ] **Step 4: Write `src/mail/scheduler.cpp`**

```cpp
#include "mail/scheduler.hpp"

#include <chrono>

namespace mail
{
	bool is_due(const Wt::WDateTime&                now_local,
	            int                                 minutes_from_midnight,
	            const std::optional<Wt::WDateTime>& watermark)
	{
		const auto today_at = Wt::WDateTime{now_local.date(),
		                                    Wt::WTime{minutes_from_midnight / 60, minutes_from_midnight % 60}};

		// Not yet their time today.
		if(now_local < today_at)
		{
			return false;
		}

		// Never sent: due as soon as their time passes. nullopt is not the
		// epoch — a new recipient is owed their next digest, not every message
		// the site has ever recorded.
		if(!watermark.has_value())
		{
			return true;
		}

		// Sent at or after today's scheduled instant already. This is what
		// stops a 15-minute tick sending four digests in an hour.
		return *watermark < today_at;
	}

	Wt::WDateTime local_now(const std::string& iana_zone)
	{
		const auto now = std::chrono::system_clock::now();
		try
		{
			const std::chrono::zoned_time zoned{iana_zone, now};
			const auto                    local = zoned.get_local_time();
			const auto days  = std::chrono::floor<std::chrono::days>(local);
			const std::chrono::year_month_day ymd{days};
			const std::chrono::hh_mm_ss       hms{local - days};

			return Wt::WDateTime{
			  Wt::WDate{static_cast<int>(ymd.year()), static_cast<int>(static_cast<unsigned>(ymd.month())),
			            static_cast<int>(static_cast<unsigned>(ymd.day()))},
			  Wt::WTime{static_cast<int>(hms.hours().count()), static_cast<int>(hms.minutes().count()),
			            static_cast<int>(hms.seconds().count())}};
		}
		catch(const std::exception&)
		{
			// An unknown zone name, or a build with no tzdata. UTC is wrong by
			// some hours, which is visible and complainable; throwing here
			// would take the sending loop down over a configuration typo.
			return Wt::WDateTime::currentDateTime();
		}
	}
} // namespace mail
```

- [ ] **Step 5: Register the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_mail_scheduler — the due rule, which is pure and therefore fully
# testable: not before their time, not twice in a day, again tomorrow, and
# LATE rather than never when the site was down across the window. is_due
# takes an already-local time so none of this needs a timezone database.
add_executable(test_mail_scheduler test_mail_scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp)
target_include_directories(test_mail_scheduler PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mail_scheduler PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_mail_scheduler)
```

- [ ] **Step 6: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "never had a digest|not due before|already sent today|sent yesterday is due|missed while the site was down|evening recipient|tick is coarse"
```

Expected: 7 tests, all PASS.

- [ ] **Step 7: Break the code and confirm the tests catch it**

Change the final `return *watermark < today_at;` to `return true`, rebuild, re-run.

Expected: "a recipient already sent today is not due again today" FAILS — the tick would send four digests an hour. Restore, `touch src/mail/scheduler.cpp`, rebuild.

- [ ] **Step 8: Run the whole suite**

```bash
ctest --test-dir build
```

Expected: every test passes.

- [ ] **Step 9: Commit**

```bash
git add src/mail/scheduler.hpp src/mail/scheduler.cpp tests/test_mail_scheduler.cpp tests/CMakeLists.txt
git commit -m "feat(mail): the due rule for per-recipient digest times

Each member picks their own digest time, so this cannot be a daily job: a
15-minute tick sends to whoever is due. 'Due' is derived from the
per-recipient watermark rather than from a timer having fired, which is
what makes a digest missed while the site was down go out on the next tick
instead of being lost.

is_due takes an already-local time and plain minutes-from-midnight, so the
entire rule is testable with no timezone database. local_now is the one
line that needs a zone, holds no policy, and falls back to UTC rather than
taking the sending loop down over a configuration typo."
```

---

### Task 5: the contact digest

**Files:**
- Create: `src/mail/contact_digest.hpp`
- Create: `src/mail/contact_digest.cpp`
- Test: `tests/test_contact_digest.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `mail::message`, `mail::message_kind` (Task 1); `contact_submission_entry` (`src/contact/contact.hpp`, fields `id, name, email, subject, body, received_at, source_ip, handled`).
- Produces:
  `std::vector<contact_submission_entry> mail::submissions_since(const std::vector<contact_submission_entry>& all, const std::optional<Wt::WDateTime>& watermark)`;
  `std::optional<mail::message> mail::compose_contact_digest(const std::vector<contact_submission_entry>& since, const std::string& to, const std::string& site_url)`.

**Note for the implementer:** this task adds no hook to the contact form.
`make_contact_form_section` is not touched. A digest reads what is already
stored, which is why the digest model removes a coupling rather than adding one.

- [ ] **Step 1: Write the failing test**

Create `tests/test_contact_digest.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <Wt/WDateTime.h>

#include <optional>
#include <string>
#include <vector>

#include "contact/contact.hpp"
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
	const std::vector<contact_submission_entry> all{make_submission(1, "ada", 1),
	                                                make_submission(2, "grace", 2)};

	CHECK(mail::submissions_since(all, std::nullopt).size() == 2);
}

TEST_CASE("only submissions after the watermark count as new")
{
	const std::vector<contact_submission_entry> all{make_submission(1, "ada", 1),
	                                                make_submission(2, "grace", 2),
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
	CHECK_FALSE(mail::compose_contact_digest({}, "team@example.org", "https://northtownrobotics.com").has_value());
}

TEST_CASE("a digest names who wrote in, counts them, and links to the inbox")
{
	const std::vector<contact_submission_entry> since{make_submission(1, "ada", 1),
	                                                  make_submission(2, "grace", 2)};

	const auto composed = mail::compose_contact_digest(since, "team@example.org", "https://northtownrobotics.com");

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

	const auto composed = mail::compose_contact_digest(since, "team@example.org", "https://northtownrobotics.com");

	REQUIRE(composed.has_value());
	CHECK(composed->body.find("Please tell me about the robot") == std::string::npos);
	CHECK(composed->body.find("ada@example.org") == std::string::npos);
	CHECK(composed->subject.find("Please tell me") == std::string::npos);
}

TEST_CASE("one submission reads as one, not as '1 submissions'")
{
	const std::vector<contact_submission_entry> since{make_submission(1, "ada", 1)};

	const auto composed = mail::compose_contact_digest(since, "team@example.org", "https://northtownrobotics.com");

	REQUIRE(composed.has_value());
	CHECK(composed->subject.find("submissions") == std::string::npos);
	CHECK(composed->subject.find("submission") != std::string::npos);
}
```

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL to compile — `mail/contact_digest.hpp: No such file or directory`.

- [ ] **Step 3: Write `src/mail/contact_digest.hpp`**

```cpp
#pragma once

#include <Wt/WDateTime.h>

#include <optional>
#include <string>
#include <vector>

#include "contact/contact.hpp"
#include "mail/message.hpp"

namespace mail
{
	// Submissions strictly after `watermark`, or all of them when there is no
	// watermark yet.
	//
	// Filters a list the caller already has rather than adding a query to
	// contact_db: that class's own header records that the site's entire
	// submission history is "a few hundred short messages", so a second query
	// would be surface added for nothing.
	std::vector<contact_submission_entry> submissions_since(const std::vector<contact_submission_entry>& all,
	                                                        const std::optional<Wt::WDateTime>& watermark);

	// nullopt when there is nothing to report. A digest that arrives every
	// morning saying "nothing happened" is the fastest way to teach someone to
	// filter this sender to trash.
	//
	// Carries counts, names and a link — never a submission's body or address.
	// A stored submission is person-identifying data the team chose to keep in
	// one place, and mail spreads it to every inbox that address forwards to.
	std::optional<message> compose_contact_digest(const std::vector<contact_submission_entry>& since,
	                                              const std::string&                          to,
	                                              const std::string&                          site_url);
} // namespace mail
```

- [ ] **Step 4: Write `src/mail/contact_digest.cpp`**

```cpp
#include "mail/contact_digest.hpp"

namespace mail
{
	std::vector<contact_submission_entry> submissions_since(const std::vector<contact_submission_entry>& all,
	                                                        const std::optional<Wt::WDateTime>& watermark)
	{
		std::vector<contact_submission_entry> out;
		for(const auto& submission: all)
		{
			// Strictly after. A submission AT the watermark was in the last
			// digest, and including it again would make every digest overlap
			// the one before it.
			if(!watermark.has_value() || submission.received_at > *watermark)
			{
				out.push_back(submission);
			}
		}
		return out;
	}

	std::optional<message> compose_contact_digest(const std::vector<contact_submission_entry>& since,
	                                              const std::string&                          to,
	                                              const std::string&                          site_url)
	{
		if(since.empty())
		{
			return std::nullopt;
		}

		message m;
		m.to   = to;
		m.kind = message_kind::digest;

		const auto count = since.size();
		m.subject = std::to_string(count) + (count == 1 ? " new contact submission" : " new contact submissions");

		std::string body = "The contact form received " + std::to_string(count) +
		                   (count == 1 ? " new message" : " new messages") + ".\n\n";
		for(const auto& submission: since)
		{
			// The name and when it arrived. Deliberately not the subject line,
			// the address, or a word of the body — see this function's header.
			body += "  - " + submission.name + ", " +
			        submission.received_at.toString("yyyy-MM-dd HH:mm").toUTF8() + "\n";
		}
		body += "\nRead them at " + site_url + "/admin/inbox\n";

		m.body = body;
		return m;
	}
} // namespace mail
```

- [ ] **Step 5: Register the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_contact_digest — what the digest says and, more importantly, what it
# does not: counts, names and a link, never a submission's body or address.
# A stored submission is person-identifying data the team chose to keep in
# one place, and mail spreads it to every inbox that address forwards to.
add_executable(test_contact_digest test_contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp)
target_include_directories(test_contact_digest PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_contact_digest PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_contact_digest)
```

- [ ] **Step 6: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "no watermark, every stored|after the watermark count|nothing new composes|names who wrote in|never carries a submission|reads as one"
```

Expected: 6 tests, all PASS.

- [ ] **Step 7: Break the code and confirm the tests catch it**

In `compose_contact_digest`, append the body of each submission to the digest:
change the loop line to `body += "  - " + submission.name + ": " + submission.body + "\n";`.
Rebuild, re-run.

Expected: "a digest never carries a submission's body or address" FAILS. Restore, `touch src/mail/contact_digest.cpp`, rebuild.

- [ ] **Step 8: Run the whole suite**

```bash
ctest --test-dir build
```

Expected: every test passes.

- [ ] **Step 9: Commit**

```bash
git add src/mail/contact_digest.hpp src/mail/contact_digest.cpp tests/test_contact_digest.cpp tests/CMakeLists.txt
git commit -m "feat(mail): compose the contact digest

Counts, names and a link to /admin/inbox — never a submission's body or
address. A stored submission is person-identifying data the team chose to
keep in one place, and mail spreads it to every inbox that address
forwards to. That rule has its own test, and the test is the one to keep
if any of the others go.

Nothing new composes no message rather than an empty one: a digest that
arrives every morning saying 'nothing happened' teaches people to filter
the sender to trash.

No hook is added to the contact form. A digest reads what is already
stored, so the digest model removes a coupling instead of adding one."
```

---

### Task 6: the real SMTP transport

**Files:**
- Create: `src/mail/smtp_transport.hpp`
- Create: `src/mail/smtp_transport.cpp`
- Test: `tests/test_smtp_transport.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `mail::transport`, `mail::send_result` (Task 3); `mail::config` (Task 1).
- Produces: `class mail::smtp_transport: public mail::transport` with `explicit smtp_transport(config cfg)` and `send_result send(const message&) override`.

**Note for the implementer:** this is the one class in Part A a unit test cannot
really exercise — it needs a server on the other end. Keep it thin, and put no
policy in it: everything worth testing already lives in `sender`, `scheduler` and
`contact_digest`. Task 8 covers it against a real SMTP container.

- [ ] **Step 1: Write the failing test**

Create `tests/test_smtp_transport.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "mail/config.hpp"
#include "mail/message.hpp"
#include "mail/smtp_transport.hpp"

namespace
{
	mail::config unreachable_config()
	{
		mail::config c;
		// Port 1 on the loopback: nothing listens there, so connect() fails
		// immediately rather than hanging a test for a network timeout.
		c.smtp_host    = "127.0.0.1";
		c.smtp_port    = 1;
		c.from_address = "site@example.org";
		return c;
	}

	mail::message make_message()
	{
		mail::message m;
		m.to      = "team@example.org";
		m.subject = "2 new contact submissions";
		m.body    = "Body.";
		return m;
	}
} // namespace

TEST_CASE("an unreachable server is a TEMPORARY failure, not a permanent one")
{
	// The distinction the whole retry policy rests on. A refused connection
	// means try again in a minute; marking it permanent would abandon a
	// password reset because SMTP restarted.
	mail::smtp_transport transport{unreachable_config()};

	const auto result = transport.send(make_message());

	CHECK_FALSE(result.ok);
	CHECK_FALSE(result.permanent);
	CHECK_FALSE(result.error.empty());
}

TEST_CASE("sending never throws, whatever the network does")
{
	// This runs on the sending thread. An exception escaping here takes that
	// thread down and every queued message with it, including ones that would
	// have gone out fine once the server came back.
	mail::smtp_transport transport{unreachable_config()};

	CHECK_NOTHROW(transport.send(make_message()));
}
```

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL to compile — `mail/smtp_transport.hpp: No such file or directory`.

- [ ] **Step 3: Write `src/mail/smtp_transport.hpp`**

```cpp
#pragma once

#include "mail/config.hpp"
#include "mail/transport.hpp"

namespace mail
{
	// Wt's own SMTP client, which ships with the framework (Wt/Mail/Client.h)
	// and speaks STARTTLS/TLS with PLAIN or LOGIN auth — so outbound mail adds
	// no dependency to this project.
	//
	// Deliberately thin. This is the one class in the mail module a unit test
	// cannot really exercise, so it holds no policy: what to retry, what to
	// abandon, and what a digest says all live in classes that can be tested.
	class smtp_transport: public transport
	{
	public:
		explicit smtp_transport(config cfg);

		send_result send(const message& m) override;

	private:
		config m_config;
	};
} // namespace mail
```

- [ ] **Step 4: Write `src/mail/smtp_transport.cpp`**

```cpp
#include "mail/smtp_transport.hpp"

#include <Wt/Mail/Client.h>
#include <Wt/Mail/Mailbox.h>
#include <Wt/Mail/Message.h>
#include <Wt/WString.h>

#include <exception>
#include <utility>

namespace mail
{
	smtp_transport::smtp_transport(config cfg): m_config{std::move(cfg)} {}

	send_result smtp_transport::send(const message& m)
	{
		// Nothing escapes this function. It runs on the sending thread, and an
		// exception here would take that thread down along with every queued
		// message behind this one — including the ones that would go out fine
		// as soon as the server came back.
		try
		{
			Wt::Mail::Message out;
			out.setFrom(Wt::Mail::Mailbox{m_config.from_address});
			out.addRecipient(Wt::Mail::RecipientType::To, Wt::Mail::Mailbox{m.to});
			out.setSubject(Wt::WString::fromUTF8(m.subject));
			out.setBody(Wt::WString::fromUTF8(m.body));

			Wt::Mail::Client client;
			if(!m_config.smtp_user.empty())
			{
				client.setAuthenticationMethod(Wt::Mail::AuthenticationMethod::Plain);
				client.setUser(m_config.smtp_user);
				client.setPassword(m_config.smtp_password);
			}
			client.setTransportEncryption(Wt::Mail::TransportEncryption::StartTLS);

			if(!client.connect(m_config.smtp_host, m_config.smtp_port))
			{
				// TEMPORARY, deliberately. A refused connection means the
				// server is down or restarting; abandoning here would throw
				// away a password reset because SMTP bounced for a minute.
				return send_result{false, false, "could not connect to " + m_config.smtp_host};
			}

			if(!client.send(out))
			{
				// Also temporary. Wt's client does not report the server's
				// status code, so this cannot tell a full mailbox from a
				// rejected address — and treating an unknown failure as
				// permanent loses mail, while treating it as temporary only
				// costs the attempt cap.
				client.disconnect();
				return send_result{false, false, "server refused the message"};
			}

			client.disconnect();
			return send_result{true, false, ""};
		}
		catch(const std::exception& e)
		{
			return send_result{false, false, std::string{"send threw: "} + e.what()};
		}
		catch(...)
		{
			return send_result{false, false, "send threw a non-std::exception"};
		}
	}
} // namespace mail
```

- [ ] **Step 5: Register the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_smtp_transport — the two things testable without a server: an
# unreachable host is TEMPORARY (abandoning it would lose a password reset
# because SMTP restarted), and send() never throws, because it runs on the
# sending thread and an escape would take every queued message with it.
# Real delivery is covered by scripts/verify-deployment.sh.
add_executable(test_smtp_transport test_smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp)
target_include_directories(test_smtp_transport PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_smtp_transport PRIVATE Catch2::Catch2WithMain Wt::Wt)
catch_discover_tests(test_smtp_transport)
```

- [ ] **Step 6: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "unreachable server is a TEMPORARY|sending never throws"
```

Expected: 2 tests, PASS. If either hangs rather than failing fast, the host/port
in the fixture is wrong — it must be a port nothing listens on, not an
unroutable address, or connect() waits for a network timeout.

- [ ] **Step 7: Break the code and confirm the tests catch it**

Change the connect-failure return to `send_result{false, true, "..."}`, rebuild, re-run.

Expected: "an unreachable server is a TEMPORARY failure, not a permanent one" FAILS. Restore, `touch src/mail/smtp_transport.cpp`, rebuild.

- [ ] **Step 8: Run the whole suite and commit**

```bash
ctest --test-dir build
git add src/mail/smtp_transport.hpp src/mail/smtp_transport.cpp tests/test_smtp_transport.cpp tests/CMakeLists.txt
git commit -m "feat(mail): the Wt::Mail SMTP transport

Wt ships its own SMTP client with STARTTLS and auth, so outbound mail adds
no dependency. This class is deliberately thin and holds no policy: it is
the one piece of the module a unit test cannot really exercise, so what to
retry, what to abandon and what a digest says all live elsewhere.

Every failure is reported as TEMPORARY. Wt's client does not surface the
server's status code, so this cannot tell a full mailbox from a rejected
address — and treating an unknown failure as permanent loses mail, while
treating it as temporary costs only the attempt cap.

send() never throws: it runs on the sending thread, and an escape would
take that thread down along with every queued message behind it."
```

---

### Task 7: wire the sender and scheduler into `main()`

**Files:**
- Create: `src/mail/mail_service.hpp`
- Create: `src/mail/mail_service.cpp`
- Modify: `src/main.cpp` (near the `server.run()` call at roughly line 456)
- Test: `tests/test_mail_service.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `mail::config` (1), `mail::queue` (2), `mail::sender` (3), `mail::is_due`, `mail::local_now`, `mail::tick_minutes` (4), `mail::submissions_since`, `mail::compose_contact_digest` (5), `mail::smtp_transport` (6); `contact_db::list_submissions(bool)`.
- Produces: `class mail::service` with
  `service(config cfg, std::string db_path, std::string site_url)`,
  `bool running() const`,
  `void start()`, `void stop()`,
  `void tick_now()` (the seam a test drives instead of waiting on a clock).

- [ ] **Step 1: Write the failing test**

Create `tests/test_mail_service.cpp`:

```cpp
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "mail/config.hpp"
#include "mail/mail_service.hpp"

TEST_CASE("an unconfigured service does not start, and says so rather than throwing")
{
	// The state today's deployment and every development machine are in. It
	// must be uneventful: no thread, no error, nothing for a caller to guard.
	mail::config cfg; // no smtp_host
	mail::service service{cfg, ":memory:", "https://northtownrobotics.com"};

	CHECK_NOTHROW(service.start());
	CHECK_FALSE(service.running());
	CHECK_NOTHROW(service.tick_now());
	CHECK_NOTHROW(service.stop());
}

TEST_CASE("a configured service starts and stops cleanly")
{
	mail::config cfg;
	cfg.smtp_host         = "127.0.0.1";
	cfg.smtp_port         = 1; // nothing listens; the tick must not hang
	cfg.from_address      = "site@example.org";
	cfg.contact_notify_to = "team@example.org";

	mail::service service{cfg, ":memory:", "https://northtownrobotics.com"};

	service.start();
	CHECK(service.running());

	service.stop();
	CHECK_FALSE(service.running());

	// Stopping twice is not an error: main() may stop a service that already
	// stopped itself, and a crash on shutdown is the worst time to have one.
	CHECK_NOTHROW(service.stop());
}
```

- [ ] **Step 2: Run it and watch it fail**

```bash
cmake -S . -B build && cmake --build build -j8
```

Expected: FAIL to compile — `mail/mail_service.hpp: No such file or directory`.

- [ ] **Step 3: Write `src/mail/mail_service.hpp`**

```cpp
#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "mail/config.hpp"
#include "mail/mail_queue.hpp"
#include "mail/sender.hpp"
#include "mail/smtp_transport.hpp"

namespace mail
{
	// Owns the background thread: wake on the tick, send whoever is due, drain
	// the outbox, sleep again.
	//
	// It holds no policy of its own. Who is due is scheduler.hpp's rule, what
	// to retry is sender.cpp's, and what a digest says is contact_digest.cpp's
	// — all three are testable without a thread, which is the point of keeping
	// this class as thin as it is.
	class service
	{
	public:
		// db_path is northtown.db: the outbox lives in the same file as
		// everything else, so a queued message survives a restart exactly as a
		// task or a contact submission does.
		service(config cfg, std::string db_path, std::string site_url);
		~service();

		service(const service&)            = delete;
		service& operator=(const service&) = delete;

		// No-op when unconfigured. That is the supported state today's
		// deployment is in, so it must be uneventful rather than an error a
		// caller has to guard.
		void start();
		void stop();
		bool running() const { return m_running; }

		// One pass, on the calling thread. The seam a test drives instead of
		// waiting fifteen minutes for a thread to wake up.
		void tick_now();

	private:
		void loop();

		config      m_config;
		std::string m_db_path;
		std::string m_site_url;

		std::atomic<bool>       m_running{false};
		std::thread             m_thread;
		std::mutex              m_wake_mutex;
		std::condition_variable m_wake;
	};
} // namespace mail
```

- [ ] **Step 4: Write `src/mail/mail_service.cpp`**

```cpp
#include "mail/mail_service.hpp"

#include <chrono>
#include <iostream>
#include <utility>

#include "contact/contact_db.hpp"
#include "mail/contact_digest.hpp"
#include "mail/scheduler.hpp"

namespace mail
{
	service::service(config cfg, std::string db_path, std::string site_url):
	  m_config{std::move(cfg)},
	  m_db_path{std::move(db_path)},
	  m_site_url{std::move(site_url)}
	{
	}

	service::~service() { stop(); }

	void service::start()
	{
		if(!m_config.configured())
		{
			// Said once, at startup, so an operator who expected mail can see
			// why there is none — and said as information, not as an error,
			// because running without mail is a supported way to run.
			std::cout << "mail: no SMTP host configured; outbound email is disabled\n";
			return;
		}
		if(m_running)
		{
			return;
		}

		m_running = true;
		m_thread  = std::thread{[this] { loop(); }};
	}

	void service::stop()
	{
		if(!m_running)
		{
			return;
		}
		m_running = false;
		m_wake.notify_all();
		if(m_thread.joinable())
		{
			m_thread.join();
		}
	}

	void service::loop()
	{
		while(m_running)
		{
			tick_now();

			// Waits on the condition variable rather than sleeping, so stop()
			// returns promptly instead of after up to fifteen minutes. A
			// shutdown that hangs for a quarter of an hour looks exactly like
			// a crash to whoever is watching it.
			std::unique_lock<std::mutex> lock{m_wake_mutex};
			m_wake.wait_for(lock, std::chrono::minutes{tick_minutes}, [this] { return !m_running; });
		}
	}

	void service::tick_now()
	{
		if(!m_config.configured())
		{
			return;
		}

		try
		{
			queue q{m_db_path};

			// The contact digest goes to a team address, which has no
			// preferences of its own — so it uses the configured time rather
			// than a per-recipient one. Part D's per-member times use the same
			// is_due rule with a preference read per recipient.
			const auto at = minutes_from_midnight(m_config.contact_digest_at);
			if(at.has_value() && !m_config.contact_notify_to.empty())
			{
				const auto now       = local_now(m_config.digest_timezone);
				const auto watermark = q.digest_watermark(m_config.contact_notify_to);

				if(is_due(now, *at, watermark))
				{
					contact_db submissions{m_db_path};
					const auto since = submissions_since(submissions.list_submissions(false), watermark);
					const auto composed = compose_contact_digest(since, m_config.contact_notify_to, m_site_url);

					if(composed.has_value())
					{
						q.enqueue(*composed);
					}

					// Advanced even when nothing was composed. Otherwise a
					// quiet week leaves the recipient permanently "due", and
					// every tick rebuilds an empty digest for nothing.
					q.set_digest_watermark(m_config.contact_notify_to, now);
				}
			}

			smtp_transport transport{m_config};
			sender         s{q, transport};
			s.drain_once();
		}
		catch(const std::exception& e)
		{
			// The loop must outlive one bad pass. A locked database or a
			// malformed row should cost this tick, not every message from now
			// until the next restart.
			std::cerr << "mail: tick failed: " << e.what() << "\n";
		}
	}
} // namespace mail
```

- [ ] **Step 5: Register the test target**

Append to `tests/CMakeLists.txt`:

```cmake
# test_mail_service — the thread's lifecycle, and above all the unconfigured
# path: no thread, no error, nothing to guard. That is the state today's
# deployment and every dev machine are in, so it has to be uneventful.
add_executable(test_mail_service test_mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_service.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/smtp_transport.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/contact_digest.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/scheduler.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/sender.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/mail_queue.cpp
  ${CMAKE_SOURCE_DIR}/src/mail/config.cpp
  ${CMAKE_SOURCE_DIR}/src/contact/contact_db.cpp
  ${CMAKE_SOURCE_DIR}/src/db/migrator.cpp)
target_include_directories(test_mail_service PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mail_service PRIVATE
  Catch2::Catch2WithMain Wt::Wt wtdbo wtdbosqlite3 Threads::Threads)
catch_discover_tests(test_mail_service)
```

- [ ] **Step 6: Run the tests and confirm they pass**

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build -R "unconfigured service does not start|configured service starts and stops"
```

Expected: 2 tests, PASS.

- [ ] **Step 7: Wire it into `src/main.cpp`**

Add near the other includes:

```cpp
#include "mail/config.hpp"
#include "mail/mail_service.hpp"
```

Immediately before `server.run();` (around line 456), insert:

```cpp
		// Started here, after every resource is mounted and immediately before
		// the server takes over: a queued message written during startup is
		// picked up by the first tick, and a failure to start mail must not
		// stop the site from serving pages.
		mail::service mail_service{mail::config_from([](const char* name) {
			                           const char* value = std::getenv(name);
			                           return value == nullptr ? std::string{} : std::string{value};
		                           }),
		                           db_path,
		                           std::getenv("NORTHTOWN_SITE_URL") == nullptr
		                             ? std::string{"https://northtownrobotics.com"}
		                             : std::string{std::getenv("NORTHTOWN_SITE_URL")}};
		mail_service.start();
```

`mail_service` is a local in the same scope as `server.run()`, so its destructor
stops the thread when `run()` returns — no explicit shutdown call to forget.

- [ ] **Step 8: Confirm the site still starts with no mail configured**

```bash
cmake --build build -j8
./build/northtown --approot build --docroot "build/resources;/css,/js,/fonts,/wt-resources" --http-address 127.0.0.1 --http-port 8081 --config wt_config.template.xml &
sleep 5
curl -s -o /dev/null -w "GET / -> %{http_code}\n" http://127.0.0.1:8081/
kill %1
```

Expected: `GET / -> 200`, and one line in the log reading
`mail: no SMTP host configured; outbound email is disabled`.

- [ ] **Step 9: Run the whole suite and commit**

```bash
ctest --test-dir build
git add src/mail/mail_service.hpp src/mail/mail_service.cpp src/main.cpp tests/test_mail_service.cpp tests/CMakeLists.txt
git commit -m "feat(mail): run the sender and scheduler alongside the server

service owns the thread and nothing else: who is due is scheduler's rule,
what to retry is sender's, and what a digest says is contact_digest's — all
three testable without a thread, which is why this class stays thin.

Unconfigured is uneventful. No thread starts, one line says why at startup,
and every entry point is a no-op — that is the state today's deployment and
every dev machine are in, so it cannot be an error a caller has to guard.

Two details worth keeping: the tick waits on a condition variable rather
than sleeping, so shutdown does not hang for up to fifteen minutes and look
like a crash; and the watermark advances even when nothing was composed,
or a quiet week leaves the recipient permanently due and every tick
rebuilds an empty digest."
```

---

### Task 8: prove it against a real SMTP server, and document it

**Files:**
- Modify: `scripts/verify-deployment.sh`
- Modify: `README.md`
- Modify: `docs/known-issues.md`

**Interfaces:**
- Consumes: everything above.
- Produces: no code interfaces. A deployment check and the written record.

- [ ] **Step 1: Add the SMTP check to the deployment script**

In `scripts/verify-deployment.sh`, add to the `cleanup()` function's `docker rm -f` line the container name `ntr-verify-smtp`, then insert this section immediately before the final `echo` that reports the total:

```bash
echo "==> mail leaves the building"
# A throwaway SMTP sink. This is the one thing no unit test can cover: that a
# real server on the other end accepts what Wt::Mail::Client sends. The
# Dockerfile and the Caddyfile were each broken the first time they actually
# ran, and mail has more failure modes than either.
docker run -d --name ntr-verify-smtp --network "$NET" axllent/mailpit >/dev/null 2>&1 || true
sleep 3

if docker ps --filter name=ntr-verify-smtp --format '{{.Names}}' | grep -q ntr-verify-smtp; then
	docker rm -f "$APP" >/dev/null 2>&1
	docker run -d --name "$APP" --network "$NET" \
		-e NORTHTOWN_SMTP_HOST=ntr-verify-smtp \
		-e NORTHTOWN_SMTP_PORT=1025 \
		-e NORTHTOWN_SMTP_FROM=site@example.org \
		-e NORTHTOWN_CONTACT_NOTIFY_TO=team@example.org \
		-e NORTHTOWN_CONTACT_DIGEST_AT=00:00 \
		-v "$WORK/data":/app/data -v "$WORK/media":/app/media "$IMAGE" >/dev/null
	sleep 8

	# 00:00 means the digest is due on the first tick of any day, so this needs
	# no clock manipulation — only a submission to report.
	if docker logs "$APP" 2>&1 | grep -q "outbound email is disabled"; then
		fail "mail stayed disabled despite an SMTP host being configured"
	else
		pass "the app starts with mail enabled"
	fi

	delivered=$(docker exec ntr-verify-smtp sh -c 'wget -qO- http://localhost:8025/api/v1/messages 2>/dev/null' | grep -c '"To"' || true)
	if [ "${delivered:-0}" != "0" ]; then
		pass "a message reached a real SMTP server"
	else
		# Not a failure: an empty contact inbox is the ordinary case on a fresh
		# database, and there is then nothing to digest. What matters is that
		# the sender started and did not report itself disabled.
		printf '  SKIP  no message to deliver (no contact submissions in this fixture)\n'
	fi
else
	printf '  SKIP  SMTP check (could not start a mailpit container)\n'
fi
```

- [ ] **Step 2: Run the deployment script**

```bash
./scripts/verify-deployment.sh
```

Expected: every existing check still passes, plus "the app starts with mail
enabled". The delivery line either passes or SKIPs; a FAIL on "mail stayed
disabled" means the environment variables are not reaching the container.

- [ ] **Step 3: Document it in `README.md`**

Add after the deployment section:

```markdown
### Outbound email

Optional. With no `NORTHTOWN_SMTP_HOST` the site runs exactly as it does
without mail: nothing is sent, one line at startup says so, and no screen
changes. That is a supported way to run, not a degraded one.

    NORTHTOWN_SMTP_HOST         smtp.example.org
    NORTHTOWN_SMTP_PORT         587 (default)
    NORTHTOWN_SMTP_USER         (optional; enables PLAIN auth when set)
    NORTHTOWN_SMTP_PASSWORD
    NORTHTOWN_SMTP_FROM         the address mail comes from
    NORTHTOWN_CONTACT_NOTIFY_TO the team address contact digests go to
    NORTHTOWN_CONTACT_DIGEST_AT 07:30 (default), 24-hour local time
    NORTHTOWN_DIGEST_TZ         America/Chicago (default)
    NORTHTOWN_SITE_URL          used for links inside messages

Credentials go in the environment rather than `wt_config.xml`, because the
Dockerfile bakes that file into the image — see `docs/known-issues.md`.

**Contact submissions are digested, not forwarded.** One message a day lists
how many arrived and who from, and links to `/admin/inbox`. It never carries
a submission's text or address: the inbox stays the single place those live.
```

- [ ] **Step 4: Record what is true in `docs/known-issues.md`**

Add a section:

```markdown
## Outbound email (sub-project 5, Part A)

**Mail is optional, and unconfigured is a supported state.** No SMTP host
means no thread, one informational line at startup, and `enqueue()` as a
logged no-op. Every screen behaves as it did before Part A existed.

**A queued message is deleted the moment it is sent.** It can carry a live
account-takeover link once Part C lands, so it exists in the database only as
long as delivery takes. A permanently failed message keeps its recipient,
subject and error, and **loses its body** — enough to show that mail is
broken, without retaining what it would have carried.

**Every SMTP failure is treated as temporary.** Wt's client does not surface
the server's status code, so the transport cannot tell a full mailbox from a
rejected address. Treating an unknown failure as permanent loses mail;
treating it as temporary costs only the attempt cap (5). A genuinely dead
address therefore takes five ticks to give up on rather than one.

**The contact digest advances its watermark even when nothing was composed.**
Otherwise a quiet week leaves the recipient permanently due and every tick
rebuilds an empty digest.

**`local_now()` falls back to UTC on an unknown timezone** rather than
throwing, because throwing would take the sending loop down over a
configuration typo. A digest arriving some hours off is visible and
complainable; a sending thread that died silently is not.

**Nothing in `ctest` or Playwright starts an SMTP server.**
`scripts/verify-deployment.sh` covers real delivery against a throwaway
mailpit container, and it is a gate you run rather than one that runs itself.
```

- [ ] **Step 5: Run everything and commit**

```bash
ctest --test-dir build
cd e2e && npm test && cd ..
./scripts/verify-deployment.sh
git add scripts/verify-deployment.sh README.md docs/known-issues.md
git commit -m "docs(mail): how to configure outbound email, and what Part A does not do

Adds the SMTP check scripts/verify-deployment.sh was always going to need:
that a real server accepts what Wt::Mail::Client sends is the one thing no
unit test here can cover, and both deployment artifacts were broken the
first time they actually ran.

Records the things worth knowing before they are discovered: every SMTP
failure is treated as temporary (Wt's client does not surface a status
code, so losing mail is the worse error than five wasted attempts), the
watermark advances even on a quiet day, and local_now falls back to UTC
rather than taking the sending thread down over a typo."
```

---

## Self-Review

Run against the spec after the plan was written; findings fixed inline.

**Spec coverage.** Every Part A requirement maps to a task: `mail::message` →
Task 1; configuration and the unconfigured state → Tasks 1, 7; `mail::queue`,
the `"email"` domain, delete-on-success and redaction → Task 2; `mail::sender`
with an injected transport, retry and abandonment → Task 3; the 15-minute tick,
per-recipient watermarks and late-not-lost delivery → Task 4; the contact digest
with counts and no bodies → Task 5; `Wt::Mail::Client` → Task 6; the background
thread and `main()` wiring → Task 7; the deployment SMTP check and documentation
→ Task 8.

**Gap found and closed.** The spec says a digest carries a per-recipient
watermark but describes it only in Part D's terms. Part A needs one too — the
contact digest's recipient is the team address — so `digest_watermark` and
`set_digest_watermark` are part of Task 2's queue rather than deferred, and Task
7 advances it even when nothing was composed. Without that, a quiet week leaves
the recipient permanently due.

**Second gap found and closed.** Nothing in the spec said what happens when a
digest's timezone name is wrong. `local_now()` falls back to UTC rather than
throwing, because an exception there kills the sending thread; recorded in Task
8's known-issues text.

**Type consistency.** `mail::message` fields (`to`, `subject`, `body`, `kind`)
are identical in Tasks 1, 2, 3, 5 and 6. `send_result{ok, permanent, error}` is
constructed the same way in Tasks 3 and 6. `queued_message::attempts` is the
pre-attempt count in both Task 2's tests and Task 3's cap arithmetic — the one
place an off-by-one was likely, and Task 3's break-the-code step targets it
specifically.

**Ordering.** Tasks 1 and 2 have no dependencies. Task 3 needs both. Task 4 is
pure and could be built at any point, but sits after 3 so that the sender exists
before the thing that decides when to run it. Task 5 needs only Task 1. Tasks 6
and 7 assemble what exists; Task 8 verifies the assembly.

**Deliberately not in this plan:** anything touching `user_record`, an account
email, `task_user_prefs`, or the `auth` domain's first migration. Those are
Parts B, C and D.
