#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <functional>
#include <string>

#include "auth/role.hpp"
#include "auth/session_data.hpp"
#include "db/immediate_sqlite3.hpp"
#include "documents/document.hpp"
#include "documents/document_db.hpp"
#include "held_write.hpp"
#include "temp_path.hpp"

namespace
{
	auth::session_data signed_in_as(auth::role r)
	{
		auth::session_data s;
		s.logged_in    = true;
		s.user_id      = 1;
		s.user_role    = r;
		s.capabilities = auth::capabilities_for(r);
		return s;
	}

	documents::document_fields fields(long long heading, const std::string& title, documents::role_set roles)
	{
		return {.heading_id = heading, .title = title, .description = "", .roles = roles};
	}

	std::string db_path(const std::string& stem) { return test_support::unique_temp_path(stem).string() + ".sqlite3"; }

	constexpr auto students = documents::role_bit(auth::role::student);
	constexpr auto parents  = documents::role_bit(auth::role::parent);
} // namespace

TEST_CASE("may_open: each role opens a set holding only it, and not a set without it", "[documents]")
{
	for(const auto r: auth::all_roles)
	{
		INFO(auth::to_string(r));
		// The role alone: administer_site (a coach's or an admin's) is taken
		// away here so the set is what decides; the next case gives it back.
		auto plain = signed_in_as(r);
		plain.capabilities &= ~auth::to_set(auth::capability::administer_site);
		CHECK(documents::may_open(plain, documents::role_bit(r)));
		CHECK_FALSE(documents::may_open(plain, documents::role_set(0x1F & ~documents::role_bit(r))));
	}
}

TEST_CASE("may_open: a coach and an admin open a parents-only document through administer_site", "[documents]")
{
	CHECK(documents::may_open(signed_in_as(auth::role::coach), parents));
	CHECK(documents::may_open(signed_in_as(auth::role::admin), parents));
	CHECK_FALSE(documents::may_open(signed_in_as(auth::role::student), parents));
}

TEST_CASE("may_open: signed out opens nothing", "[documents]")
{
	auth::session_data out;
	CHECK_FALSE(documents::may_open(out, documents::role_set(0x1F)));
	auto stale      = signed_in_as(auth::role::admin);
	stale.logged_in = false;
	CHECK_FALSE(documents::may_open(stale, documents::role_set(0x1F)));
}

TEST_CASE("visible_to_line names the roles in order", "[documents]")
{
	CHECK(documents::visible_to_line(students | parents) == "Visible to: Students and Parents");
	CHECK(documents::visible_to_line(documents::role_set(0x1F)) ==
	      "Visible to: Students, Parents, Mentors, Coaches and Admins");
	CHECK(documents::visible_to_line(documents::role_bit(auth::role::admin) | documents::role_bit(auth::role::mentor)) ==
	      "Visible to: Mentors and Admins");
}

TEST_CASE("sentence_for says the plan's exact copy", "[documents]")
{
	using documents::document_error;
	CHECK(documents::sentence_for(document_error::not_found) == "That document no longer exists.");
	CHECK(documents::sentence_for(document_error::heading_not_found) == "That heading no longer exists.");
	CHECK(documents::sentence_for(document_error::heading_not_empty) == "Move or delete its documents first.");
	CHECK(documents::sentence_for(document_error::empty_title) == "Give the document a title.");
	CHECK(documents::sentence_for(document_error::no_roles) == "Choose at least one role.");
	CHECK(documents::sentence_for(document_error::file_failed) ==
	      "The document could not be saved just now, so nothing was added. Try again in a moment.");
	CHECK(documents::sentence_for(document_error::busy) ==
	      "That could not be done just now, so nothing changed. Try again in a moment.");
	CHECK(documents::heading_sentence_for(document_error::busy) ==
	      "That could not be done just now, so nothing changed. Try again in a moment.");
	CHECK(documents::heading_sentence_for(document_error::empty_title) == "Give the heading a title.");
	CHECK(documents::heading_sentence_for(document_error::heading_not_found) == "That heading no longer exists.");
}

TEST_CASE("headings are kept in position order, added last, renamed and moved", "[documents]")
{
	documents::document_db db{db_path("documents-headings")};
	const auto             a = db.add_heading("  Handbooks ");
	const auto             b = db.add_heading("Forms");
	const auto             c = db.add_heading("Logos");
	REQUIRE(a.has_value());
	REQUIRE(b.has_value());
	REQUIRE(c.has_value());

	auto hs = db.headings();
	REQUIRE(hs.size() == 3);
	CHECK(hs[0].title == "Handbooks");
	CHECK(hs[1].title == "Forms");
	CHECK(hs[2].title == "Logos");

	// Up from the first, and down from the last: no change, no error.
	CHECK(db.move_heading(*a, documents::move::up).has_value());
	CHECK(db.move_heading(*c, documents::move::down).has_value());
	hs = db.headings();
	CHECK(hs[0].id == *a);
	CHECK(hs[2].id == *c);

	REQUIRE(db.move_heading(*c, documents::move::up).has_value());
	hs = db.headings();
	CHECK(hs[0].id == *a);
	CHECK(hs[1].id == *c);
	CHECK(hs[2].id == *b);

	REQUIRE(db.move_heading(*a, documents::move::down).has_value());
	hs = db.headings();
	CHECK(hs[0].id == *c);
	CHECK(hs[1].id == *a);

	CHECK(db.rename_heading(*b, " Sign-up forms ").has_value());
	CHECK(db.headings()[2].title == "Sign-up forms");
	CHECK(db.rename_heading(*b, "  ").error() == documents::document_error::empty_title);
	CHECK(db.add_heading("").error() == documents::document_error::empty_title);
	CHECK(db.rename_heading(9999, "X").error() == documents::document_error::heading_not_found);
	CHECK(db.move_heading(9999, documents::move::up).error() == documents::document_error::heading_not_found);
}

