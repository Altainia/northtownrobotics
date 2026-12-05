#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WDateTime.h>

#include <catch2/catch_test_macros.hpp>

#include <unistd.h>

#include <filesystem>
#include <memory>
#include <string>

#include "contact/contact_db.hpp"
#include "held_write.hpp"
#include "db/migrator.hpp"

namespace
{
	// A real file, unique to this process, removed on construction and on
	// destruction. The migration test needs one: it builds a database, closes
	// it, and opens it again with the code under test, which :memory: (private
	// to one connection) cannot do.
	class temp_db
	{
	public:
		explicit temp_db(const std::string& stem)
		: m_path{std::filesystem::temp_directory_path() /
		         (stem + "-" + std::to_string(::getpid()) + ".sqlite3")}
		{
			std::filesystem::remove(m_path);
		}
		~temp_db() { std::filesystem::remove(m_path); }

		temp_db(const temp_db&)            = delete;
		temp_db& operator=(const temp_db&) = delete;

		std::string path() const { return m_path.string(); }

	private:
		std::filesystem::path m_path;
	};

	contact_submission_entry message(const std::string& subject, int day)
	{
		contact_submission_entry e;
		e.name        = "Someone";
		e.email       = "s@example.com";
		e.subject     = subject;
		e.body        = "text";
		e.received_at = Wt::WDateTime{Wt::WDate{2026, 5, day}, Wt::WTime{9, 0}};
		return e;
	}

	// A raw count against whatever connection `path` names, so a test can see
	// rows the class has no accessor for.
	int count_of(const std::string& path, const std::string& sql)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           n = s.query<int>(sql).resultValue();
		t.commit();
		return n;
	}

	// The contact domain exactly as main left it before read marks: one
	// table, contact_submission, created by an empty migration list and so
	// stamped at the baseline. This is every deployed northtown.db.
	void build_version_1_database(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		s.mapClass<contact_submission_record>("contact_submission");
		db::migrator::run(s, "contact", {});

		Wt::Dbo::Transaction t{s};
		for(const auto* subject: {"First", "Second"})
		{
			auto r         = std::make_unique<contact_submission_record>();
			r->name        = "Existing";
			r->email       = "e@example.com";
			r->subject     = subject;
			r->body        = "kept";
			r->received_at = Wt::WDateTime{Wt::WDate{2026, 1, 1}, Wt::WTime{9, 0}};
			s.add(std::move(r));
		}
		t.commit();
	}

	int contact_version(const std::string& path)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           v = db::migrator::current_version(s, "contact");
		t.commit();
		return v;
	}
} // namespace

TEST_CASE("a submission round-trips")
{
	contact_db db{":memory:"};
	REQUIRE(db.submission_count() == 0);

	contact_submission_entry entry;
	entry.name        = "A. Parent";
	entry.email       = "parent@example.com";
	entry.subject     = "Joining the team";
	entry.body        = "How does my student join?";
	entry.received_at = Wt::WDateTime::currentDateTime();
	entry.source_ip   = "203.0.113.10";

	REQUIRE(db.record(entry) > 0);
	REQUIRE(db.submission_count() == 1);
}

TEST_CASE("submission text is stored verbatim, never interpreted")
{
	// Contact input is the only untrusted content in the system. It must reach
	// the database exactly as typed, so escaping is decided at render time
	// rather than guessed at write time.
	contact_db db{":memory:"};

	contact_submission_entry entry;
	entry.name        = "<script>alert('x')</script>";
	entry.email       = "attacker@example.com";
	entry.body        = "**not markdown** <img src=x onerror=alert(1)>";
	entry.received_at = Wt::WDateTime::currentDateTime();

	const auto id = db.record(entry);
	REQUIRE(id > 0);

	const auto stored = db.find(id);
	REQUIRE(stored.has_value());
	REQUIRE(stored->name == "<script>alert('x')</script>");
	REQUIRE(stored->body == "**not markdown** <img src=x onerror=alert(1)>");
}

