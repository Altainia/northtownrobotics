#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>

#include <catch2/catch_test_macros.hpp>
#include <atomic>
#include <filesystem>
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

	db::shared_domain b{path, "probe", probe_opener()};
	// A fresh file: the table is there (the opener ran again) and empty.
	CHECK(count_probes(b) == 0);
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