TEST_CASE("documents are listed by heading position, then their own", "[documents]")
{
	documents::document_db db{db_path("documents-order")};
	const auto             first  = *db.add_heading("First");
	const auto             second = *db.add_heading("Second");

	const auto x = db.insert_document(fields(second, "X", students), "x.pdf", "pdf", 3, 7);
	const auto y = db.insert_document(fields(first, "Y", students), "y.pdf", "pdf", 4, 7);
	const auto z = db.insert_document(fields(first, "Z", parents), "z.pdf", "pdf", 5, 7);
	REQUIRE(x.has_value());
	REQUIRE(y.has_value());
	REQUIRE(z.has_value());

	auto docs = db.documents();
	REQUIRE(docs.size() == 3);
	CHECK(docs[0].id == *y);
	CHECK(docs[1].id == *z);
	CHECK(docs[2].id == *x);

	REQUIRE(db.move_heading(second, documents::move::up).has_value());
	docs = db.documents();
	CHECK(docs[0].id == *x);
	CHECK(docs[1].id == *y);

	// Within a heading; at an end, nothing changes.
	REQUIRE(db.move_document(*z, documents::move::up).has_value());
	CHECK(db.move_document(*z, documents::move::up).has_value());
	CHECK(db.move_document(*x, documents::move::down).has_value());
	docs = db.documents();
	CHECK(docs[0].id == *x);
	CHECK(docs[1].id == *z);
	CHECK(docs[2].id == *y);
	CHECK(db.move_document(9999, documents::move::up).error() == documents::document_error::not_found);

	const auto found = db.find(*x);
	REQUIRE(found.has_value());
	CHECK(found->title == "X");
	CHECK(found->display_name == "x.pdf");
	CHECK(found->kind == "pdf");
	CHECK(found->size_bytes == 3);
	CHECK(found->uploaded_by == 7);
	CHECK(found->heading_id == second);
	CHECK(found->uploaded_at.isValid());
	CHECK_FALSE(db.find(9999).has_value());
}

TEST_CASE("a heading with a document cannot be deleted; an empty one can", "[documents]")
{
	documents::document_db db{db_path("documents-delete-heading")};
	const auto             full  = *db.add_heading("Full");
	const auto             empty = *db.add_heading("Empty");
	REQUIRE(db.insert_document(fields(full, "Doc", students), "d.pdf", "pdf", 1, 1).has_value());

	CHECK(db.delete_heading(full).error() == documents::document_error::heading_not_empty);
	CHECK(db.headings().size() == 2);
	CHECK(db.delete_heading(empty).has_value());
	CHECK(db.headings().size() == 1);
	CHECK(db.delete_heading(empty).error() == documents::document_error::heading_not_found);
}

TEST_CASE("update_document trims, refuses, and lands last under a new heading", "[documents]")
{
	documents::document_db db{db_path("documents-update")};
	const auto             one = *db.add_heading("One");
	const auto             two = *db.add_heading("Two");
	const auto             a   = *db.insert_document(fields(one, "A", students), "a.pdf", "pdf", 1, 1);
	const auto             b   = *db.insert_document(fields(two, "B", students), "b.pdf", "pdf", 1, 1);
	const auto             c   = *db.insert_document(fields(two, "C", students), "c.pdf", "pdf", 1, 1);

	auto moved        = fields(two, "  A, renamed  ", parents);
	moved.description = "What it is.";
	REQUIRE(db.update_document(a, moved).has_value());
	const auto docs = db.documents();
	REQUIRE(docs.size() == 3);
	CHECK(docs[0].id == b);
	CHECK(docs[1].id == c);
	CHECK(docs[2].id == a);
	CHECK(docs[2].title == "A, renamed");
	CHECK(docs[2].description == "What it is.");
	CHECK(docs[2].roles == parents);

	CHECK(db.update_document(a, fields(two, "   ", parents)).error() == documents::document_error::empty_title);
	CHECK(db.update_document(a, fields(two, "A", 0)).error() == documents::document_error::no_roles);
	CHECK(db.update_document(a, fields(9999, "A", parents)).error() == documents::document_error::heading_not_found);
	CHECK(db.update_document(9999, fields(two, "A", parents)).error() == documents::document_error::not_found);
	// A refusal changes nothing.
	CHECK(db.find(a)->title == "A, renamed");

	CHECK(db.insert_document(fields(one, " ", students), "x.pdf", "pdf", 1, 1).error() ==
	      documents::document_error::empty_title);
	CHECK(db.insert_document(fields(one, "X", 0), "x.pdf", "pdf", 1, 1).error() == documents::document_error::no_roles);
	CHECK(db.insert_document(fields(9999, "X", students), "x.pdf", "pdf", 1, 1).error() ==
	      documents::document_error::heading_not_found);
	CHECK(db.documents().size() == 3);
}

