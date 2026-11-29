#include <catch2/catch_test_macros.hpp>
#include <string>

#include "admin_test_fixture.hpp"
#include "content/section_types.hpp"

TEST_CASE("the page list shows published state as text, not colour")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	fx.add_page("home", true);
	fx.add_page("alumni", false);

	auto       ctx  = fx.context();
	auto       list = admin::make_page_list(ctx);
	const auto html = render(*list);

	CHECK(html.find("home") != std::string::npos);
	CHECK(html.find("alumni") != std::string::npos);
	// "Published"/"Draft" in words. A green dot alone fails WCAG 1.4.1 and
	// is invisible to a screen reader.
	CHECK(html.find("Draft") != std::string::npos);
	CHECK(html.find("Published") != std::string::npos);
}

TEST_CASE("the editor shows a body field for authored types only")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page     = fx.add_page("frc", true);
	const auto     authored = fx.add_section(page, 1, "text");
	const auto     rendered = fx.add_section(page, 2, "staff");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The text section gets a body field; the staff section does not,
	// because staff renders from the media store and has nothing in
	// Section.body. Offering the field would invite a coach to type copy
	// that appears nowhere.
	//
	// Built from the ids the database actually issued. Spelling them
	// "section-1-" and "section-2-" would pass on a fresh database whether the
	// editor keyed on the row id or on the ordinal, which are the same two
	// numbers here and diverge the moment anything is reordered or deleted.
	CHECK(html.find("section-" + std::to_string(authored) + "-body") != std::string::npos);
	CHECK(html.find("section-" + std::to_string(rendered) + "-body") == std::string::npos);
}

TEST_CASE("a gallery section labels its asset_key field as an album")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page = fx.add_page("media", true);
	fx.add_section(page, 1, "gallery");
	fx.add_section(page, 2, "hero");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("media", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// The one column overload in the model: render_gallery hands
	// section.asset_key to media_db::load_album. Labelling it "Asset key"
	// would be actively misleading, and typing a real asset key into it
	// yields an empty gallery with no error at all.
	CHECK(html.find("Album") != std::string::npos);
	CHECK(html.find("Asset key") != std::string::npos);
}

TEST_CASE("the editor offers every registered section type")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page = fx.add_page("frc", true);
	fx.add_section(page, 1, "text");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// Driven from the registry, so a type added there appears here without
	// touching this file — which is the point of having a registry.
	for(const auto& info: content::section_types)
	{
		INFO("type label: " << info.label);
		CHECK(html.find(std::string{info.label}) != std::string::npos);
	}
}

TEST_CASE("an unknown slug yields no editor")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	auto           ctx = fx.context();

	// Routing turns null into the site's 404 rather than an empty frame.
	CHECK(admin::make_page_editor("no-such-page", ctx) == nullptr);
}

TEST_CASE("a page title containing markup is stored and rendered as text")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	page_entry     p;
	p.slug      = "frc";
	p.title     = "<script>alert(1)</script>Robotics";
	p.nav_label = "FRC";
	p.published = true;
	p.id        = fx.content.add_page(p);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);
	const auto html = render(*ed);

	// WText sanitises inside setText() against whatever format is current
	// at that instant, so setText()-then-setTextFormat(Plain) silently drops
	// flagged content from the STORED string. This branch's predecessor
	// shipped that ordering four times. The title survives intact and
	// escaped.
	CHECK(html.find("&lt;script&gt;") != std::string::npos);
	CHECK(html.find("<script>alert(1)</script>") == std::string::npos);

	const auto reloaded = fx.content.find_page_by_id(p.id);
	REQUIRE(reloaded.has_value());
	CHECK(reloaded->title == "<script>alert(1)</script>Robotics");
}

TEST_CASE("a change summary names what actually changed")
{
	admin::page_snapshot before;
	before.page.slug      = "frc";
	before.page.title     = "FRC";
	before.page.published = false;

	admin::page_snapshot after = before;
	after.page.title           = "FRC Team 5098";
	after.page.published       = true;

	// The history screen is only useful if a row says what happened. "Edited
	// page" on every row is a log, not a history.
	const auto summary = admin::describe_page_change(before, after);
	CHECK(summary.find("title") != std::string::npos);
	CHECK(summary.find("published") != std::string::npos);

	// An unchanged snapshot still produces a non-empty summary rather than
	// an empty cell — a save that changed nothing is worth seeing.
	CHECK_FALSE(admin::describe_page_change(before, before).empty());
}

