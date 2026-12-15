#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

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

	std::string db_path(const std::string& stem)
	{
		return test_support::unique_temp_path(stem).string() + ".sqlite3";
	}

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
	CHECK(documents::visible_to_line(documents::role_bit(auth::role::admin) |
	                                 documents::role_bit(auth::role::mentor)) == "Visible to: Mentors and Admins");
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
	CHECK(documents::sentence_for(document_error::failed) == "That could not be done, so nothing changed.");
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

TEST_CASE("move_heading_to places a heading among the headings as drawn, documents and all", "[documents]")
{
	documents::document_db db{db_path("documents-heading-to")};
	const auto             a   = *db.add_heading("A");
	const auto             b   = *db.add_heading("B");
	const auto             c   = *db.add_heading("C");
	const auto             a1  = *db.insert_document(fields(a, "a1", students), "a.pdf", "pdf", 1, 1);
	const auto             ids = [&] {
    std::vector<long long> out;
    for(const auto& h: db.headings())
    {
      out.push_back(h.id);
    }
    return out;
	};
	const auto drawn = documents::list_stamp({a, b, c});

	// A to the end (index counted with it taken out: B, C, then A).
	const auto moved = db.move_heading_to(a, 2, drawn);
	REQUIRE(moved.has_value());
	CHECK(*moved);
	CHECK(ids() == std::vector<long long>{b, c, a});
	// Its document went with it.
	CHECK(db.find(a1)->heading_id == a);
	CHECK(db.documents().back().id == a1);

	// Dropped back where it was: nothing written, answered false.
	const auto same = db.move_heading_to(c, 1, documents::list_stamp({b, c, a}));
	REQUIRE(same.has_value());
	CHECK_FALSE(*same);
	CHECK(ids() == std::vector<long long>{b, c, a});

	// To the top.
	REQUIRE(db.move_heading_to(a, 0, documents::list_stamp({b, c, a})).has_value());
	CHECK(ids() == std::vector<long long>{a, b, c});

	CHECK(db.move_heading_to(9999, 0, drawn).error() == documents::document_error::heading_not_found);
	// Not what the screen writes.
	CHECK(db.move_heading_to(a, 0, "1,,2").error() == documents::document_error::list_changed);
	// Past the end of the list as drawn.
	CHECK(db.move_heading_to(a, 3, drawn).error() == documents::document_error::list_changed);
}

