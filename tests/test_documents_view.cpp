#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>

#include "admin_test_fixture.hpp"
#include "documents/document_db.hpp"
#include "documents/documents_view.hpp"
#include "documents/highlight.hpp"
#include "text.hpp"

// /documents (spec 2026-12-07-team-documents-design.md, "Who sees what" and
// "The member area"): the members' list of the documents their role may open,
// under their headings, and nothing else.

namespace
{
	using documents::role_bit;

	long long add_document(documents::document_db& db, long long heading, const std::string& title,
	                       documents::role_set roles, const std::string& kind = "pdf",
	                       std::int64_t size = 820 * 1024, const std::string& description = {})
	{
		const auto id = db.insert_document(
		  documents::document_fields{
		    .heading_id = heading, .title = title, .description = description, .roles = roles},
		  title + "." + kind, kind, size, 1);
		REQUIRE(id.has_value());
		return *id;
	}

	long long add_heading(documents::document_db& db, const std::string& title)
	{
		const auto id = db.add_heading(title);
		REQUIRE(id.has_value());
		return *id;
	}

	// Where `needle` first appears in `html`, failing the test when it does not.
	std::size_t at(const std::string& html, const std::string& needle)
	{
		const auto pos = html.find(needle);
		INFO(needle);
		REQUIRE(pos != std::string::npos);
		return pos;
	}
} // namespace

TEST_CASE("a parent sees only the documents parents may open, under their headings, in order", "[documents]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-parent"};
	fixture.sign_in_as(auth::role::parent, "parent", "A Parent");
	documents::document_db db{fixture.db_path.string()};

	const auto trips    = add_heading(db, "Field trips");
	const auto build    = add_heading(db, "Build season");
	const auto forms    = add_heading(db, "Forms");
	const auto slip     = add_document(db, trips, "Permission slip", role_bit(auth::role::parent), "pdf", 820 * 1024,
	                                   "Sign and return by Friday.");
	const auto students = add_document(db, trips, "Student packing list", role_bit(auth::role::student));
	const auto rules    = add_document(db, build, "Shop rules", role_bit(auth::role::student));
	const auto medical  = add_document(db, forms, "Medical form",
	                                   role_bit(auth::role::parent) | role_bit(auth::role::student), "docx", 1258291);
	const auto waiver   = add_document(db, forms, "Waiver", role_bit(auth::role::parent));

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  html = render(*view);

	// One h1, the page's.
	CHECK(text_of(*view, "documents-heading") == "Documents");
	CHECK(html.find("<h1") == html.rfind("<h1"));

	// Field trips and Forms, in that order; Build season has nothing for a
	// parent and is not shown at all.
	CHECK(html.find("Build season") == std::string::npos);
	CHECK(at(html, "Field trips") < at(html, "Forms"));
	CHECK(find_by_id<Wt::WText>(*view, "documents-group-" + std::to_string(build)) == nullptr);
	CHECK(text_of(*view, "documents-group-" + std::to_string(trips)) == "Field trips");
	CHECK(text_of(*view, "documents-group-" + std::to_string(forms)) == "Forms");

	// Only the parents' documents.
	CHECK(html.find("Student packing list") == std::string::npos);
	CHECK(html.find("Shop rules") == std::string::npos);
	CHECK(find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(students)) == nullptr);
	CHECK(find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(rules)) == nullptr);
	CHECK(at(html, "Permission slip") < at(html, "Medical form"));
	CHECK(at(html, "Medical form") < at(html, "Waiver"));

	// The title is a download link to /document/<id>, never a new tab.
	auto* const link = find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(slip));
	REQUIRE(link != nullptr);
	CHECK(link->text().toUTF8() == "Permission slip");
	CHECK(link->link().url().ends_with("document/" + std::to_string(slip)));
	// Self, never NewWindow or Download (Wt's hidden-frame download), no
	// target in the markup, and an empty download attribute, so the click is
	// a download from the start and the resource's Content-Disposition names
	// the file.
	CHECK(link->link().target() == Wt::LinkTarget::Self);
	{
		const auto start = at(html, "id=\"document-link-" + std::to_string(slip) + "\"");
		const auto open  = html.rfind('<', start);
		const auto close = html.find('>', start);
		REQUIRE(open != std::string::npos);
		REQUIRE(close != std::string::npos);
		const auto tag = html.substr(open, close - open);
		INFO(tag);
		CHECK(tag.starts_with("<a "));
		CHECK(tag.find("target=") == std::string::npos);
		CHECK(tag.find("download=\"\"") != std::string::npos);
	}

	// The description, then "<type>, <size>".
	CHECK(text_of(*view, "document-description-" + std::to_string(slip)) == "Sign and return by Friday.");
	CHECK(text_of(*view, "document-meta-" + std::to_string(slip)) == "PDF, " + text::human_size(820 * 1024));
	CHECK(text_of(*view, "document-meta-" + std::to_string(medical)) == "Word, " + text::human_size(1258291));
	// No description: no empty paragraph.
	CHECK(find_by_id<Wt::WText>(*view, "document-description-" + std::to_string(waiver)) == nullptr);

	// A parent holds no administer_site: no "Visible to" line anywhere.
	CHECK(html.find("Visible to:") == std::string::npos);
	CHECK(find_by_id<Wt::WText>(*view, "documents-empty") == nullptr);
}