TEST_CASE("submissions start unhandled")
{
	contact_db db{":memory:"};

	contact_submission_entry entry;
	entry.name        = "A. Parent";
	entry.email       = "parent@example.com";
	entry.body        = "Hello";
	entry.received_at = Wt::WDateTime::currentDateTime();

	const auto stored = db.find(db.record(entry));
	REQUIRE(stored.has_value());
	REQUIRE_FALSE(stored->handled);
}

TEST_CASE("the inbox lists submissions newest first", "[contact_db]")
{
	contact_db store{":memory:"};

	contact_submission_entry older;
	older.name        = "Older";
	older.email       = "a@example.com";
	older.subject     = "First";
	older.body        = "one";
	older.received_at = Wt::WDateTime{Wt::WDate{2026, 1, 1}, Wt::WTime{9, 0}};
	const auto older_id = store.record(older);

	contact_submission_entry newer;
	newer.name        = "Newer";
	newer.email       = "b@example.com";
	newer.subject     = "Second";
	newer.body        = "two";
	newer.received_at = Wt::WDateTime{Wt::WDate{2026, 2, 1}, Wt::WTime{9, 0}};
	const auto newer_id = store.record(newer);

	const auto all = store.list_submissions(false);
	REQUIRE(all.size() == 2);
	// Newest first: an inbox opened to answer today's mail should not have to
	// scroll past two years of it.
	CHECK(all[0].id == newer_id);
	CHECK(all[1].id == older_id);
	CHECK(all[0].subject == "Second");
}

TEST_CASE("marking a submission handled takes it out of the unhandled view", "[contact_db]")
{
	contact_db store{":memory:"};

	contact_submission_entry entry;
	entry.name        = "Someone";
	entry.email       = "s@example.com";
	entry.subject     = "Question";
	entry.body        = "text";
	entry.received_at = Wt::WDateTime{Wt::WDate{2026, 3, 1}, Wt::WTime{9, 0}};
	const auto id     = store.record(entry);

	CHECK(store.unhandled_count() == 1);
	CHECK(store.list_submissions(true).size() == 1);

	REQUIRE(store.set_handled(id, true));
	CHECK(store.unhandled_count() == 0);
	CHECK(store.list_submissions(true).empty());
	// Still there — marking handled is not deleting.
	CHECK(store.list_submissions(false).size() == 1);
	CHECK(store.find(id).value().handled);

	// And it goes back, because "handled" is a judgement someone can revise.
	REQUIRE(store.set_handled(id, false));
	CHECK(store.unhandled_count() == 1);
}

TEST_CASE("deleting a submission removes it entirely", "[contact_db]")
{
	contact_db store{":memory:"};

	contact_submission_entry entry;
	entry.name        = "Please Remove Me";
	entry.email       = "r@example.com";
	entry.subject     = "Takedown";
	entry.body        = "remove my message";
	entry.received_at = Wt::WDateTime{Wt::WDate{2026, 4, 1}, Wt::WTime{9, 0}};
	const auto id     = store.record(entry);

	REQUIRE(store.remove_submission(id));
	// A hard delete, for the same reason every other person-identifying record
	// on this site gets one: someone who wrote in asking to be removed should
	// not have their message retained.
	CHECK_FALSE(store.find(id).has_value());
	CHECK(store.submission_count() == 0);

	// A second delete is not an error worth throwing over, but it must report
	// that it did nothing.
	CHECK_FALSE(store.remove_submission(id));
}

TEST_CASE("mark_read is idempotent", "[contact_db][read]")
{
	temp_db    file{"contact-read-idempotent"};
	contact_db store{file.path()};
	const auto id = store.record(message("Question", 1));

	CHECK_FALSE(store.is_read_by(id, 1));
	store.mark_read(id, 1);
	store.mark_read(id, 1);
	CHECK(store.is_read_by(id, 1));
	CHECK(count_of(file.path(), "select count(*) from contact_read") == 1);
}