TEST_CASE("move_heading_to is refused only when the place drawn is gone", "[documents]")
{
	documents::document_db db{db_path("documents-heading-to-stale")};
	const auto             a     = *db.add_heading("A");
	const auto             b     = *db.add_heading("B");
	const auto             c     = *db.add_heading("C");
	const auto             drawn = documents::list_stamp({a, b, c});
	const auto             ids   = [&] {
    std::vector<long long> out;
    for(const auto& h: db.headings())
    {
      out.push_back(h.id);
    }
    return out;
	};

	// A heading added since refuses nothing: C goes between A and B.
	const auto d = *db.add_heading("D");
	REQUIRE(db.move_heading_to(c, 1, drawn).has_value());
	CHECK(ids() == std::vector<long long>{a, c, b, d});

	// B, drawn after the place, deleted since: refused, nothing moved.
	REQUIRE(db.delete_heading(b).has_value());
	const auto stale = db.move_heading_to(c, 1, drawn);
	REQUIRE_FALSE(stale.has_value());
	CHECK(stale.error() == documents::document_error::list_changed);
	CHECK(ids() == std::vector<long long>{a, c, d});

	// The neighbours either side now swapped: refused.
	REQUIRE(db.move_heading_to(d, 0, documents::list_stamp({a, c, d})).has_value());
	CHECK(ids() == std::vector<long long>{d, a, c});
	CHECK(db.move_heading_to(c, 1, documents::list_stamp({a, d, c})).error() ==
	      documents::document_error::list_changed);
	CHECK(ids() == std::vector<long long>{d, a, c});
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

	// Within a heading; at the very top and the very bottom, nothing changes.
	REQUIRE(db.move_document(*z, documents::move::up).has_value());
	CHECK(db.move_document(*x, documents::move::up).has_value());
	CHECK(db.move_document(*y, documents::move::down).has_value());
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
	CHECK(db.insert_document(fields(one, "X", 0), "x.pdf", "pdf", 1, 1).error() ==
	      documents::document_error::no_roles);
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

namespace
{
	// Each document's (heading, id, position), in the order documents() lists them.
	std::vector<std::tuple<long long, long long, int>> placed(documents::document_db& db)
	{
		std::vector<std::tuple<long long, long long, int>> out;
		for(const auto& d: db.documents())
		{
			out.emplace_back(d.heading_id, d.id, d.position);
		}
		return out;
	}
} // namespace

TEST_CASE("move_document to a heading and place: within one, to another, into an empty one, both renumbered",
          "[documents]")
{
	documents::document_db db{db_path("documents-move-to")};
	const auto             a  = *db.add_heading("A");
	const auto             b  = *db.add_heading("B");
	const auto             c  = *db.add_heading("C");
	const auto             a1 = *db.insert_document(fields(a, "a1", students), "a.pdf", "pdf", 1, 1);
	const auto             a2 = *db.insert_document(fields(a, "a2", students), "a.pdf", "pdf", 1, 1);
	const auto             a3 = *db.insert_document(fields(a, "a3", students), "a.pdf", "pdf", 1, 1);
	const auto             b1 = *db.insert_document(fields(b, "b1", students), "b.pdf", "pdf", 1, 1);
	const auto             b2 = *db.insert_document(fields(b, "b2", students), "b.pdf", "pdf", 1, 1);

	using row = std::tuple<long long, long long, int>;
	// Within its heading: the place is counted with it taken out.
	REQUIRE(db.move_document(a1, a, 2).has_value());
	CHECK(placed(db) == std::vector<row>{{a, a2, 1}, {a, a3, 2}, {a, a1, 3}, {b, b1, 1}, {b, b2, 2}});

	// To another heading: both renumbered from 1.
	REQUIRE(db.move_document(a3, b, 1).has_value());
	CHECK(placed(db) == std::vector<row>{{a, a2, 1}, {a, a1, 2}, {b, b1, 1}, {b, a3, 2}, {b, b2, 3}});

	// Into an empty heading.
	REQUIRE(db.move_document(b2, c, 0).has_value());
	CHECK(placed(db) == std::vector<row>{{a, a2, 1}, {a, a1, 2}, {b, b1, 1}, {b, a3, 2}, {c, b2, 1}});

	// A place past the end is the end, one before the start the start.
	REQUIRE(db.move_document(a2, b, 99).has_value());
	REQUIRE(db.move_document(b2, b, -3).has_value());
	CHECK(placed(db) == std::vector<row>{{a, a1, 1}, {b, b2, 1}, {b, b1, 2}, {b, a3, 3}, {b, a2, 4}});

	CHECK(db.move_document(9999, a, 0).error() == documents::document_error::not_found);
	CHECK(db.move_document(a1, 9999, 0).error() == documents::document_error::heading_not_found);
	CHECK(placed(db) == std::vector<row>{{a, a1, 1}, {b, b2, 1}, {b, b1, 2}, {b, a3, 3}, {b, a2, 4}});
}

TEST_CASE("a move checked against its lists is refused only when the source or target list changed", "[documents]")
{
	documents::document_db db{db_path("documents-move-stamped")};
	const auto             a     = *db.add_heading("A");
	const auto             b     = *db.add_heading("B");
	const auto             other = *db.add_heading("Other");
	const auto             a1    = *db.insert_document(fields(a, "a1", students), "a.pdf", "pdf", 1, 1);
	const auto             a2    = *db.insert_document(fields(a, "a2", students), "a.pdf", "pdf", 1, 1);
	const auto             b1    = *db.insert_document(fields(b, "b1", students), "b.pdf", "pdf", 1, 1);

	CHECK(documents::list_stamp({}) == "");
	CHECK(documents::list_stamp({a1, a2}) == std::to_string(a1) + "," + std::to_string(a2));
	const auto stamp_a = documents::list_stamp({a1, a2});
	const auto stamp_b = documents::list_stamp({b1});

	// An unrelated heading's change refuses nothing.
	REQUIRE(db.insert_document(fields(other, "o1", students), "o.pdf", "pdf", 1, 1).has_value());
	REQUIRE(db.move_document(a1, b, 1, documents::list_stamps{.source = stamp_a, .target = stamp_b}).has_value());
	CHECK(placed(db)[1] == std::tuple<long long, long long, int>{b, b1, 1});
	CHECK(placed(db)[2] == std::tuple<long long, long long, int>{b, a1, 2});

	// The source changed since: refused, nothing moved.
	const auto now_b = documents::list_stamp({b1, a1});
	const auto stale = db.move_document(a2, b, 0, documents::list_stamps{.source = stamp_a, .target = now_b});
	REQUIRE_FALSE(stale.has_value());
	CHECK(stale.error() == documents::document_error::list_changed);
	CHECK(documents::sentence_for(documents::document_error::list_changed) ==
	      "This list changed since it was shown. Nothing was moved.");

	// The target changed since: refused.
	const auto now_a = documents::list_stamp({a2});
	CHECK(db.move_document(a2, b, 0, documents::list_stamps{.source = now_a, .target = stamp_b}).error() ==
	      documents::document_error::list_changed);
	CHECK(placed(db)[0] == std::tuple<long long, long long, int>{a, a2, 1});

	// Within one heading, its one stamp is the source's and the target's.
	REQUIRE(db.move_document(b1, b, 1, documents::list_stamps{.source = now_b, .target = now_b}).has_value());
	CHECK(placed(db)[1] == std::tuple<long long, long long, int>{b, a1, 1});
}

TEST_CASE("Move up from a heading's first document ends the heading above; Move down from its last starts the one "
          "below, empty headings included",
          "[documents]")
{
	documents::document_db db{db_path("documents-move-across")};
	const auto             a  = *db.add_heading("A");
	const auto             e  = *db.add_heading("Empty");
	const auto             b  = *db.add_heading("B");
	const auto             a1 = *db.insert_document(fields(a, "a1", students), "a.pdf", "pdf", 1, 1);
	const auto             a2 = *db.insert_document(fields(a, "a2", students), "a.pdf", "pdf", 1, 1);
	const auto             b1 = *db.insert_document(fields(b, "b1", students), "b.pdf", "pdf", 1, 1);

	using row = std::tuple<long long, long long, int>;
	// Down from A's last: into the empty heading below it.
	REQUIRE(db.move_document(a2, documents::move::down).has_value());
	CHECK(placed(db) == std::vector<row>{{a, a1, 1}, {e, a2, 1}, {b, b1, 1}});
	// Down again: the start of B.
	REQUIRE(db.move_document(a2, documents::move::down).has_value());
	CHECK(placed(db) == std::vector<row>{{a, a1, 1}, {b, a2, 1}, {b, b1, 2}});
	// Up from B's first: the end of the heading above, empty or not.
	REQUIRE(db.move_document(a2, documents::move::up).has_value());
	REQUIRE(db.move_document(a2, documents::move::up).has_value());
	CHECK(placed(db) == std::vector<row>{{a, a1, 1}, {a, a2, 2}, {b, b1, 1}});
	// The very top and the very bottom stay.
	REQUIRE(db.move_document(a1, documents::move::up).has_value());
	REQUIRE(db.move_document(b1, documents::move::down).has_value());
	CHECK(placed(db) == std::vector<row>{{a, a1, 1}, {a, a2, 2}, {b, b1, 1}});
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
	const auto             h     = *first.add_heading("H");
	const auto             h2    = *first.add_heading("H2");
	const auto             doc   = *first.insert_document(fields(h, "Original", students), "a.pdf", "pdf", 1, 1);
	const auto             other = *first.insert_document(fields(h, "Other", students), "b.pdf", "pdf", 1, 1);

	// Every method that changes an existing row, on the first instance. Any
	// one of them, kept dirty, would be flushed by the next, so each is
	// followed at once by the second coach's change and a write here.
	const auto second_then_write = [&](const std::function<void(documents::document_db&)>& change) {
		{
			documents::document_db second{path};
			change(second);
		}
		std::expected<long long, documents::document_error> added = std::unexpected{documents::document_error::busy};
		CHECK_NOTHROW(added = first.add_heading("Later"));
		CHECK(added.has_value());
	};

	REQUIRE(first.rename_heading(h, "Renamed").has_value());
	second_then_write([&](auto& second) { REQUIRE(second.rename_heading(h, "Second's heading").has_value()); });

	REQUIRE(first.move_heading(h2, documents::move::up).has_value());
	second_then_write([&](auto& second) { REQUIRE(second.rename_heading(h2, "Second's H2").has_value()); });

	REQUIRE(first.move_document(other, documents::move::up).has_value());
	second_then_write([&](auto& second) {
		REQUIRE(second.update_document(other, fields(h, "Second's other", parents)).has_value());
	});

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

namespace
{
	// A write whose COMMIT cannot get the lock: another connection holds a
	// read past db::busy_timeout_ms, so every statement of the write runs
	// (the session has flushed it) and only the COMMIT fails. The write must
	// answer busy without throwing, be applied by no later transaction of
	// this instance's (its next read flushes whatever the session still
	// queues, and would end the session with SQLITE_BUSY or land the write
	// reported as failed), and leave the instance usable.
	template<class Write>
	void check_refused_at_commit(const std::string& path, documents::document_db& db, Write&& write,
	                             const std::function<void(documents::document_db&)>& unchanged)
	{
		std::optional<documents::document_error> error;
		bool                                     answered = false;
		const auto                               outcome  = run_under_held_read(
      path,
      [&] {
        const auto result = write();
        answered          = true;
        if(!result)
        {
          error = result.error();
        }
      },
      std::chrono::milliseconds{db::busy_timeout_ms + 1000});
		INFO(outcome.what);
		CHECK_FALSE(outcome.threw);
		CHECK(answered);
		CHECK(error == documents::document_error::busy);

		// This instance's next reads: no throw, and the old state.
		CHECK_NOTHROW(db.headings());
		CHECK_NOTHROW(db.documents());
		unchanged(db);
		{
			documents::document_db fresh{path};
			unchanged(fresh);
		}
		// And its next write does not carry the refused one with it.
		std::expected<long long, documents::document_error> later = std::unexpected{documents::document_error::busy};
		CHECK_NOTHROW(later = db.add_heading("Later"));
		CHECK(later.has_value());
		documents::document_db fresh{path};
		unchanged(fresh);
	}

	bool has_heading(documents::document_db& db, const std::string& title)
	{
		return std::ranges::any_of(db.headings(), [&](const auto& h) { return h.title == title; });
	}
} // namespace

TEST_CASE("update_document refused at commit answers busy and is never applied later", "[documents]")
{
	const auto             path = db_path("documents-commit-update");
	documents::document_db db{path};
	const auto             h   = *db.add_heading("H");
	const auto             doc = *db.insert_document(fields(h, "Original", students), "a.pdf", "pdf", 1, 1);
	check_refused_at_commit(
	  path, db, [&] { return db.update_document(doc, fields(h, "Changed", parents)); },
	  [&](documents::document_db& d) {
		  const auto row = d.find(doc);
		  REQUIRE(row.has_value());
		  CHECK(row->title == "Original");
		  CHECK(row->roles == students);
	  });
}

TEST_CASE("rename_heading refused at commit answers busy and is never applied later", "[documents]")
{
	const auto             path = db_path("documents-commit-rename");
	documents::document_db db{path};
	const auto             h = *db.add_heading("Original");
	check_refused_at_commit(
	  path, db, [&] { return db.rename_heading(h, "Changed"); },
	  [&](documents::document_db& d) {
		  CHECK(has_heading(d, "Original"));
		  CHECK_FALSE(has_heading(d, "Changed"));
	  });
}

TEST_CASE("move_heading refused at commit answers busy and is never applied later", "[documents]")
{
	const auto             path = db_path("documents-commit-move-heading");
	documents::document_db db{path};
	const auto             a = *db.add_heading("A");
	const auto             b = *db.add_heading("B");
	check_refused_at_commit(
	  path, db, [&] { return db.move_heading(b, documents::move::up); },
	  [&](documents::document_db& d) {
		  const auto heads = d.headings();
		  REQUIRE(heads.size() >= 2);
		  CHECK(heads[0].id == a);
		  CHECK(heads[1].id == b);
	  });
}

TEST_CASE("move_heading_to refused at commit answers busy and is never applied later", "[documents]")
{
	const auto             path = db_path("documents-commit-move-heading-to");
	documents::document_db db{path};
	const auto             a = *db.add_heading("A");
	const auto             b = *db.add_heading("B");
	check_refused_at_commit(
	  path, db, [&] { return db.move_heading_to(b, 0, documents::list_stamp({a, b})); },
	  [&](documents::document_db& d) {
		  const auto heads = d.headings();
		  REQUIRE(heads.size() >= 2);
		  CHECK(heads[0].id == a);
		  CHECK(heads[1].id == b);
	  });
}

TEST_CASE("delete_heading refused at commit answers busy and is never applied later", "[documents]")
{
	const auto             path = db_path("documents-commit-delete-heading");
	documents::document_db db{path};
	db.add_heading("Kept");
	const auto h = *db.add_heading("Empty");
	check_refused_at_commit(
	  path, db, [&] { return db.delete_heading(h); },
	  [&](documents::document_db& d) { CHECK(has_heading(d, "Empty")); });
}

TEST_CASE("move_document refused at commit answers busy and is never applied later", "[documents]")
{
	const auto             path = db_path("documents-commit-move-document");
	documents::document_db db{path};
	const auto             h = *db.add_heading("H");
	const auto             a = *db.insert_document(fields(h, "A", students), "a.pdf", "pdf", 1, 1);
	const auto             b = *db.insert_document(fields(h, "B", students), "b.pdf", "pdf", 1, 1);
	check_refused_at_commit(
	  path, db, [&] { return db.move_document(b, documents::move::up); },
	  [&](documents::document_db& d) {
		  const auto docs = d.documents();
		  REQUIRE(docs.size() == 2);
		  CHECK(docs[0].id == a);
		  CHECK(docs[1].id == b);
	  });
}

TEST_CASE("add_heading refused at commit answers busy and is never applied later", "[documents]")
{
	const auto             path = db_path("documents-commit-add-heading");
	documents::document_db db{path};
	db.add_heading("H");
	check_refused_at_commit(
	  path, db, [&] { return db.add_heading("Added"); },
	  [&](documents::document_db& d) { CHECK_FALSE(has_heading(d, "Added")); });
}

TEST_CASE("insert_document refused at commit answers busy and is never applied later", "[documents]")
{
	const auto             path = db_path("documents-commit-insert");
	documents::document_db db{path};
	const auto             h = *db.add_heading("H");
	check_refused_at_commit(
	  path, db, [&] { return db.insert_document(fields(h, "Added", students), "a.pdf", "pdf", 1, 1); },
	  [&](documents::document_db& d) { CHECK(d.documents().empty()); });
}

TEST_CASE("a write failing for anything but the lock answers failed, not busy, and throws nothing", "[documents]")
{
	const auto             path = db_path("documents-write-fault");
	documents::document_db db{path};
	const auto             h = *db.add_heading("H");
	{
		// Another connection takes the documents table away: the write's
		// read is a "no such table", a fault that is not the lock.
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{other};
		other.execute("alter table \"document\" rename to document_gone");
		t.commit();
	}
	std::expected<void, documents::document_error> result;
	CHECK_NOTHROW(result = db.move_document(1, documents::move::up));
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == documents::document_error::failed);
	CHECK_NOTHROW(db.rename_heading(h, "Still usable"));
	CHECK(db.headings().front().title == "Still usable");
}