// Each heading folds, closed at first, its summary the heading's h2 and how many
// documents under it this viewer may open, shown rather than only read out.
TEST_CASE("each heading is a closed fold whose summary counts what the viewer may open", "[documents]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-folds"};
	fixture.sign_in_as(auth::role::parent, "parent", "A Parent");
	documents::document_db db{fixture.db_path.string()};

	const auto trips = add_heading(db, "Field trips");
	const auto forms = add_heading(db, "Forms");
	add_document(db, trips, "Permission slip", role_bit(auth::role::parent));
	add_document(db, trips, "Student packing list", role_bit(auth::role::student));
	add_document(db, forms, "Medical form", role_bit(auth::role::parent));
	add_document(db, forms, "Waiver", role_bit(auth::role::parent));
	add_document(db, forms, "Photo release", role_bit(auth::role::parent));

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  html = render(*view);

	// Two folds, neither open.
	CHECK(html.find("<details class=\"documents-group-fold\">") != std::string::npos);
	CHECK(html.find("<details class=\"documents-group-fold\" open") == std::string::npos);
	CHECK(at(html, "<details") != html.rfind("<details"));

	// The summary holds the h2 (its id kept) and the count, visible.
	const auto trips_id = "documents-group-" + std::to_string(trips);
	const auto forms_id = "documents-group-" + std::to_string(forms);
	CHECK(text_of(*view, trips_id) == "Field trips");
	CHECK(text_of(*view, "documents-group-count-" + std::to_string(trips)) == " (1 document)");
	CHECK(text_of(*view, "documents-group-count-" + std::to_string(forms)) == " (3 documents)");
	const auto summary = html.find("<summary", at(html, "id=\"documents-group-fold-" + std::to_string(trips)));
	REQUIRE(summary != std::string::npos);
	CHECK(summary < at(html, "id=\"" + trips_id + "\""));
	CHECK(at(html, "id=\"" + trips_id + "\"") < at(html, "</summary>"));
	CHECK(html.find("<h2", summary) == at(html, "<h2"));
	const auto count_tag_start = html.rfind('<', at(html, "id=\"documents-group-count-" + std::to_string(trips)));
	CHECK(html.substr(count_tag_start, 120).find("visually-hidden") == std::string::npos);
	// The list is inside the fold.
	CHECK(at(html, "</summary>") < at(html, "id=\"documents-list-" + std::to_string(trips) + "\""));
}