TEST_CASE("newest_new_for excludes handled messages, read or not", "[contact_db][read]")
{
	// Review focus 1: a message handled by someone who never read it must
	// drop out of everyone's count, including the handler's own.
	contact_db store{":memory:"};
	const auto a = store.record(message("A", 1));
	const auto b = store.record(message("B", 2));
	REQUIRE(store.set_handled(b, true));

	CHECK(store.new_count_for(1) == 1);
	REQUIRE(store.newest_new_for(1, 5).size() == 1);
	CHECK(store.newest_new_for(1, 5)[0].id == a);

	REQUIRE(store.set_handled(a, true));
	CHECK(store.new_count_for(1) == 0);
	CHECK(store.newest_new_for(1, 5).empty());
}

TEST_CASE("read marks are per user", "[contact_db][read]")
{
	contact_db store{":memory:"};
	const auto a = store.record(message("A", 1));

	store.mark_read(a, 1);
	CHECK(store.new_count_for(1) == 0);
	CHECK(store.new_count_for(2) == 1);
	CHECK(store.is_read_by(a, 1));
	CHECK_FALSE(store.is_read_by(a, 2));
}

TEST_CASE("newest_new_for is newest first, with each row's subject and arrival time", "[contact_db][read]")
{
	contact_db store{":memory:"};
	const auto older  = store.record(message("Older", 1));
	const auto newest = store.record(message("Newest", 20));
	const auto middle = store.record(message("Middle", 10));

	const auto list = store.newest_new_for(7, 5);
	REQUIRE(list.size() == 3);
	CHECK(list[0].id == newest);
	CHECK(list[1].id == middle);
	CHECK(list[2].id == older);
	CHECK(list[0].subject == "Newest");
	CHECK(list[0].received_at == Wt::WDateTime{Wt::WDate{2026, 5, 20}, Wt::WTime{9, 0}});
}

// The mail icon asks on every page: it takes the newest few, never every new
// message, and never a body (contact_notice has no field for one). The count
// beside it stays the uncapped new_count_for.
TEST_CASE("newest_new_for returns at most the limit, the newest ones, unread and unhandled only",
          "[contact_db][read]")
{
	contact_db             store{":memory:"};
	std::vector<long long> ids;
	for(int day = 1; day <= 8; ++day)
	{
		ids.push_back(store.record(message("Day " + std::to_string(day), day)));
	}
	// The newest is handled and the next is read: both drop out before the
	// limit is applied, not after.
	REQUIRE(store.set_handled(ids[7], true));
	store.mark_read(ids[6], 3);

	CHECK(store.new_count_for(3) == 6);
	const auto list = store.newest_new_for(3, 5);
	REQUIRE(list.size() == 5);
	CHECK(list[0].id == ids[5]);
	CHECK(list[4].id == ids[1]);
	CHECK(store.newest_new_for(3, 2).size() == 2);
}

TEST_CASE("deleting a submission deletes its read marks", "[contact_db][read]")
{
	temp_db    file{"contact-read-delete"};
	contact_db store{file.path()};
	const auto id   = store.record(message("Takedown", 1));
	const auto kept = store.record(message("Kept", 2));
	store.mark_read(id, 1);
	store.mark_read(id, 2);
	store.mark_read(kept, 1);

	REQUIRE(store.remove_submission(id));
	CHECK(count_of(file.path(),
	               "select count(*) from contact_read where submission_id = " + std::to_string(id)) == 0);
	// Only that submission's marks: another message's stay.
	CHECK(count_of(file.path(), "select count(*) from contact_read") == 1);
}

