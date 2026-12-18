#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "auth/role.hpp"
#include "auth/session_data.hpp"
#include "db/immediate_sqlite3.hpp"
#include "documents/document.hpp"
#include "documents/document_db.hpp"
#include "held_write.hpp"
#include "media/file_types.hpp"
#include "documents/link_address.hpp"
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

	Wt::WDateTime now()
	{
		return Wt::WDateTime::currentDateTime();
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
	REQUIRE(db.update_document(a, moved, 1, now()).has_value());
	const auto docs = db.documents();
	REQUIRE(docs.size() == 3);
	CHECK(docs[0].id == b);
	CHECK(docs[1].id == c);
	CHECK(docs[2].id == a);
	CHECK(docs[2].title == "A, renamed");
	CHECK(docs[2].description == "What it is.");
	CHECK(docs[2].roles == parents);

	CHECK(db.update_document(a, fields(two, "   ", parents), 1, now()).error() ==
	      documents::document_error::empty_title);
	CHECK(db.update_document(a, fields(two, "A", 0), 1, now()).error() == documents::document_error::no_roles);
	CHECK(db.update_document(a, fields(9999, "A", parents), 1, now()).error() ==
	      documents::document_error::heading_not_found);
	CHECK(db.update_document(9999, fields(two, "A", parents), 1, now()).error() ==
	      documents::document_error::not_found);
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
		REQUIRE(db.update_document(*id, fields(h, "Doc", documents::role_set(32 - roles)), 1, now()).has_value());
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
		REQUIRE(second.update_document(other, fields(h, "Second's other", parents), 1, now()).has_value());
	});

	REQUIRE(first.update_document(doc, fields(h, "First coach", students), 1, now()).has_value());

	// The second coach changes the same rows.
	{
		documents::document_db second{path};
		REQUIRE(second.update_document(doc, fields(h, "Second coach", parents), 1, now()).has_value());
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
	  path, db, [&] { return db.update_document(doc, fields(h, "Changed", parents), 1, now()); },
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

namespace
{
	// Whole seconds, so a stored and read-back time compares equal.
	Wt::WDateTime at_day(int day, int hour = 12)
	{
		return Wt::WDateTime{Wt::WDate{2027, 3, day}, Wt::WTime{hour, 0}};
	}

	constexpr auto mentors = documents::role_bit(auth::role::mentor);

	// The role rows of document `doc`, by role.
	std::vector<documents::highlight_role_entry> rows_of(documents::document_db& db, long long doc)
	{
		std::vector<documents::highlight_role_entry> out;
		for(const auto& r: db.highlight_roles())
		{
			if(r.document_id == doc)
			{
				out.push_back(r);
			}
		}
		std::ranges::sort(out, {}, &documents::highlight_role_entry::role);
		return out;
	}

	struct highlight_fixture
	{
		documents::document_db db;
		long long              heading{0};
		long long              doc{0};

		explicit highlight_fixture(const std::string& stem, documents::role_set roles):
		  db{db_path(stem)},
		  heading{*db.add_heading("H")},
		  doc{*db.insert_document(fields(heading, "Travel form", roles), "t.pdf", "pdf", 1, 1)}
		{
		}
	};
} // namespace

TEST_CASE("document_db: becoming highlighted writes one role row per ticked role", "[documents][highlight]")
{
	highlight_fixture f{"documents-highlight-begin", students | parents};
	const auto        until = at_day(20);
	REQUIRE(f.db.set_highlight(f.doc, until, 7, at_day(1)).has_value());

	const auto d = f.db.find(f.doc);
	REQUIRE(d.has_value());
	CHECK(d->highlighted_at == at_day(1));
	CHECK(d->highlight_until == until);

	const auto rows = rows_of(f.db, f.doc);
	REQUIRE(rows.size() == 2);
	CHECK(rows[0].role == auth::role::student);
	CHECK(rows[1].role == auth::role::parent);
	for(const auto& r: rows)
	{
		CHECK(r.since == at_day(1));
		CHECK(r.by_user_id == 7);
	}

	CHECK(f.db.set_highlight(9999, std::nullopt, 7, at_day(1)).error() == documents::document_error::not_found);
	CHECK(f.db.stop_highlight(9999).error() == documents::document_error::not_found);
}

TEST_CASE("document_db: a highlight saved again while highlighted changes only its end", "[documents][highlight]")
{
	highlight_fixture f{"documents-highlight-again", students};
	REQUIRE(f.db.set_highlight(f.doc, std::nullopt, 7, at_day(1)).has_value());
	REQUIRE(f.db.set_highlight(f.doc, at_day(25), 8, at_day(3)).has_value());

	const auto d = f.db.find(f.doc);
	CHECK(d->highlighted_at == at_day(1));
	CHECK(d->highlight_until == at_day(25));
	const auto rows = rows_of(f.db, f.doc);
	REQUIRE(rows.size() == 1);
	CHECK(rows[0].since == at_day(1));
	CHECK(rows[0].by_user_id == 7);

	// Back to indefinitely.
	REQUIRE(f.db.set_highlight(f.doc, std::nullopt, 8, at_day(4)).has_value());
	CHECK_FALSE(f.db.find(f.doc)->highlight_until.isValid());
	CHECK(f.db.find(f.doc)->highlighted_at == at_day(1));
}

TEST_CASE("document_db: a highlight saved after the last one ended starts afresh", "[documents][highlight]")
{
	highlight_fixture f{"documents-highlight-afresh", students | parents};
	REQUIRE(f.db.set_highlight(f.doc, at_day(5), 7, at_day(1)).has_value());
	// The roles changed while it was not highlighted: no rows for that.
	auto edited = fields(f.heading, "Travel form", students);
	REQUIRE(f.db.update_document(f.doc, edited, 9, at_day(6)).has_value());
	CHECK(rows_of(f.db, f.doc).size() == 2);

	REQUIRE(f.db.set_highlight(f.doc, std::nullopt, 8, at_day(10)).has_value());
	const auto d = f.db.find(f.doc);
	CHECK(d->highlighted_at == at_day(10));
	CHECK_FALSE(d->highlight_until.isValid());
	const auto rows = rows_of(f.db, f.doc);
	REQUIRE(rows.size() == 1);
	CHECK(rows[0].role == auth::role::student);
	CHECK(rows[0].since == at_day(10));
	CHECK(rows[0].by_user_id == 8);
}

TEST_CASE("document_db: stop_highlight clears the highlight and its role rows", "[documents][highlight]")
{
	highlight_fixture f{"documents-highlight-stop", students | parents};
	REQUIRE(f.db.set_highlight(f.doc, at_day(20), 7, at_day(1)).has_value());
	REQUIRE(f.db.stop_highlight(f.doc).has_value());
	const auto d = f.db.find(f.doc);
	CHECK_FALSE(d->highlighted_at.isValid());
	CHECK_FALSE(d->highlight_until.isValid());
	CHECK(rows_of(f.db, f.doc).empty());
}

TEST_CASE("document_db: a role change while highlighted adds and removes only those roles' rows",
          "[documents][highlight]")
{
	highlight_fixture f{"documents-highlight-roles", students | parents};
	REQUIRE(f.db.set_highlight(f.doc, std::nullopt, 7, at_day(1)).has_value());

	// Parents unticked, Mentors ticked, Students kept.
	REQUIRE(
	  f.db.update_document(f.doc, fields(f.heading, "Travel form", students | mentors), 9, at_day(4)).has_value());
	const auto rows = rows_of(f.db, f.doc);
	REQUIRE(rows.size() == 2);
	CHECK(rows[0].role == auth::role::student);
	CHECK(rows[0].since == at_day(1));
	CHECK(rows[0].by_user_id == 7);
	CHECK(rows[1].role == auth::role::mentor);
	CHECK(rows[1].since == at_day(4));
	CHECK(rows[1].by_user_id == 9);
	CHECK(f.db.find(f.doc)->highlighted_at == at_day(1));

	// Ticked again later: reaches parents afresh.
	REQUIRE(f.db.update_document(f.doc, fields(f.heading, "Travel form", students | mentors | parents), 9, at_day(6))
	          .has_value());
	const auto again = rows_of(f.db, f.doc);
	REQUIRE(again.size() == 3);
	CHECK(again[1].role == auth::role::parent);
	CHECK(again[1].since == at_day(6));
}

TEST_CASE("document_db: a role change on a document not highlighted writes no role rows", "[documents][highlight]")
{
	highlight_fixture f{"documents-highlight-plain-roles", students};
	REQUIRE(
	  f.db.update_document(f.doc, fields(f.heading, "Travel form", students | parents), 9, at_day(4)).has_value());
	CHECK(f.db.highlight_roles().empty());
	CHECK_FALSE(f.db.find(f.doc)->highlighted_at.isValid());
}

TEST_CASE("document_db: removing a document removes its role rows", "[documents][highlight]")
{
	highlight_fixture f{"documents-highlight-remove", students | parents};
	const auto        other = *f.db.insert_document(fields(f.heading, "Other", students), "o.pdf", "pdf", 1, 1);
	REQUIRE(f.db.set_highlight(f.doc, std::nullopt, 7, at_day(1)).has_value());
	REQUIRE(f.db.set_highlight(other, std::nullopt, 7, at_day(1)).has_value());
	REQUIRE(f.db.remove_row(f.doc).has_value());
	CHECK(rows_of(f.db, f.doc).empty());
	CHECK(rows_of(f.db, other).size() == 1);
}

TEST_CASE("document_db: mark_seen and seen_at round-trip and overwrite", "[documents][highlight]")
{
	documents::document_db db{db_path("documents-seen")};
	CHECK_FALSE(db.seen_at(5).has_value());
	CHECK(db.mark_seen(5, at_day(1)));
	CHECK(db.seen_at(5) == at_day(1));
	CHECK(db.mark_seen(5, at_day(3)));
	CHECK(db.seen_at(5) == at_day(3));
	CHECK(db.mark_seen(6, at_day(2)));
	CHECK(db.seen_at(5) == at_day(3));
	CHECK(db.seen_at(6) == at_day(2));
}

TEST_CASE("document_db: mark_seen answers false on a failure and throws nothing", "[documents][highlight]")
{
	const auto             path = db_path("documents-seen-fault");
	documents::document_db db{path};
	{
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{other};
		other.execute("drop table document_seen");
		t.commit();
	}
	bool marked = true;
	CHECK_NOTHROW(marked = db.mark_seen(5, at_day(1)));
	CHECK_FALSE(marked);
	CHECK_NOTHROW(db.add_heading("Still usable"));
}

TEST_CASE("document_db: an account's removal takes its last-seen row and nobody else's", "[documents][highlight]")
{
	const auto             path = db_path("documents-seen-purge");
	documents::document_db db{path};
	REQUIRE(db.mark_seen(5, at_day(1)));
	REQUIRE(db.mark_seen(6, at_day(1)));
	{
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{other};
		documents::document_db::purge_seen_of(5, other);
		t.commit();
	}
	CHECK_FALSE(db.seen_at(5).has_value());
	CHECK(db.seen_at(6).has_value());

	// A database the documents domain never opened: nothing to purge, no error.
	const auto empty = db_path("documents-seen-purge-none");
	{
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(empty));
		Wt::Dbo::Transaction t{other};
		CHECK_NOTHROW(documents::document_db::purge_seen_of(5, other));
		t.commit();
	}
}