// ── Driving the controls ──────────────────────────────────────────────────────
//
// Everything above renders a screen and reads the HTML. None of it presses
// Save, so none of it reaches the three properties that actually carry
// consequences: what a revision holds, what a refused slug leaves behind, and
// which page's sections a save is allowed to touch. Those are below, and each
// was confirmed to fail with the guard it covers removed.

TEST_CASE("a save records the state it replaced, not the state it produced")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	const auto     page = fx.add_page("frc", true);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	type_into(*ed, "page-title", "FRC Team 5098");
	click(*ed, "save-page");

	const auto saved = fx.content.find_page_by_id(page);
	REQUIRE(saved.has_value());
	CHECK(saved->title == "FRC Team 5098");

	const auto history = fx.revisions.history_for(admin::entity_kind::page, page);
	REQUIRE(history.size() == 1);

	// The whole value of a revision is that reverting to it restores what was
	// there before. A snapshot taken after the write would be a copy of the
	// thing it is meant to undo, and this is the only assertion that can tell
	// the two apart.
	CHECK(history.front().snapshot_json.find("Title frc") != std::string::npos);
	CHECK(history.front().snapshot_json.find("FRC Team 5098") == std::string::npos);
	CHECK(history.front().summary.find("title") != std::string::npos);
}

TEST_CASE("a reserved slug is refused and leaves the page untouched")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	const auto     page = fx.add_page("frc", true);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// Wt's httpd answers under /admin/ before a request reaches the
	// application, so a page slugged "admin" is unreachable however it got
	// there. seed_loader.cpp refuses it at seed time; this is the other way a
	// slug can now be set.
	type_into(*ed, "page-slug", "admin");
	type_into(*ed, "page-title", "Should not be written either");
	click(*ed, "save-page");

	const auto after = fx.content.find_page_by_id(page);
	REQUIRE(after.has_value());
	CHECK(after->slug == "frc");
	// Refused before the write, so nothing on the form landed — not just the
	// slug.
	CHECK(after->title == "Title frc");

	// A field-level message, on the field, naming why.
	CHECK(text_of(*ed, "page-slug-error").find("reserved") != std::string::npos);

	// And no revision: nothing happened, so history must not claim otherwise.
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).empty());
}

TEST_CASE("a duplicate slug and a slug carrying a separator are both refused")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// Signed in: every admin write re-checks the sign-in.
	fx.sign_in_as(auth::role::admin);
	const auto     frc = fx.add_page("frc", true);
	fx.add_page("home", true);

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// content_db::find_page resolves a slug through Dbo's resultValue(), which
	// throws on a multi-row result: two pages sharing a slug takes BOTH of them
	// down with a 500, not one of them quietly out of the nav.
	type_into(*ed, "page-slug", "home");
	click(*ed, "save-page");
	CHECK(fx.content.find_page_by_id(frc)->slug == "frc");
	CHECK_FALSE(text_of(*ed, "page-slug-error").empty());

	// A slug with a separator parses as two path segments and never reaches a
	// page at all.
	type_into(*ed, "page-slug", "frc/../admin");
	click(*ed, "save-page");
	CHECK(fx.content.find_page_by_id(frc)->slug == "frc");
	CHECK_FALSE(text_of(*ed, "page-slug-error").empty());

	CHECK(fx.revisions.history_for(admin::entity_kind::page, frc).empty());
}

TEST_CASE("saving a page cannot claim a section that belongs to another page")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     frc    = fx.add_page("frc", true);
	const auto     alumni = fx.add_page("alumni", true);
	const auto     moved  = fx.add_section(frc, 1, "text");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// The editor's form now holds this section's id. Move it to the other page
	// behind the editor's back — a second tab, another coach, or a crafted
	// form value; content_db::update_section copies page_id straight off the
	// entry it is handed, so the caller is the only thing standing between a
	// stale id and a reparented section.
	auto sections = fx.content.load_sections(frc);
	REQUIRE(sections.size() == 1);
	auto entry    = sections.front();
	entry.page_id = alumni;
	REQUIRE(fx.content.update_section(entry));

	type_into(*ed, "page-title", "Saved for an unrelated reason");
	click(*ed, "save-page");

	CHECK(fx.content.load_sections(frc).empty());

	const auto on_alumni = fx.content.load_sections(alumni);
	REQUIRE(on_alumni.size() == 1);
	CHECK(on_alumni.front().id == moved);
	CHECK(on_alumni.front().page_id == alumni);
}

