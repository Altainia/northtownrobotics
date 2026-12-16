#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>

#include <catch2/catch_test_macros.hpp>
#include <sys/stat.h>

#include <atomic>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>

#include "db/open.hpp"
#include "db/shared_connection.hpp"
#include "temp_path.hpp"

// db::shared_domain: one Wt::Dbo::Session and connection per (database,
// domain) per thread, whatever the number of store objects (one per Wt
// session) that borrow it.
namespace
{
	struct probe
	{
		int value{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, value, "value");
		}
	};

	std::atomic<int> opens{0};

	db::domain_opener probe_opener()
	{
		return [](Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn) {
			++opens;
			db::open_domain(session, std::move(conn), "probe", [](Wt::Dbo::Session& s) { s.mapClass<probe>("probe"); });
		};
	}

	std::string fresh_db()
	{
		return test_support::unique_temp_path("shared-connection").string() + ".sqlite3";
	}

	int count_probes(const db::shared_domain& d)
	{
		Wt::Dbo::Transaction t{d.dbo()};
		return d.dbo().query<int>("select count(1) from probe");
	}
} // namespace

TEST_CASE("two objects of one key on one thread share one connection", "[shared_connection]")
{
	const auto        path = fresh_db();
	db::shared_domain a{path, "probe", probe_opener()};
	db::shared_domain b{path, "probe", probe_opener()};

	CHECK(&a.conn() == &b.conn());
	CHECK(&a.dbo() == &b.dbo());

	const auto before = b.conn().transactions_opened();
	{
		Wt::Dbo::Transaction t{a.dbo()};
		a.dbo().add(std::make_unique<probe>());
	}
	CHECK(b.conn().transactions_opened() == before + 1);
	CHECK(count_probes(b) == 1);
}

TEST_CASE("the opener runs once per thread per key", "[shared_connection]")
{
	const auto path   = fresh_db();
	const int  before = opens.load();
	for(int i = 0; i < 5; ++i)
	{
		db::shared_domain d{path, "probe", probe_opener()};
		(void)d.dbo();
	}
	CHECK(opens.load() == before + 1);
}

TEST_CASE("two threads, two connections", "[shared_connection]")
{
	const auto        path = fresh_db();
	db::shared_domain a{path, "probe", probe_opener()};
	const auto*       here          = &a.conn();
	const auto        opened_before = db::shared_connections_opened();

	const db::immediate_sqlite3* there{nullptr};
	int                          seen{-1};
	std::thread                  other{[&] {
    there = &a.conn();
    {
      Wt::Dbo::Transaction t{a.dbo()};
      a.dbo().add(std::make_unique<probe>());
    }
    seen = count_probes(a);
  }};
	other.join();

	CHECK(there != nullptr);
	CHECK(there != here);
	CHECK(seen == 1);
	CHECK(db::shared_connections_opened() == opened_before + 1);
	// The other thread's write is in the file this thread reads.
	CHECK(count_probes(a) == 1);
}

TEST_CASE("different keys or paths are different connections", "[shared_connection]")
{
	const auto        path = fresh_db();
	db::shared_domain a{path, "probe", probe_opener()};
	db::shared_domain b{path, "probe:other", probe_opener()};
	db::shared_domain c{fresh_db(), "probe", probe_opener()};

	CHECK(&a.conn() != &b.conn());
	CHECK(&a.conn() != &c.conn());
}

TEST_CASE("a replaced file is reopened at construction", "[shared_connection]")
{
	const auto path = fresh_db();
	{
		db::shared_domain    a{path, "probe", probe_opener()};
		Wt::Dbo::Transaction t{a.dbo()};
		a.dbo().add(std::make_unique<probe>());
	}
	std::filesystem::remove(path);
	std::filesystem::remove(path + "-wal");
	std::filesystem::remove(path + "-shm");
	// Another file now at the path: an empty one is an empty database.
	std::ofstream{path}.close();

	db::shared_domain b{path, "probe", probe_opener()};
	// The new file: the table is there (the opener ran again) and empty.
	CHECK(count_probes(b) == 0);
}