namespace
{
	struct scratch
	{
		std::filesystem::path dir;
		std::string           db;
	};

	// A directory of its own, so the upgrade's backup (backups/ beside the
	// file) lands where this test can look and nowhere shared.
	scratch make_scratch(std::string_view stem)
	{
		scratch s;
		s.dir = test_support::unique_temp_path(stem);
		std::filesystem::create_directories(s.dir);
		s.db = (s.dir / "northtown.db").string();
		return s;
	}

	int raw_int(const std::string& path, const std::string& sql)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		const auto           n = s.query<int>(sql).resultValue();
		t.commit();
		return n;
	}

	void raw_exec(const std::string& path, const std::vector<std::string>& statements)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		for(const auto& sql: statements)
		{
			s.execute(sql);
		}
		t.commit();
	}

	// The columns of `table`, in order, as "name type notnull".
	std::vector<std::string> columns(const std::string& path, const std::string& table)
	{
		Wt::Dbo::Session s;
		s.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{s};
		using row = std::tuple<std::string, std::string, int>;
		std::vector<std::string> out;
		for(const auto& [name, type, notnull]:
		    s.query<row>("select name, type, \"notnull\" from pragma_table_info('" + table + "') order by cid")
		      .resultList())
		{
			out.push_back(name + " " + type + " " + std::to_string(notnull));
		}
		t.commit();
		return out;
	}

	constexpr const char* documents_version =
	  "select coalesce(max(version), 0) from schema_version where domain = 'documents'";
	constexpr const char* new_tables  = "select count(*) from sqlite_master where type = 'table' and name in "
	                                    "('document_highlight_role', 'document_seen')";
	constexpr const char* new_indexes = "select count(*) from sqlite_master where type = 'index' and name in "
	                                    "('idx_document_highlight_role_doc_role', 'idx_document_seen_user')";
} // namespace