TEST_CASE("purge_reads_of removes one user's marks and nobody else's", "[contact_db][read]")
{
	temp_db    file{"contact-read-purge"};
	contact_db store{file.path()};
	const auto id = store.record(message("A", 1));
	store.mark_read(id, 1);
	store.mark_read(id, 2);

	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(file.path()));
		Wt::Dbo::Transaction t{s};
		contact_db::purge_reads_of(1, s);
		t.commit();
	}
	CHECK_FALSE(store.is_read_by(id, 1));
	CHECK(store.is_read_by(id, 2));
}

TEST_CASE("the contact domain migrates 1 -> 2 in place", "[contact_db][migration]")
{
	// Review focus 2: an existing database, contact at version 1 with real
	// submissions in it -- every deployed northtown.db.
	temp_db file{"contact-migrate-1-2"};
	build_version_1_database(file.path());
	REQUIRE(contact_version(file.path()) == 1);
	REQUIRE(count_of(file.path(),
	                 "select count(*) from sqlite_master where type = 'table' and name = 'contact_read'") == 0);

	{
		contact_db store{file.path()};
		CHECK(store.submission_count() == 2);
		const auto all = store.list_submissions(false);
		REQUIRE(all.size() == 2);
		// The new table works on the upgraded database, unique index included.
		store.mark_read(all[0].id, 1);
		store.mark_read(all[0].id, 1);
		CHECK(store.new_count_for(1) == 1);
	}
	CHECK(contact_version(file.path()) == 2);
	CHECK(count_of(file.path(),
	               "select count(*) from sqlite_master where type = 'table' and name = 'contact_read'") == 1);
	CHECK(count_of(file.path(), "select count(*) from contact_read") == 1);

	// A second open does nothing and throws nothing.
	{
		contact_db store{file.path()};
		CHECK(store.submission_count() == 2);
	}
	CHECK(contact_version(file.path()) == 2);
	CHECK(count_of(file.path(), "select count(*) from contact_read") == 1);
}

TEST_CASE("a fresh contact database is created at version 2 with contact_read", "[contact_db][migration]")
{
	temp_db file{"contact-fresh-v2"};
	{
		contact_db store{file.path()};
	}
	CHECK(contact_version(file.path()) == 2);
	CHECK(count_of(file.path(),
	               "select count(*) from sqlite_master where type = 'table' and name = 'contact_read'") == 1);
	CHECK(count_of(file.path(), "select count(*) from sqlite_master where type = 'index' "
	                            "and name = 'idx_contact_read_user_submission'") == 1);
}

// set_handled and remove_submission find the row and then write it. Under a
// deferred BEGIN, with another session's write in progress, the write got
// SQLITE_BUSY at once (tests/held_write.hpp); they take the lock first.
TEST_CASE("handling or deleting a message waits for another session's write", "[contact_db]")
{
	temp_db file{"ntr-test-contact-held-write"};
	long long handled_id = 0;
	long long removed_id = 0;
	{
		contact_db seed{file.path()};
		contact_submission_entry entry;
		entry.name        = "Waiting";
		entry.email       = "w@example.com";
		entry.subject     = "Held";
		entry.body        = "body";
		entry.received_at = Wt::WDateTime{Wt::WDate{2026, 4, 1}, Wt::WTime{9, 0}};
		handled_id        = seed.record(entry);
		removed_id        = seed.record(entry);
	}

	contact_db store{file.path()};
	bool       handled = false;
	const auto first   = run_under_held_write(file.path(), [&] { handled = store.set_handled(handled_id, true); });
	INFO("set_handled: " << first.what);
	CHECK_FALSE(first.threw);
	CHECK(handled);
	CHECK(store.find(handled_id)->handled);

	bool       removed = false;
	const auto second  = run_under_held_write(file.path(), [&] { removed = store.remove_submission(removed_id); });
	INFO("remove_submission: " << second.what);
	CHECK_FALSE(second.threw);
	CHECK(removed);
	CHECK_FALSE(store.find(removed_id).has_value());
}