TEST_CASE("a member with nothing to open is told so, under no heading", "[documents]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-empty"};
	fixture.sign_in_as(auth::role::parent, "parent", "A Parent");
	documents::document_db db{fixture.db_path.string()};

	SECTION("no documents at all")
	{
		add_heading(db, "Field trips");
	}
	SECTION("only documents for other roles")
	{
		const auto trips = add_heading(db, "Field trips");
		add_document(db, trips, "Student packing list", role_bit(auth::role::student));
		add_document(db, trips, "Mentor guide", role_bit(auth::role::mentor) | role_bit(auth::role::coach));
	}

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  html = render(*view);

	CHECK(text_of(*view, "documents-heading") == "Documents");
	CHECK(text_of(*view, "documents-empty") == "There are no documents for you yet.");
	CHECK(html.find("Field trips") == std::string::npos);
	CHECK(html.find("<h2") == std::string::npos);
	CHECK(html.find("<ul") == std::string::npos);
}

TEST_CASE("a coach sees every document, and which ones coaches are not ticked for", "[documents]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-coach"};
	fixture.sign_in_as(auth::role::coach, "coach", "A Coach");
	documents::document_db db{fixture.db_path.string()};

	const auto trips = add_heading(db, "Field trips");
	const auto slip =
	  add_document(db, trips, "Permission slip", role_bit(auth::role::student) | role_bit(auth::role::parent));
	const auto guide = add_document(db, trips, "Coach guide", role_bit(auth::role::coach));
	const auto shared =
	  add_document(db, trips, "Schedule", role_bit(auth::role::parent) | role_bit(auth::role::coach));

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);

	REQUIRE(find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(slip)) != nullptr);
	REQUIRE(find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(guide)) != nullptr);
	REQUIRE(find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(shared)) != nullptr);

	CHECK(text_of(*view, "document-visible-" + std::to_string(slip)) == "Visible to: Students and Parents");
	CHECK(find_by_id<Wt::WText>(*view, "document-visible-" + std::to_string(guide)) == nullptr);
	CHECK(find_by_id<Wt::WText>(*view, "document-visible-" + std::to_string(shared)) == nullptr);
}

TEST_CASE("a mentor, who holds no administer_site, sees no Visible-to line", "[documents]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-mentor"};
	fixture.sign_in_as(auth::role::mentor, "mentor", "A Mentor");
	documents::document_db db{fixture.db_path.string()};

	const auto trips = add_heading(db, "Field trips");
	const auto both =
	  add_document(db, trips, "Ride sheet", role_bit(auth::role::mentor) | role_bit(auth::role::parent));
	const auto none = add_document(db, trips, "Coach guide", role_bit(auth::role::coach));

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);

	CHECK(find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(both)) != nullptr);
	CHECK(find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(none)) == nullptr);
	CHECK(find_by_id<Wt::WText>(*view, "document-visible-" + std::to_string(both)) == nullptr);
}

TEST_CASE("a document's title and description are text, never markup", "[documents]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-escape"};
	fixture.sign_in_as(auth::role::parent, "parent", "A Parent");
	documents::document_db db{fixture.db_path.string()};

	const auto trips = add_heading(db, "<b>Trips</b>");
	add_document(db, trips, "<script>alert(1)</script>", role_bit(auth::role::parent), "pdf", 2048,
	             "<img src=x onerror=alert(2)>");

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  html = render(*view);

	CHECK(html.find("<script>") == std::string::npos);
	CHECK(html.find("<img") == std::string::npos);
	CHECK(html.find("<b>Trips") == std::string::npos);
	CHECK(html.find("&lt;script&gt;") != std::string::npos);
}

TEST_CASE("a role taken away drops its documents at the next load", "[documents]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-role-change"};
	fixture.sign_in_as(auth::role::student, "student", "A Student");
	documents::document_db db{fixture.db_path.string()};

	const auto trips = add_heading(db, "Field trips");
	const auto list  = add_document(db, trips, "Packing list", role_bit(auth::role::student));

	{
		auto        ctx  = fixture.context();
		auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
		CHECK(find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(list)) != nullptr);
		app.root()->removeWidget(view);
	}

	// The document's set no longer holds students.
	REQUIRE(db.update_document(list,
	                           documents::document_fields{.heading_id  = trips,
	                                                      .title       = "Packing list",
	                                                      .description = {},
	                                                      .roles       = role_bit(auth::role::parent)},
	                           1, Wt::WDateTime::currentDateTime())
	          .has_value());

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	CHECK(find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(list)) == nullptr);
	CHECK(text_of(*view, "documents-empty") == "There are no documents for you yet.");
}