TEST_CASE("document_db: a version 1 documents database is migrated to 3, backed up first",
          "[documents][highlight]")
{
	// A fresh database from this build, at version 3 ...
	const auto fresh = make_scratch("documents-migration-fresh");
	std::thread{[&] { documents::document_db opened{fresh.db}; }}.join();
	REQUIRE(raw_int(fresh.db, documents_version) == 3);
	REQUIRE(raw_int(fresh.db, new_tables) == 2);
	CHECK(raw_int(fresh.db, new_indexes) == 2);

	// ... and one as the live site holds it, at version 1 with a heading and
	// a document in it.
	const auto old = make_scratch("documents-migration-old");
	long long  doc = 0;
	std::thread{[&] {
		documents::document_db opened{old.db};
		const auto             h = *opened.add_heading("Trips");
		doc                      = *opened.insert_document(fields(h, "Travel form", students), "t.pdf", "pdf", 42, 1);
	}}.join();
	raw_exec(old.db,
	         {"drop table document_highlight_role", "drop table document_seen",
	          "alter table \"document\" drop column highlighted_at",
	          "alter table \"document\" drop column highlight_until", "alter table \"document\" drop column url",
	          "update schema_version set version = 1 where domain = 'documents'"});
	REQUIRE(raw_int(old.db, documents_version) == 1);
	REQUIRE(raw_int(old.db, new_tables) == 0);
	REQUIRE_FALSE(std::filesystem::exists(old.dir / "backups"));

	{
		documents::document_db migrated{old.db};
		CHECK(raw_int(old.db, documents_version) == 3);
		CHECK(raw_int(old.db, new_tables) == 2);
		CHECK(raw_int(old.db, new_indexes) == 2);
		// The same columns a fresh database has.
		for(const std::string table: {"document", "document_highlight_role", "document_seen"})
		{
			INFO(table);
			CHECK(columns(old.db, table) == columns(fresh.db, table));
		}
		CHECK(std::ranges::contains(columns(fresh.db, "document"), std::string{"url text 1"}));
		CHECK(std::ranges::contains(columns(old.db, "document"), std::string{"url text 1"}));
		// The document kept, and the new columns and tables usable.
		const auto kept = migrated.find(doc);
		REQUIRE(kept.has_value());
		CHECK(kept->title == "Travel form");
		CHECK(kept->size_bytes == 42);
		CHECK_FALSE(kept->highlighted_at.isValid());
		REQUIRE(migrated.set_highlight(doc, std::nullopt, 7, at_day(1)).has_value());
		CHECK(migrated.find(doc)->highlighted_at == at_day(1));
		CHECK(migrated.highlight_roles().size() == 1);
		CHECK(migrated.mark_seen(7, at_day(2)));
		CHECK(migrated.seen_at(7) == at_day(2));
	}

	// The upgrade's backup, of the version 1 file.
	std::vector<std::filesystem::path> backups;
	for(const auto& entry: std::filesystem::directory_iterator{old.dir / "backups"})
	{
		backups.push_back(entry.path());
	}
	REQUIRE(backups.size() == 1);
	CHECK(backups.front().filename().string().find("-before-documents-v1-to-v3.db") != std::string::npos);
	CHECK(raw_int(backups.front().string(), documents_version) == 1);
	CHECK(raw_int(backups.front().string(), "select count(*) from \"document\"") == 1);

	// A fresh database takes no backup.
	CHECK_FALSE(std::filesystem::exists(fresh.dir / "backups"));
}