TEST_CASE("an unrecognised section type survives a save it was no part of")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     page = fx.add_page("frc", true);
	fx.add_section(page, 1, "timeline_from_a_future_task");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// The block says so, in words, rather than presenting the section as
	// something it is not.
	CHECK(render(*ed).find("not one this site can render") != std::string::npos);

	type_into(*ed, "page-title", "Saved for an unrelated reason");
	click(*ed, "save-page");

	// seed_loader.cpp rejects only an EMPTY type and never consults the
	// registry, so a typo in content/*.json seeds one of these — and tier-1
	// content seeds only once, so correcting the JSON afterwards does nothing.
	// A picker defaulted to the first registry entry would rewrite it to "hero"
	// here, on a save the coach made for a completely unrelated reason.
	const auto sections = fx.content.load_sections(page);
	REQUIRE(sections.size() == 1);
	CHECK(sections.front().type == "timeline_from_a_future_task");
}

// ── The two delete buttons ────────────────────────────────────────────────────
//
// Neither of these handlers had a test in either suite until now, and three
// separate mutations of them survived a green 389/389: moving remove_page()'s
// snapshot to after delete_page (which makes the deletion unrevertable, because
// the cascade empties the sections before they are recorded), emptying
// content_db::delete_page (so "Delete page" becomes a silent no-op), and
// emptying content_db::delete_section. The shipped code is correct in all
// three; what was missing was anything that would say so if it stopped being.
//
// The irony worth not repeating: the remedy for this gap was folded into the
// task that built the three NEW entity editors, and those three did get delete
// coverage. The original page editor never did.

namespace
{
	// A section with content in it, so a snapshot assertion has something to
	// look for. The fixture's own add_section() sets type and ordinal only, and
	// a revision that recorded nothing but ordinals could not be told apart
	// from one that recorded nothing at all.
	long long add_filled_section(editor_fixture& fx, long long page_id, int ordinal, const std::string& heading)
	{
		section_entry s;
		s.page_id = page_id;
		s.ordinal = ordinal;
		s.type    = "text";
		s.heading = heading;
		s.body    = "Body of " + heading;
		return fx.content.add_section(s);
	}
} // namespace

TEST_CASE("deleting a page records the sections the delete cascades away")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// A real signed-in administrator: the editor re-reads this account's row
	// before it deletes anything, so a session with no row behind it is one
	// the delete control now refuses to act for.
	fx.sign_in_as(auth::role::admin);
	const auto     frc    = fx.add_page("frc", true);
	const auto     alumni = fx.add_page("alumni", true);
	add_filled_section(fx, frc, 1, "First heading");
	add_filled_section(fx, frc, 2, "Second heading");
	const auto untouched = add_filled_section(fx, alumni, 1, "Another page's heading");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	click(*ed, "delete-page");

	// The page is actually gone. An empty delete_page() leaves the button as a
	// silent no-op: the screen navigates back to the list and says nothing,
	// which reads exactly like success.
	CHECK_FALSE(fx.content.find_page_by_id(frc).has_value());
	CHECK(fx.content.load_sections(frc).empty());

	// Scoped to this page. delete_page cascades on page_id, so "the other page
	// still has its section" is the half that would catch a cascade too wide.
	REQUIRE(fx.content.find_page_by_id(alumni).has_value());
	const auto other = fx.content.load_sections(alumni);
	REQUIRE(other.size() == 1);
	CHECK(other.front().id == untouched);

	const auto history = fx.revisions.history_for(admin::entity_kind::page, frc);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary.find("Deleted the page 'frc'") != std::string::npos);

	// The assertion the ordering actually turns on. delete_page cascades to the
	// sections, so a snapshot taken AFTER it records a page with zero sections —
	// the revision still exists, still names the page, and still looks right on
	// the history screen, while having thrown away everything a restore would
	// need. Only the section content can tell the two orderings apart.
	CHECK(history.front().snapshot_json.find("First heading") != std::string::npos);
	CHECK(history.front().snapshot_json.find("Second heading") != std::string::npos);
	CHECK(history.front().snapshot_json.find("Title frc") != std::string::npos);
}