// Highlights (spec 2026-12-15-document-highlights-design.md, "The reader's side"
// and "The Documents link"): a Highlighted section first, open, with what the
// viewer may open; a dot before the title of what reached their role since
// their last visit, in the section and under its heading; and the visit
// recorded once the page is drawn.
namespace
{
	Wt::WDateTime minutes_ago(int minutes)
	{
		return Wt::WDateTime::currentDateTime().addSecs(-60 * minutes);
	}

	// The coach who highlights, never the viewer: nobody is told of their own.
	constexpr long long other_coach = 900001;

	void highlight(documents::document_db& db, long long id, int minutes = 5)
	{
		REQUIRE(db.set_highlight(id, std::nullopt, other_coach, minutes_ago(minutes)).has_value());
	}
} // namespace

TEST_CASE("a parent's unseen highlight: the section first and open, a dot in both places, the visit recorded",
          "[documents]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture         fixture{"documents-view-highlight-parent"};
	const auto             parent = fixture.sign_in_as(auth::role::parent, "parent", "A Parent");
	documents::document_db db{fixture.db_path.string()};

	const auto trips = add_heading(db, "Field trips");
	const auto slip  = add_document(db, trips, "Permission slip", role_bit(auth::role::parent), "pdf", 820 * 1024,
	                                "Sign and return by Friday.");
	const auto other = add_document(db, trips, "Packing list", role_bit(auth::role::parent));
	highlight(db, slip);
	const auto key = std::to_string(slip);

	// The visit is already written when the bell is asked to refresh.
	bool seen_at_refresh            = false;
	fixture.on_notification_refresh = [&] { seen_at_refresh = db.seen_at(parent).has_value(); };

	REQUIRE_FALSE(db.seen_at(parent).has_value());
	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  html = render(*view);

	// First, before any heading, and open.
	CHECK(at(html, "id=\"documents-highlighted\"") < at(html, "id=\"documents-group-" + std::to_string(trips)));
	CHECK(html.find("<details class=\"documents-highlighted\" open") != std::string::npos);
	CHECK(text_of(*view, "documents-highlighted-heading") == "Highlighted");
	CHECK(text_of(*view, "documents-highlighted-count") == " (1 document)");
	{
		const auto heading = at(html, "id=\"documents-highlighted-heading\"");
		CHECK(html.rfind("<h2", heading) > html.rfind("<summary", heading));
	}
	// The star is decorative.
	CHECK(html.find("documents-highlighted-star") != std::string::npos);

	// In the section: the title link, its description and meta, and where it lives.
	auto* const listed = find_by_id<Wt::WAnchor>(*view, "highlighted-document-link-" + key);
	REQUIRE(listed != nullptr);
	CHECK(listed->text().toUTF8() == "Permission slip");
	CHECK(listed->link().url().ends_with("document/" + key));
	CHECK(text_of(*view, "highlighted-document-under-" + key) == "Under Field trips");
	CHECK(text_of(*view, "highlighted-document-meta-" + key) == "PDF, " + text::human_size(820 * 1024));
	CHECK(find_by_id<Wt::WAnchor>(*view, "highlighted-document-link-" + std::to_string(other)) == nullptr);

	// Still under its heading too.
	REQUIRE(find_by_id<Wt::WAnchor>(*view, "document-link-" + key) != nullptr);

	// The dot, before the title, in both places, its words for a screen reader.
	for(const std::string prefix: {"highlighted-document", "document"})
	{
		INFO(prefix);
		const auto dot  = at(html, "id=\"" + prefix + "-unseen-" + key + "\"");
		const auto link = at(html, "id=\"" + prefix + "-link-" + key + "\"");
		CHECK(dot < link);
		const auto open = html.rfind('<', dot);
		CHECK(html.substr(open, html.find('>', dot) - open).find("document-unseen-dot") != std::string::npos);
		CHECK(text_of(*view, prefix + "-unseen-text-" + key) == "Highlighted since your last visit");
		// Heard with the title when the link is reached by Tab or a links list.
		auto* const titled = find_by_id<Wt::WAnchor>(*view, prefix + "-link-" + key);
		REQUIRE(titled != nullptr);
		CHECK(titled->attributeValue("aria-describedby").toUTF8() == prefix + "-unseen-text-" + key);
	}
	CHECK(html.find("id=\"document-unseen-" + std::to_string(other) + "\"") == std::string::npos);
	CHECK(find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(other))
	        ->attributeValue("aria-describedby")
	        .empty());

	// Recorded, then the bell refreshed.
	CHECK(db.seen_at(parent).has_value());
	CHECK(fixture.notification_refreshes == 1);
	CHECK(seen_at_refresh);

	// The next visit: still listed, no dot anywhere.
	app.root()->removeWidget(view);
	auto* const again      = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  again_html = render(*again);
	CHECK(find_by_id<Wt::WAnchor>(*again, "highlighted-document-link-" + key) != nullptr);
	CHECK(again_html.find("document-unseen-dot") == std::string::npos);
}