TEST_CASE("document_db: version 2 finds the columns and tables already there and only stamps",
          "[documents][highlight]")
{
	const auto file = make_scratch("documents-migration-present");
	std::thread{[&] { documents::document_db opened{file.db}; }}.join();
	raw_exec(file.db, {"update schema_version set version = 2 where domain = 'documents'"});
	{
		documents::document_db opened{file.db};
		CHECK(raw_int(file.db, documents_version) == 3);
		CHECK(raw_int(file.db, new_tables) == 2);
	}
}

TEST_CASE("document links: a version 2 documents database is migrated to 3, backed up first",
          "[documents][document_links]")
{
	const auto fresh = make_scratch("documents-links-migration-fresh");
	std::thread{[&] { documents::document_db opened{fresh.db}; }}.join();
	REQUIRE(raw_int(fresh.db, documents_version) == 3);

	const auto old = make_scratch("documents-links-migration-old");
	long long  doc = 0;
	std::thread{[&] {
		documents::document_db opened{old.db};
		const auto             h = *opened.add_heading("Trips");
		doc                      = *opened.insert_document(fields(h, "Travel form", students), "t.pdf", "pdf", 42, 1);
	}}.join();
	raw_exec(old.db, {"alter table \"document\" drop column url",
	                  "update schema_version set version = 2 where domain = 'documents'"});
	REQUIRE(raw_int(old.db, documents_version) == 2);
	REQUIRE_FALSE(std::filesystem::exists(old.dir / "backups"));

	{
		documents::document_db migrated{old.db};
		CHECK(raw_int(old.db, documents_version) == 3);
		CHECK(columns(old.db, "document") == columns(fresh.db, "document"));
		const auto kept = migrated.find(doc);
		REQUIRE(kept.has_value());
		CHECK(kept->url.empty());
		CHECK(kept->kind == "pdf");
		CHECK_FALSE(kept->is_link());
	}

	std::vector<std::filesystem::path> backups;
	for(const auto& entry: std::filesystem::directory_iterator{old.dir / "backups"})
	{
		backups.push_back(entry.path());
	}
	REQUIRE(backups.size() == 1);
	CHECK(backups.front().filename().string().find("-before-documents-v2-to-v3.db") != std::string::npos);
	CHECK(raw_int(backups.front().string(), documents_version) == 2);
}

