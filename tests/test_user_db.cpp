#include <catch2/catch_test_macros.hpp>

#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WDateTime.h>

#include <filesystem>
#include <memory>
#include <string>

#include "auth/user.hpp"
#include "auth/user_db.hpp"

TEST_CASE("a fresh database has no users")
{
	auth::user_db db{":memory:"};
	CHECK(db.user_count() == 0);
	CHECK(db.manager_count() == 0);
	CHECK(db.list_users().empty());
	CHECK_FALSE(db.find_user("nobody").has_value());
}

TEST_CASE("creating a user stores its role and display name")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice Example", auth::role::coach, 0);
	REQUIRE(created.has_value());
	CHECK(created->user_id > 0);

	const auto found = db.find_user("alice");
	REQUIRE(found.has_value());
	CHECK(found->id == created->user_id);
	CHECK(found->username == "alice");
	CHECK(found->display_name == "Alice Example");
	CHECK(found->user_role == auth::role::coach);

	// Created with no password: the claim link is how one gets set.
	CHECK_FALSE(found->has_password);
}

TEST_CASE("creating a user mints a claim token")
{
	auth::user_db db{":memory:"};

	const auto created = db.create_user("alice", "Alice", auth::role::student, 0);
	REQUIRE(created.has_value());

	// 32 random bytes, hex-encoded. The raw value is returned once and never
	// stored — only its SHA-256 hash goes to the database.
	CHECK(created->claim_token.size() == 64);
	CHECK(created->claim_token.find_first_not_of("0123456789abcdef") == std::string::npos);
}

TEST_CASE("two users get different claim tokens")
{
	auth::user_db db{":memory:"};

	const auto a = db.create_user("alice", "Alice", auth::role::student, 0);
	const auto b = db.create_user("bob", "Bob", auth::role::student, 0);
	REQUIRE(a.has_value());
	REQUIRE(b.has_value());

	CHECK(a->claim_token != b->claim_token);
}

TEST_CASE("a duplicate username is refused")
{
	auth::user_db db{":memory:"};

	REQUIRE(db.create_user("alice", "Alice", auth::role::student, 0).has_value());

	const auto again = db.create_user("alice", "Alice Two", auth::role::admin, 0);
	REQUIRE_FALSE(again.has_value());
	CHECK(again.error() == auth::create_error::username_taken);

	// And the refusal did not half-create anything.
	CHECK(db.user_count() == 1);
	CHECK(db.find_user("alice")->user_role == auth::role::student);
}

TEST_CASE("an implausible username is refused")
{
	auth::user_db db{":memory:"};

	for(const auto* const bad: {"", "   ", "Alice", "al ice", "alice@example.com", "../etc/passwd"})
	{
		const auto result = db.create_user(bad, "Display", auth::role::student, 0);
		INFO("username: " << bad);
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error() == auth::create_error::invalid_username);
	}

	CHECK(db.user_count() == 0);
}

TEST_CASE("manager_count counts only roles holding manage_users")
{
	auth::user_db db{":memory:"};

	db.create_user("student1", "S", auth::role::student, 0);
	db.create_user("parent1", "P", auth::role::parent, 0);
	db.create_user("mentor1", "M", auth::role::mentor, 0);
	CHECK(db.manager_count() == 0);

	db.create_user("coach1", "C", auth::role::coach, 0);
	CHECK(db.manager_count() == 1);

	db.create_user("admin1", "A", auth::role::admin, 0);
	CHECK(db.manager_count() == 2);
}

TEST_CASE("list_users is ordered by username")
{
	auth::user_db db{":memory:"};

	db.create_user("carol", "C", auth::role::student, 0);
	db.create_user("alice", "A", auth::role::student, 0);
	db.create_user("bob", "B", auth::role::student, 0);

	const auto users = db.list_users();
	REQUIRE(users.size() == 3);
	CHECK(users[0].username == "alice");
	CHECK(users[1].username == "bob");
	CHECK(users[2].username == "carol");
}

TEST_CASE("the auth domain is stamped so migrations can follow")
{
	auth::user_db db{":memory:"};
	CHECK(db.schema_version() >= 1);
}

TEST_CASE("username uniqueness is enforced at the database layer, not just by create_user's check")
{
	// A real file, not :memory: — a second, independent session needs to see
	// the same schema and data user_db created, which an in-memory database
	// (private to its own connection) cannot provide. This is the only way to
	// prove the unique index exists, rather than that create_user's
	// check-then-insert merely ran first: a test that only calls create_user
	// twice would pass whether or not the index is there.
	const auto db_path = std::filesystem::temp_directory_path() / "ntr-test-user-db-uniqueness.sqlite3";
	std::filesystem::remove(db_path);

	{
		auth::user_db db{db_path.string()};
		REQUIRE(db.create_user("alice", "Alice", auth::role::student, 0).has_value());
	}

	// A second session, independent of the one above, so create_user's
	// application-level "is this username taken" check is never consulted —
	// only the schema itself stands in the way.
	Wt::Dbo::Session session;
	session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path.string()));
	session.mapClass<user_record>("auth_user");

	Wt::Dbo::Transaction t{session};
	auto dup           = std::make_unique<user_record>();
	dup->username      = "alice";
	dup->display_name  = "Alice Two";
	dup->password_hash = "";
	dup->role_name     = "admin";
	dup->created_at    = Wt::WDateTime::currentDateTime();
	session.add(std::move(dup));

	CHECK_THROWS_AS(session.flush(), Wt::Dbo::Exception);

	std::filesystem::remove(db_path);
}
