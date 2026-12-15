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
			const auto added         = session.add(std::move(row));
			session.flush();
			id = added.id();
			t.commit();
		}

		// The row count, inside whatever transaction is open.
		int stored_in_transaction() { return session.query<int>("select count(*) from probe").resultValue(); }

		// Read in a transaction of its own, after the one under test.
		std::pair<int, int> stored()
		{
			Wt::Dbo::Transaction t{session};
			const int            count = session.query<int>("select count(*) from probe").resultValue();
			const int value = session.query<int>("select value from probe").where("id = ?").bind(id).resultValue();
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

TEST_CASE("immediate_transaction::rollback undoes a modify, for the next transaction too",
          "[immediate_transaction]")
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

TEST_CASE("a guard that runs no statement leaves no immediate request behind", "[immediate_transaction]")
{
	// The write lock is taken at the guard, not at its first statement: a
	// guard that commits or rolls back before any statement (a refusal found
	// in memory) must not leave the next transaction on this connection, a
	// read, taking the write lock.
	fixture f;
	{
		auto guard = db::begin_immediate(*f.conn, f.session);
		REQUIRE(guard.has_value());
		guard->commit();
	}
	CHECK_FALSE(f.conn->pending_immediate_request());
	{
		db::read_then_write t{*f.conn, f.session};
		t.rollback();
	}
	CHECK_FALSE(f.conn->pending_immediate_request());
	{
		// Nor one simply dropped.
		auto guard = db::begin_immediate(*f.conn, f.session);
		REQUIRE(guard.has_value());
	}
	CHECK_FALSE(f.conn->pending_immediate_request());
	// A guard that does run a statement still takes the write lock first.
	{
		auto guard = db::begin_immediate(*f.conn, f.session);
		REQUIRE(guard.has_value());
		(void)f.session.query<int>("select count(*) from probe").resultValue();
		guard->commit();
	}
	CHECK(f.conn->last_transaction_was_immediate());
}

TEST_CASE("rollback forgets every queued object when more than one refuses to flush", "[immediate_transaction]")
{
	fixture f;
	{
		Wt::Dbo::Transaction t{f.session};
		f.session.execute("create trigger refuse_ten before insert on probe when new.value = 10 "
		                  "begin select raise(abort, 'refused'); end");
		f.session.execute("create trigger refuse_eleven before insert on probe when new.value = 11 "
		                  "begin select raise(abort, 'refused'); end");
		t.commit();
	}
	{
		auto guard = db::begin_immediate(*f.conn, f.session);
		REQUIRE(guard.has_value());
		// A statement first, so the transaction has begun.
		REQUIRE(f.stored_in_transaction() == 1);
		for(const int value: {10, 11, 12})
		{
			auto fresh   = std::make_unique<probe>();
			fresh->value = value;
			f.session.add(std::move(fresh));
		}
		guard->rollback();
	}
	// The session's next transaction writes only its own row.
	{
		Wt::Dbo::Transaction t{f.session};
		auto                 fresh = std::make_unique<probe>();
		fresh->value               = 13;
		f.session.add(std::move(fresh));
		t.commit();
	}
	Wt::Dbo::Transaction t{f.session};
	CHECK(f.session.query<int>("select count(*) from probe where value = 12").resultValue() == 0);
	CHECK(f.session.query<int>("select count(*) from probe where value in (10, 11)").resultValue() == 0);
	CHECK(f.session.query<int>("select count(*) from probe").resultValue() == 2);
	t.commit();
}