TEST_CASE("handed the event's reads, the page draws from them, records the visit and says so, never re-reading",
          "[documents]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture         fixture{"documents-view-shared-reads"};
	const auto             parent = fixture.sign_in_as(auth::role::parent, "parent", "A Parent");
	documents::document_db db{fixture.db_path.string()};

	const auto trips = add_heading(db, "Field trips");
	const auto slip  = add_document(db, trips, "Permission slip", role_bit(auth::role::parent));
	highlight(db, slip);
	const auto reads = documents::read_documents(db, parent);
	REQUIRE(reads.documents.size() == 1);
	REQUIRE_FALSE(reads.seen_at.has_value());

	// Added after the reads: the page shows what it was handed, so it read
	// no documents of its own.
	const auto later = add_document(db, trips, "Packing list", role_bit(auth::role::parent));

	std::optional<bool> told;
	bool                seen_when_told = false;
	auto                ctx            = fixture.context();
	auto* const         view           = app.root()->addNew<documents::documents_view>(ctx, db, reads, [&](bool r) {
    told           = r;
    seen_when_told = db.seen_at(parent).has_value();
  });
	CHECK(find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(slip)) != nullptr);
	CHECK(find_by_id<Wt::WAnchor>(*view, "highlighted-document-link-" + std::to_string(slip)) != nullptr);
	CHECK(find_by_id<Wt::WAnchor>(*view, "document-link-" + std::to_string(later)) == nullptr);
	CHECK(render(*view).find("document-unseen-dot") != std::string::npos);

	// Recorded, then the caller told (rather than the bell asked to read again).
	REQUIRE(told.has_value());
	CHECK(*told);
	CHECK(seen_when_told);
	CHECK(fixture.notification_refreshes == 0);
}

TEST_CASE("a coach's Students-only highlight is listed with no dot", "[documents]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-highlight-coach"};
	fixture.sign_in_as(auth::role::coach, "coach", "A Coach");
	documents::document_db db{fixture.db_path.string()};

	const auto trips = add_heading(db, "Field trips");
	const auto rules = add_document(db, trips, "Shop rules", role_bit(auth::role::student));
	highlight(db, rules);

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  html = render(*view);

	CHECK(find_by_id<Wt::WAnchor>(*view, "highlighted-document-link-" + std::to_string(rules)) != nullptr);
	CHECK(text_of(*view, "documents-highlighted-count") == " (1 document)");
	CHECK(html.find("document-unseen-dot") == std::string::npos);
}