namespace
{
	constexpr const char* manual_url = "https://frc-manual.firstinspires.org/2027/manual.pdf";

	documents::document_fields link_fields(long long heading, const std::string& title, documents::role_set roles,
	                                       const std::string& url)
	{
		return {.heading_id = heading, .title = title, .description = "", .roles = roles, .url = url};
	}
} // namespace

TEST_CASE("document links: insert_link stores a link among the files, last under its heading",
          "[documents][document_links]")
{
	documents::document_db db{db_path("documents-links-insert")};
	const auto             h    = *db.add_heading("Rules");
	const auto             file = *db.insert_document(fields(h, "Travel form", students), "t.pdf", "pdf", 42, 1);
	const auto             link = db.insert_link({h, "Game manual", "The 2027 rules.", parents, manual_url}, 7);
	REQUIRE(link.has_value());

	const auto all = db.documents();
	REQUIRE(all.size() == 2);
	CHECK(all[0].id == file);
	CHECK(all[1].id == *link);
	const auto& l = all[1];
	CHECK(l.kind == "link");
	CHECK(l.kind == documents::link_kind);
	CHECK(l.is_link());
	CHECK_FALSE(all[0].is_link());
	CHECK(l.size_bytes == 0);
	CHECK(l.display_name.empty());
	CHECK(l.url == manual_url);
	CHECK(l.uploaded_by == 7);
	CHECK(l.title == "Game manual");
	CHECK(l.description == "The 2027 rules.");
	CHECK(l.roles == parents);
	CHECK(l.uploaded_at.isValid());
	CHECK(all[0].url.empty());
	CHECK(documents::meta_line(l) == "frc-manual.firstinspires.org");
	CHECK(documents::meta_line(all[0]) == documents::type_and_size(all[0]));
	CHECK_FALSE(media::is_served_kind(documents::link_kind));
}