TEST_CASE("a document's roles round-trip every subset", "[documents]")
{
	documents::document_db db{db_path("documents-roles")};
	const auto             h = *db.add_heading("H");
	for(documents::role_set roles = 1; roles < 32; ++roles)
	{
		INFO(int(roles));
		const auto id = db.insert_document(fields(h, "Doc", roles), "d.pdf", "pdf", 1, 1);
		REQUIRE(id.has_value());
		CHECK(db.find(*id)->roles == roles);
		REQUIRE(db.update_document(*id, fields(h, "Doc", documents::role_set(32 - roles))).has_value());
		CHECK(db.find(*id)->roles == documents::role_set(32 - roles));
	}
}

TEST_CASE("move_document waits out a short held write and succeeds", "[documents]")
{
	const auto             path = db_path("documents-move-held");
	documents::document_db db{path};
	const auto             h = *db.add_heading("H");
	const auto             a = *db.insert_document(fields(h, "A", students), "a.pdf", "pdf", 1, 1);
	const auto             b = *db.insert_document(fields(h, "B", students), "b.pdf", "pdf", 1, 1);

	std::expected<void, documents::document_error> result = std::unexpected{documents::document_error::busy};
	const auto outcome = run_under_held_write(path, [&] { result = db.move_document(b, documents::move::up); });
	INFO(outcome.what);
	CHECK_FALSE(outcome.threw);
	CHECK(result.has_value());
	const auto docs = db.documents();
	CHECK(docs[0].id == b);
	CHECK(docs[1].id == a);
}

TEST_CASE("a write leaves nothing dirty: another coach's later change survives this instance's next write",
          "[documents]")
{
	// Two coaches, each with their own long-lived document_db. A mutator kept
	// past a commit re-dirties the row afterwards, and this instance's next
	// transaction would write its stale copy again over the other coach's.
	const auto             path = db_path("documents-no-dirty-after-commit");
	documents::document_db first{path};
	const auto             h   = *first.add_heading("H");
	const auto             h2  = *first.add_heading("H2");
	const auto             doc = *first.insert_document(fields(h, "Original", students), "a.pdf", "pdf", 1, 1);
	const auto             other = *first.insert_document(fields(h, "Other", students), "b.pdf", "pdf", 1, 1);

	// Every method that changes an existing row, on the first instance. Any
	// one of them, kept dirty, would be flushed by the next, so each is
	// followed at once by the second coach's change and a write here.
	const auto second_then_write = [&](const std::function<void(documents::document_db&)>& change) {
		{
			documents::document_db second{path};
			change(second);
		}
		std::expected<long long, documents::document_error> added =
		  std::unexpected{documents::document_error::busy};
		CHECK_NOTHROW(added = first.add_heading("Later"));
		CHECK(added.has_value());
	};

	REQUIRE(first.rename_heading(h, "Renamed").has_value());
	second_then_write([&](auto& second) { REQUIRE(second.rename_heading(h, "Second's heading").has_value()); });

	REQUIRE(first.move_heading(h2, documents::move::up).has_value());
	second_then_write([&](auto& second) { REQUIRE(second.rename_heading(h2, "Second's H2").has_value()); });

	REQUIRE(first.move_document(other, documents::move::up).has_value());
	second_then_write(
	  [&](auto& second) { REQUIRE(second.update_document(other, fields(h, "Second's other", parents)).has_value()); });

	REQUIRE(first.update_document(doc, fields(h, "First coach", students)).has_value());

	// The second coach changes the same rows.
	{
		documents::document_db second{path};
		REQUIRE(second.update_document(doc, fields(h, "Second coach", parents)).has_value());
		REQUIRE(second.rename_heading(h, "Second's heading").has_value());
	}

	// Any write on the first instance.
	std::expected<long long, documents::document_error> added = std::unexpected{documents::document_error::busy};
	CHECK_NOTHROW(added = first.add_heading("Later"));
	CHECK(added.has_value());

	documents::document_db fresh{path};
	const auto             row = fresh.find(doc);
	REQUIRE(row.has_value());
	CHECK(row->title == "Second coach");
	CHECK(row->roles == parents);
	CHECK(fresh.find(other)->title == "Second's other");
	const auto heads = fresh.headings();
	CHECK(std::ranges::any_of(heads, [](const auto& e) { return e.title == "Second's heading"; }));
	CHECK(std::ranges::any_of(heads, [](const auto& e) { return e.title == "Second's H2"; }));
}