TEST_CASE("with nothing highlighted for the viewer there is no Highlighted section", "[documents]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-highlight-none"};
	fixture.sign_in_as(auth::role::parent, "parent", "A Parent");
	documents::document_db db{fixture.db_path.string()};

	const auto trips = add_heading(db, "Field trips");
	add_document(db, trips, "Permission slip", role_bit(auth::role::parent));
	SECTION("nothing highlighted at all") {}
	SECTION("only a highlight the parent may not open")
	{
		highlight(db, add_document(db, trips, "Shop rules", role_bit(auth::role::student)));
	}

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  html = render(*view);

	CHECK(html.find("documents-highlighted") == std::string::npos);
	CHECK(html.find("Shop rules") == std::string::npos);
	CHECK(html.find("document-unseen-dot") == std::string::npos);
}

TEST_CASE("the Documents link's class and name follow how many highlights count for the viewer", "[documents]")
{
	const auto none = documents::documents_link_for(0);
	CHECK(none.style_class.empty());
	CHECK(none.name == "Documents");

	const auto two = documents::documents_link_for(2);
	CHECK(two.style_class == "member-link-highlighted");
	CHECK(two.name == "Documents, 2 highlighted");

	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	auto* const                link = app.root()->addNew<Wt::WAnchor>(Wt::WLink{"/documents"}, "Documents");
	documents::show_documents_link(link, 2);
	CHECK(link->hasStyleClass("member-link-highlighted"));
	// The name exactly, as an aria-label: never words in a visually hidden
	// span, which a browser names "Documents , 2 highlighted".
	CHECK(link->attributeValue("aria-label").toUTF8() == "Documents, 2 highlighted");
	CHECK(link->text().toUTF8() == "Documents");
	documents::show_documents_link(link, 0);
	CHECK_FALSE(link->hasStyleClass("member-link-highlighted"));
	CHECK(link->attributeValue("aria-label").toUTF8() == "Documents");
	CHECK(link->text().toUTF8() == "Documents");
}

TEST_CASE("the Documents link is drawn again only when its count moved", "[documents][live]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	auto* const                link = app.root()->addNew<Wt::WAnchor>(Wt::WLink{"/documents"}, "Documents");
	std::optional<std::size_t> drawn;

	// Never drawn: drawn whatever the count, 0 included.
	CHECK(documents::update_documents_link(link, drawn, 0));
	CHECK(drawn == std::size_t{0});
	CHECK(link->attributeValue("aria-label").toUTF8() == "Documents");

	// A stand-in for "nothing was written": an unchanged count leaves it.
	link->setAttributeValue("aria-label", "untouched");
	CHECK_FALSE(documents::update_documents_link(link, drawn, 0));
	CHECK(link->attributeValue("aria-label").toUTF8() == "untouched");

	CHECK(documents::update_documents_link(link, drawn, 3));
	CHECK(drawn == std::size_t{3});
	CHECK(link->hasStyleClass("member-link-highlighted"));
	CHECK(link->attributeValue("aria-label").toUTF8() == "Documents, 3 highlighted");
	CHECK_FALSE(documents::update_documents_link(link, drawn, 3));
}

// Document links (spec 2026-12-17-document-links-design.md): a link among the
// files, its title opening the address in a new tab when it leads off the
// site, its meta line the host it names, highlighted and counted as a file.
namespace
{
	const std::string manual_address = "https://frc-manual.firstinspires.org/2027/manual.pdf";

	long long add_link(documents::document_db& db, long long heading, const std::string& title,
	                   documents::role_set roles, const std::string& url = manual_address)
	{
		const auto id = db.insert_link(
		  documents::document_fields{
		    .heading_id = heading, .title = title, .description = {}, .roles = roles, .url = url},
		  1);
		REQUIRE(id.has_value());
		return *id;
	}

	// The opening tag of the element whose id is `id`.
	std::string tag_of(const std::string& html, const std::string& id)
	{
		const auto start = at(html, "id=\"" + id + "\"");
		const auto open  = html.rfind('<', start);
		const auto close = html.find('>', start);
		REQUIRE(open != std::string::npos);
		REQUIRE(close != std::string::npos);
		return html.substr(open, close - open);
	}