TEST_CASE("deleting a section removes only that section and records it first")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	// See the page-delete case above: a section delete is re-checked the same
	// way, so this needs a real account too.
	fx.sign_in_as(auth::role::admin);
	const auto     page = fx.add_page("frc", true);
	const auto     kept_first  = add_filled_section(fx, page, 1, "Kept first");
	const auto     doomed      = add_filled_section(fx, page, 2, "Doomed heading");
	const auto     kept_second = add_filled_section(fx, page, 3, "Kept second");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// Keyed on the row id, not the ordinal — which is exactly why the editor
	// builds the id that way, and why this test can name the middle section
	// without depending on the order it happens to render in.
	click(*ed, "section-" + std::to_string(doomed) + "-delete");

	const auto remaining = fx.content.load_sections(page);
	REQUIRE(remaining.size() == 2);
	CHECK(remaining.front().id == kept_first);
	CHECK(remaining.back().id == kept_second);

	// Renumbered to 1..n behind the delete, so the next reorder's arithmetic
	// starts from a contiguous run rather than from the gap this left.
	CHECK(remaining.front().ordinal == 1);
	CHECK(remaining.back().ordinal == 2);

	const auto history = fx.revisions.history_for(admin::entity_kind::page, page);
	REQUIRE(history.size() == 1);
	CHECK(history.front().summary.find("Deleted section 2") != std::string::npos);

	// Before the write, as everywhere else: the revision has to hold the
	// section that has just stopped existing, or the delete is unrevertable.
	CHECK(history.front().snapshot_json.find("Doomed heading") != std::string::npos);
	CHECK(history.front().snapshot_json.find("Kept first") != std::string::npos);
}

// ── Mid-session revocation ────────────────────────────────────────────────────

TEST_CASE("a demotion between the render and the press deletes no page and no section")
{
	// Both delete controls on this screen, in one case: they are separate
	// handlers, and a guard added to one and forgotten on the other is the
	// likeliest way this ships half-done.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx;
	const auto     editor_id = fx.sign_in_as(auth::role::admin);
	const auto     page      = fx.add_page("frc", true);
	const auto     section   = add_filled_section(fx, page, 1, "A heading");

	auto ctx = fx.context();
	auto ed  = admin::make_page_editor("frc", ctx);
	REQUIRE(ed != nullptr);

	// Only the ROW changes: this tab's session struct still says admin,
	// exactly as it does in production until the next navigation.
	fx.demote(editor_id, auth::role::student);

	click(*ed, "section-" + std::to_string(section) + "-delete");
	CHECK(fx.content.load_sections(page).size() == 1);
	CHECK(text_of(*ed, "page-editor-summary").find("access changed") != std::string::npos);
	// The refusal rebuilds the screen, and the rebuild reads the session the
	// re-read just corrected — so BOTH delete controls are gone afterwards,
	// not only the one that was pressed.
	CHECK(find_by_id<Wt::WPushButton>(*ed, "section-" + std::to_string(section) + "-delete") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*ed, "delete-page") == nullptr);

	// The page's own Delete, against a render made while the session still
	// said admin: a second editor, opened before the demotion is noticed, is
	// exactly the tab this guard exists for.
	fx.session.user_role    = auth::role::admin;
	fx.session.capabilities = auth::capabilities_for(auth::role::admin);
	auto ctx2 = fx.context();
	auto ed2  = admin::make_page_editor("frc", ctx2);
	REQUIRE(ed2 != nullptr);
	click(*ed2, "delete-page");
	CHECK(fx.content.find_page_by_id(page).has_value());
	CHECK(text_of(*ed2, "page-editor-summary").find("access changed") != std::string::npos);

	CHECK_FALSE(fx.signed_out);
	// Nothing happened, so nothing is in the history to offer a revert of.
	CHECK(fx.revisions.history_for(admin::entity_kind::page, page).empty());
}
