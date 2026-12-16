#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "admin_test_fixture.hpp"
#include "documents/document_db.hpp"
#include "documents/documents_view.hpp"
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