TEST_CASE("a path that cannot be read is no reason to reopen", "[shared_connection]")
{
	// A stat refused (EACCES) says nothing about the file the connection
	// holds: it is kept, never swapped for a new database.
	const auto dir = test_support::unique_temp_path("shared-connection-dir");
	std::filesystem::create_directories(dir);
	const auto        path = (dir / "db.sqlite3").string();
	db::shared_domain a{path, "probe", probe_opener()};
	{
		Wt::Dbo::Transaction t{a.dbo()};
		a.dbo().add(std::make_unique<probe>());
	}
	std::filesystem::permissions(dir, std::filesystem::perms::none);
	struct stat probe_stat{};
	const bool  refused = ::stat(path.c_str(), &probe_stat) != 0 && errno == EACCES;

	const db::shared_domain b{path, "probe", probe_opener()};
	const bool              same = &b.conn() == &a.conn();
	std::filesystem::permissions(dir, std::filesystem::perms::owner_all);
	if(!refused)
	{
		SKIP("stat was not refused (running as root?)");
	}
	CHECK(same);
	CHECK(count_probes(b) == 1);
}

TEST_CASE("a deleted file is reopened at construction", "[shared_connection]")
{
	// Catch2 runs a test case again for each SECTION, in one process, and a
	// fixture deletes its database each time: the next store must not keep
	// writing to the unlinked file.
	const auto path = fresh_db();
	{
		db::shared_domain    a{path, "probe", probe_opener()};
		Wt::Dbo::Transaction t{a.dbo()};
		a.dbo().add(std::make_unique<probe>());
	}
	std::filesystem::remove(path);
	db::shared_domain b{path, "probe", probe_opener()};
	CHECK(count_probes(b) == 0);
	CHECK_NOTHROW([&] {
		Wt::Dbo::Transaction t{b.dbo()};
		b.dbo().add(std::make_unique<probe>());
	}());
	CHECK(std::filesystem::exists(path));
}

TEST_CASE("many objects open nothing more", "[shared_connection]")
{
	const auto path = fresh_db();
	{
		db::shared_domain first{path, "probe", probe_opener()};
	}
	const auto on_thread = db::shared_connections_on_this_thread();
	const auto opened    = db::shared_connections_opened();
	for(int i = 0; i < 1000; ++i)
	{
		db::shared_domain d{path, "probe", probe_opener()};
		(void)d.dbo();
	}
	CHECK(db::shared_connections_on_this_thread() == on_thread);
	CHECK(db::shared_connections_opened() == opened);
}

TEST_CASE("an in-memory database is each object's own", "[shared_connection]")
{
	// As before: every store a test makes on ":memory:" is a database of its
	// own, never one shared with the next object, and no shared slot is used.
	const auto        on_thread = db::shared_connections_on_this_thread();
	db::shared_domain a{":memory:", "probe", probe_opener()};
	{
		Wt::Dbo::Transaction t{a.dbo()};
		a.dbo().add(std::make_unique<probe>());
	}
	db::shared_domain b{":memory:", "probe", probe_opener()};

	CHECK(&a.conn() != &b.conn());
	CHECK(count_probes(a) == 1);
	CHECK(count_probes(b) == 0);
	CHECK(db::shared_connections_on_this_thread() == on_thread);
}

namespace
{
	struct unique_probe
	{
		int value{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, value, "value");
		}
	};

	db::domain_opener unique_opener()
	{
		return [](Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn) {
			db::open_domain(session, std::move(conn), "unique_probe",
			                [](Wt::Dbo::Session& s) { s.mapClass<unique_probe>("unique_probe"); });
			Wt::Dbo::Transaction t{session};
			session.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_unique_probe ON unique_probe (value)");
			t.commit();
		};
	}

	void add_value(const db::shared_domain& d, int value)
	{
		Wt::Dbo::Transaction t{d.dbo()};
		auto                 row = std::make_unique<unique_probe>();
		row->value               = value;
		d.dbo().add(std::move(row));
		t.commit();
	}

	int count_rows(const db::shared_domain& d)
	{
		Wt::Dbo::Transaction t{d.dbo()};
		return d.dbo().query<int>("select count(1) from unique_probe");
	}
} // namespace