TEST_CASE("document links: meta_line says Link when the address shows no host", "[documents][document_links]")
{
	documents::document_entry d;
	d.kind = std::string{documents::link_kind};
	d.url  = "";
	CHECK(documents::meta_line(d) == "Link");
}

TEST_CASE("document links: bad_address says the not-a-web-address sentence", "[documents][document_links]")
{
	CHECK(documents::sentence_for(documents::document_error::bad_address) ==
	      documents::address_sentence(documents::address_refusal::not_web));
}

TEST_CASE(
  "document links: insert_link refuses a blank title, no roles, a missing heading and an address not in its "
  "stored form",
  "[documents][document_links]")
{
	documents::document_db db{db_path("documents-links-refuse")};
	const auto             h = *db.add_heading("Rules");
	REQUIRE(db.insert_document(fields(h, "Travel form", students), "t.pdf", "pdf", 42, 1).has_value());
	using documents::document_error;
	CHECK(db.insert_link(link_fields(h, "  ", parents, manual_url), 7).error() == document_error::empty_title);
	CHECK(db.insert_link(link_fields(h, "Manual", 0, manual_url), 7).error() == document_error::no_roles);
	CHECK(db.insert_link(link_fields(h + 99, "Manual", parents, manual_url), 7).error() ==
	      document_error::heading_not_found);
	for(const std::string bad: {"javascript:alert(1)", "firstinspires.org", ""})
	{
		INFO(bad);
		CHECK(db.insert_link(link_fields(h, "Manual", parents, bad), 7).error() == document_error::bad_address);
	}
	CHECK(db.documents().size() == 1);
}

TEST_CASE("document links: update_document edits a link's address and never changes a kind",
          "[documents][document_links]")
{
	documents::document_db db{db_path("documents-links-update")};
	const auto             h    = *db.add_heading("Rules");
	const auto             file = *db.insert_document(fields(h, "Travel form", students), "t.pdf", "pdf", 42, 1);
	const auto             link = *db.insert_link(link_fields(h, "Manual", parents, manual_url), 7);

	const std::string frc = "https://www.firstinspires.org/robotics/frc";
	REQUIRE(db.update_document(link, link_fields(h, "Manual", parents, frc), 7, now()).has_value());
	CHECK(db.find(link)->url == frc);
	CHECK(db.find(link)->kind == "link");

	CHECK(db.update_document(link, link_fields(h, "Renamed", parents, "file:///x"), 7, now()).error() ==
	      documents::document_error::bad_address);
	CHECK(db.find(link)->url == frc);
	CHECK(db.find(link)->title == "Manual");

	REQUIRE(db.update_document(file, link_fields(h, "Travel form", students, "https://example.org"), 7, now())
	          .has_value());
	CHECK(db.find(file)->kind == "pdf");
	CHECK(db.find(file)->url.empty());
	CHECK_FALSE(db.find(file)->is_link());
	CHECK(db.find(link)->kind == "link");
	CHECK(db.find(link)->is_link());
}

TEST_CASE("document links: a link moves, crosses headings and highlights like a file",
          "[documents][document_links]")
{
	documents::document_db db{db_path("documents-links-move")};
	const auto             h1   = *db.add_heading("Rules");
	const auto             h2   = *db.add_heading("Other");
	const auto             file = *db.insert_document(fields(h1, "Travel form", students), "t.pdf", "pdf", 42, 1);
	const auto             link = *db.insert_link(link_fields(h1, "Manual", students | parents, manual_url), 7);

	REQUIRE(db.move_document(link, documents::move::up).has_value());
	auto all = db.documents();
	REQUIRE(all.size() == 2);
	CHECK(all[0].id == link);
	CHECK(all[1].id == file);

	REQUIRE(db.move_document(link, h2, 0,
	                         documents::list_stamps{.source = documents::list_stamp({link, file}),
	                                                .target = documents::list_stamp({})})
	          .has_value());
	CHECK(db.find(link)->heading_id == h2);
	CHECK(db.find(link)->url == manual_url);

	REQUIRE(db.set_highlight(link, std::nullopt, 7, now()).has_value());
	const auto rows = rows_of(db, link);
	REQUIRE(rows.size() == 2);
	CHECK(rows[0].role == auth::role::student);
	CHECK(rows[1].role == auth::role::parent);
}
