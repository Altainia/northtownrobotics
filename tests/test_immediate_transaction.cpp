#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <string>

#include "db/immediate_sqlite3.hpp"
#include "db/immediate_transaction.hpp"
#include "temp_path.hpp"

// rollback() on db::immediate_transaction and db::read_then_write: a
// Wt::Dbo::Transaction commits when it is destroyed with no exception in
// flight, so a refusal found after a write must roll back, and the rollback
// must also forget what the session still holds, or the session's next
// transaction writes it anyway.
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

	struct fixture
	{
		Wt::Dbo::Session       session;
		db::immediate_sqlite3* conn{nullptr};
		long long              id{0};

		fixture()
		{
			auto c = std::make_unique<db::immediate_sqlite3>(
			  test_support::unique_temp_path("immediate-transaction").string() + ".sqlite3");
			conn = c.get();
			session.setConnection(std::move(c));
			session.mapClass<probe>("probe");
			session.createTables();
			Wt::Dbo::Transaction t{session};
			auto                 row = std::make_unique<probe>();
			row->value               = 1;
			const auto           added = session.add(std::move(row));
			session.flush();
			id = added.id();
			t.commit();
		}

		// Read in a transaction of its own, after the one under test.
		std::pair<int, int> stored()
		{
			Wt::Dbo::Transaction t{session};
			const int            count = session.query<int>("select count(*) from probe").resultValue();
			const int            value =
			  session.query<int>("select value from probe").where("id = ?").bind(id).resultValue();
			t.commit();
			return {count, value};
		}
	};
} // namespace

TEST_CASE("read_then_write::rollback undoes a modify of a loaded row, for the next transaction too",
          "[immediate_transaction]")
{
	fixture f;
	{
		db::read_then_write t{*f.conn, f.session};
		auto                row = f.session.find<probe>().where("id = ?").bind(f.id).resultValue();
		row.modify()->value     = 2;
		f.session.flush();
		t.rollback();
	}
	CHECK(f.stored() == std::pair{1, 1});
}

TEST_CASE("read_then_write::rollback undoes an unflushed modify and an unflushed add", "[immediate_transaction]")
{
	fixture f;
	{
		db::read_then_write t{*f.conn, f.session};
		auto                row = f.session.find<probe>().where("id = ?").bind(f.id).resultValue();
		row.modify()->value     = 3;
		auto fresh              = std::make_unique<probe>();
		fresh->value            = 9;
		f.session.add(std::move(fresh));
		t.rollback();
	}
	CHECK(f.stored() == std::pair{1, 1});
}

TEST_CASE("immediate_transaction::rollback undoes a modify, for the next transaction too", "[immediate_transaction]")
{
	fixture f;
	{
		auto guard = db::begin_immediate(*f.conn, f.session);
		REQUIRE(guard.has_value());
		auto row            = f.session.find<probe>().where("id = ?").bind(f.id).resultValue();
		row.modify()->value = 4;
		f.session.flush();
		guard->rollback();
	}
	CHECK(f.stored() == std::pair{1, 1});
}