TEST_CASE("a failed write on a thread is not the next store's to flush after settling", "[shared_connection]")
{
	// One visitor's write fails its commit (a UNIQUE violation) and leaves the
	// object queued in the thread's session; the next event on that thread,
	// another visitor's, settles first and reads without writing or throwing.
	const auto        path = fresh_db();
	db::shared_domain a{path, "unique_probe", unique_opener()};
	add_value(a, 1);
	add_value(a, 2);
	// A change to an existing row that cannot commit.
	CHECK_THROWS([&] {
		Wt::Dbo::Transaction t{a.dbo()};
		auto                 row = a.dbo().find<unique_probe>().where("value = ?").bind(2).resultValue();
		row.modify()->value      = 1;
		t.commit();
	}());

	db::settle_this_thread();

	db::shared_domain b{path, "unique_probe", unique_opener()};
	int               rows{-1};
	CHECK_NOTHROW([&] {
		Wt::Dbo::Transaction t{b.dbo()};
		rows = b.dbo().query<int>("select count(1) from unique_probe");
		t.commit();
	}());
	CHECK(rows == 2);
	// And a later write of a different value lands.
	CHECK_NOTHROW(add_value(b, 3));
}

TEST_CASE("settling clears an immediate request nobody used", "[shared_connection]")
{
	const auto        path = fresh_db();
	db::shared_domain a{path, "probe", probe_opener()};
	REQUIRE(a.conn().request_immediate_next_transaction());
	db::settle_this_thread();
	CHECK_FALSE(a.conn().pending_immediate_request());
}

TEST_CASE("settling leaves an open transaction alone", "[shared_connection]")
{
	const auto           path = fresh_db();
	db::shared_domain    a{path, "probe", probe_opener()};
	Wt::Dbo::Transaction t{a.dbo()};
	a.dbo().add(std::make_unique<probe>());
	a.dbo().flush();
	REQUIRE(a.conn().in_transaction());
	db::settle_this_thread();
	t.commit();
	CHECK(count_probes(a) == 1);
}

TEST_CASE("a new row queued behind a failed one is not the next store's to write after settling",
          "[shared_connection]")
{
	// One visitor's write adds two rows; the first fails its flush (a UNIQUE
	// violation), which stops the flush with the second still queued, a new
	// object no re-read reaches. Nothing went through rollback_and_forget.
	const auto        path = fresh_db();
	db::shared_domain a{path, "unique_probe", unique_opener()};
	add_value(a, 1);
	CHECK_THROWS([&] {
		Wt::Dbo::Transaction t{a.dbo()};
		auto                 clash = std::make_unique<unique_probe>();
		clash->value               = 1;
		a.dbo().add(std::move(clash));
		auto behind   = std::make_unique<unique_probe>();
		behind->value = 7;
		a.dbo().add(std::move(behind));
		t.commit();
	}());

	db::settle_this_thread();

	// The next event on this thread, another visitor's, writes its own row:
	// only that row may land.
	db::shared_domain b{path, "unique_probe", unique_opener()};
	CHECK_NOTHROW(add_value(b, 3));
	int sevens{-1};
	{
		Wt::Dbo::Transaction t{b.dbo()};
		sevens = b.dbo().query<int>("select count(1) from unique_probe where value = 7");
		t.commit();
	}
	CHECK(sevens == 0);
	CHECK(count_rows(b) == 2);
}

TEST_CASE("forget_failed_write drops a new row queued behind a failed one, within the event",
          "[shared_connection]")
{
	// As above, but a store's own catch forgets the failed write at once, so
	// a later query in the same event (no settle between) cannot autoflush
	// the row left queued.
	const auto        path = fresh_db();
	db::shared_domain a{path, "unique_probe", unique_opener()};
	add_value(a, 1);
	CHECK_THROWS([&] {
		Wt::Dbo::Transaction t{a.dbo()};
		auto                 clash = std::make_unique<unique_probe>();
		clash->value               = 1;
		a.dbo().add(std::move(clash));
		auto behind   = std::make_unique<unique_probe>();
		behind->value = 7;
		a.dbo().add(std::move(behind));
		t.commit();
	}());

	db::forget_failed_write(a.dbo());

	CHECK_NOTHROW(add_value(a, 3));
	CHECK(count_rows(a) == 2);
}

TEST_CASE("forget_failed_write inside a caller's transaction leaves that transaction open", "[shared_connection]")
{
	const auto        path = fresh_db();
	db::shared_domain a{path, "unique_probe", unique_opener()};
	{
		Wt::Dbo::Transaction t{a.dbo()};
		a.dbo().execute("insert into unique_probe (version, value) values (0, 5)");
		db::forget_failed_write(a.dbo());
		CHECK(t.isActive());
		CHECK(t.commit());
	}
	CHECK(count_rows(a) == 1);
}