	void raw_exec(const std::string& path, const std::string& sql)
	{
		Wt::Dbo::Session session;
		session.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path));
		Wt::Dbo::Transaction t{session};
		session.execute(sql);
		t.commit();
	}
} // namespace

TEST_CASE("document links: a parent sees a link among the files, opening in a new tab, with its host",
          "[documents][document_links]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-link-parent"};
	fixture.sign_in_as(auth::role::parent, "parent", "A Parent");
	documents::document_db db{fixture.db_path.string()};

	const auto h   = add_heading(db, "Game");
	const auto a   = add_document(db, h, "Rules summary", role_bit(auth::role::parent));
	const auto l   = add_link(db, h, "Game manual", role_bit(auth::role::parent));
	const auto b   = add_document(db, h, "Field drawings", role_bit(auth::role::parent));
	const auto key = std::to_string(l);

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  html = render(*view);

	const auto tag = tag_of(html, "document-link-" + key);
	INFO(tag);
	CHECK(tag.starts_with("<a "));
	CHECK(tag.find("href=\"" + manual_address + "\"") != std::string::npos);
	CHECK(tag.find("target=\"_blank\"") != std::string::npos);
	CHECK(tag.find("rel=\"noopener noreferrer\"") != std::string::npos);
	CHECK(tag.find("external-link") != std::string::npos);
	CHECK(tag.find("document-title") != std::string::npos);
	CHECK(tag.find("download") == std::string::npos);
	{
		const auto start = at(html, "id=\"document-link-" + key + "\"");
		const auto end   = html.find("</a>", start);
		REQUIRE(end != std::string::npos);
		CHECK(html.substr(start, end - start).find("(opens in a new tab)") != std::string::npos);
	}
	CHECK(text_of(*view, "document-meta-" + key) == "frc-manual.firstinspires.org");

	CHECK(at(html, "id=\"document-link-" + std::to_string(a) + "\"") < at(html, "id=\"document-link-" + key + "\""));
	CHECK(at(html, "id=\"document-link-" + key + "\"") < at(html, "id=\"document-link-" + std::to_string(b) + "\""));
	CHECK(text_of(*view, "documents-group-count-" + std::to_string(h)) == " (3 documents)");
}

TEST_CASE("document links: a role not ticked never sees the link", "[documents][document_links]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-link-student"};
	fixture.sign_in_as(auth::role::student, "student", "A Student");
	documents::document_db db{fixture.db_path.string()};

	const auto h = add_heading(db, "Game");
	const auto l = add_link(db, h, "Game manual", role_bit(auth::role::parent));

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  html = render(*view);
	CHECK(html.find("id=\"document-link-" + std::to_string(l) + "\"") == std::string::npos);
	CHECK(html.find("id=\"documents-group-" + std::to_string(h) + "\"") == std::string::npos);
	CHECK(html.find("Game manual") == std::string::npos);
}

TEST_CASE("document links: a link to this site opens in the same tab, unmarked", "[documents][document_links]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-link-own"};
	fixture.sign_in_as(auth::role::parent, "parent", "A Parent");
	documents::document_db db{fixture.db_path.string()};

	const auto h = add_heading(db, "Game");
	const auto l =
	  add_link(db, h, "Our robots", role_bit(auth::role::parent), "https://northtownrobotics.com/robots");

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  tag  = tag_of(render(*view), "document-link-" + std::to_string(l));
	INFO(tag);
	CHECK(tag.find("href=\"https://northtownrobotics.com/robots\"") != std::string::npos);
	CHECK(tag.find("target=") == std::string::npos);
	CHECK(tag.find("external-link") == std::string::npos);
	CHECK(tag.find("download") == std::string::npos);
}

TEST_CASE("document links: a stored address that is not a web address is drawn unlinked",
          "[documents][document_links]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-link-bad"};
	fixture.sign_in_as(auth::role::parent, "parent", "A Parent");
	documents::document_db db{fixture.db_path.string()};

	const auto h = add_heading(db, "Game");
	const auto l = add_link(db, h, "Game manual", role_bit(auth::role::parent));
	raw_exec(fixture.db_path.string(),
	         "update \"document\" set url = 'javascript:alert(1)' where id = " + std::to_string(l));

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  html = render(*view);
	const auto  tag  = tag_of(html, "document-link-" + std::to_string(l));
	INFO(tag);
	CHECK_FALSE(tag.starts_with("<a"));
	CHECK(tag.find("href") == std::string::npos);
	CHECK(html.find("javascript:") == std::string::npos);
	CHECK(text_of(*view, "document-link-" + std::to_string(l)) == "Game manual");
}

TEST_CASE(
  "document links: a highlighted link is listed in Highlighted with its dot, and counts for the link and the "
  "bell",
  "[documents][document_links]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture         fixture{"documents-view-link-highlight"};
	const auto             parent = fixture.sign_in_as(auth::role::parent, "parent", "A Parent");
	documents::document_db db{fixture.db_path.string()};

	const auto h = add_heading(db, "Game");
	const auto l = add_link(db, h, "Game manual", role_bit(auth::role::parent));
	REQUIRE(db.mark_seen(parent, minutes_ago(10)));
	highlight(db, l, 5);
	const auto key = std::to_string(l);

	const auto reads   = documents::read_documents(db, parent);
	const auto view_of = documents::highlights_for(fixture.session, reads.documents, reads.roles, reads.seen_at,
	                                               Wt::WDateTime::currentDateTime());
	CHECK(view_of.counted == 1);
	CHECK(view_of.unseen == std::set<long long>{l});
	CHECK(documents::documents_link_for(view_of.counted).name == "Documents, 1 highlighted");

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  html = render(*view);
	const auto  tag  = tag_of(html, "highlighted-document-link-" + key);
	INFO(tag);
	CHECK(tag.find("href=\"" + manual_address + "\"") != std::string::npos);
	CHECK(tag.find("target=\"_blank\"") != std::string::npos);
	CHECK(tag.find("external-link") != std::string::npos);
	CHECK(tag.find("aria-describedby=\"highlighted-document-unseen-text-" + key + "\"") != std::string::npos);
	CHECK(html.find("id=\"highlighted-document-unseen-" + key + "\"") != std::string::npos);
	CHECK(text_of(*view, "documents-highlighted-count") == " (1 document)");
	CHECK(text_of(*view, "highlighted-document-meta-" + key) == "frc-manual.firstinspires.org");
}

TEST_CASE("document links: a stored address with an inner or trailing space is drawn unlinked",
          "[documents][document_links]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"documents-view-link-spaced"};
	fixture.sign_in_as(auth::role::parent, "parent", "A Parent");
	documents::document_db db{fixture.db_path.string()};

	const auto h     = add_heading(db, "Game");
	const auto inner = add_link(db, h, "Inner space", role_bit(auth::role::parent));
	const auto trail = add_link(db, h, "Trailing space", role_bit(auth::role::parent));
	raw_exec(fixture.db_path.string(),
	         "update \"document\" set url = 'https://frc-manual.firstinspires.org/2027/the "
	         "manual.pdf' where id = " +
	           std::to_string(inner));
	raw_exec(fixture.db_path.string(),
	         "update \"document\" set url = '" + manual_address + " ' where id = " + std::to_string(trail));

	auto        ctx  = fixture.context();
	auto* const view = app.root()->addNew<documents::documents_view>(ctx, db);
	const auto  html = render(*view);
	for(const auto [id, title]: {std::pair{inner, "Inner space"}, std::pair{trail, "Trailing space"}})
	{
		const auto tag = tag_of(html, "document-link-" + std::to_string(id));
		INFO(tag);
		CHECK_FALSE(tag.starts_with("<a"));
		CHECK(tag.find("href") == std::string::npos);
		CHECK(text_of(*view, "document-link-" + std::to_string(id)) == title);
	}
	CHECK(html.find("frc-manual.firstinspires.org/2027") == std::string::npos);
}
