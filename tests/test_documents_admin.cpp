#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WPushButton.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "admin/documents_admin.hpp"
#include "admin_test_fixture.hpp"
#include "auth/role.hpp"
#include "documents/document_db.hpp"
#include "documents/document_store.hpp"
#include "widgets/modal_dialog.hpp"

// The Site admin Documents tab (spec 2026-12-07-team-documents-design.md,
// "The Site admin tab"): headings and their documents in order, moved,
// renamed and deleted, every press re-checked, and a row or heading another
// session removed answered with its sentence.
namespace
{
	using documents::role_bit;

	struct documents_admin_fixture
	{
		editor_fixture         fixture{"documents-admin"};
		documents::document_db db{fixture.db_path.string()};
		long long              coach_id{0};

		documents_admin_fixture() { coach_id = fixture.sign_in_as(auth::role::coach, "coach", "Coach Rivera"); }

		std::unique_ptr<Wt::WWidget> open(const std::string& path = "/admin/documents")
		{
			auto ctx      = fixture.context();
			ctx.documents = &db;
			auto widget   = admin::make_documents_screen(path, ctx);
			REQUIRE(widget != nullptr);
			return widget;
		}

		long long heading(const std::string& title)
		{
			const auto id = db.add_heading(title);
			REQUIRE(id.has_value());
			return *id;
		}

		// A document with its file, as an upload leaves it.
		long long document(long long heading_id, const std::string& title)
		{
			const auto id = db.insert_document(
			  documents::document_fields{.heading_id = heading_id, .title = title, .description = {},
			                             .roles = role_bit(auth::role::parent)},
			  title + ".pdf", "pdf", 2048, coach_id);
			REQUIRE(id.has_value());
			const auto path = documents::stored_path(fixture.media_root, *id, "pdf");
			std::filesystem::create_directories(path.parent_path());
			std::ofstream{path, std::ios::binary} << "%PDF-1.4";
			return *id;
		}
	};

	// Where `needle` first appears in `html`, failing the test when it does not.
	std::size_t at(const std::string& html, const std::string& needle)
	{
		const auto pos = html.find(needle);
		INFO(needle);
		REQUIRE(pos != std::string::npos);
		return pos;
	}

	bool has(const std::string& html, const std::string& needle) { return html.find(needle) != std::string::npos; }

	std::string summary(Wt::WWidget& root) { return text_of(root, "documents-admin-summary"); }
} // namespace

TEST_CASE("the tab lists headings and their documents in order, with their ids", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	documents_admin_fixture    f;

	const auto trips = f.heading("Field trips");
	const auto forms = f.heading("Forms");
	const auto slip  = f.document(trips, "Permission slip");
	const auto list  = f.document(trips, "Packing list");
	const auto med   = f.document(forms, "Medical form");

	auto       screen = f.open();
	const auto html   = render(*screen);
	const auto t      = std::to_string(trips);
	const auto o      = std::to_string(forms);

	// One h1, the frame's, and Documents the current tab.
	CHECK(has(html, ">Documents</h1>"));
	CHECK(at(html, "id=\"documents-heading-" + t + "\"") < at(html, "id=\"documents-heading-" + o + "\""));
	CHECK(at(html, "id=\"documents-row-" + std::to_string(slip) + "\"") <
	      at(html, "id=\"documents-row-" + std::to_string(list) + "\""));
	CHECK(at(html, "id=\"documents-row-" + std::to_string(list) + "\"") < at(html, "id=\"documents-heading-" + o + "\""));
	CHECK(at(html, "id=\"documents-heading-" + o + "\"") < at(html, "id=\"documents-row-" + std::to_string(med) + "\""));

	for(const auto* suffix: {"up-", "down-", "rename-", "delete-"})
	{
		CHECK(has(html, "id=\"documents-heading-" + std::string{suffix} + t + "\""));
	}
	for(const auto* suffix: {"up-", "down-", "edit-", "delete-"})
	{
		CHECK(has(html, "id=\"documents-" + std::string{suffix} + std::to_string(slip) + "\""));
	}
	CHECK(has(html, "id=\"documents-add-heading\""));
	CHECK(has(html, "id=\"documents-add\""));
	// Each table is captioned, and the roles are drawn as labels.
	CHECK(has(html, "<caption"));
	CHECK(has(html, "Documents under Field trips"));
	CHECK(has(html, ">Parents<"));
	CHECK(has(html, "PDF, 2.0 KB"));
}

TEST_CASE("Move down then Move up restores the order of headings and of documents", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	documents_admin_fixture    f;

	const auto first  = f.heading("First");
	const auto second = f.heading("Second");
	const auto a      = f.document(first, "Alpha");
	const auto b      = f.document(first, "Beta");
	auto       screen = f.open();

	const auto heading_order = [&] {
		std::vector<long long> ids;
		for(const auto& h: f.db.headings())
		{
			ids.push_back(h.id);
		}
		return ids;
	};
	const auto document_order = [&] {
		std::vector<long long> ids;
		for(const auto& d: f.db.documents())
		{
			ids.push_back(d.id);
		}
		return ids;
	};

	click(*screen, "documents-heading-down-" + std::to_string(first));
	CHECK(heading_order() == std::vector<long long>{second, first});
	CHECK(at(render(*screen), "documents-heading-" + std::to_string(second)) <
	      at(render(*screen), "documents-heading-" + std::to_string(first)));
	click(*screen, "documents-heading-up-" + std::to_string(first));
	CHECK(heading_order() == std::vector<long long>{first, second});

	click(*screen, "documents-down-" + std::to_string(a));
	CHECK(document_order() == std::vector<long long>{b, a});
	click(*screen, "documents-up-" + std::to_string(a));
	CHECK(document_order() == std::vector<long long>{a, b});

	// At an end the move that would leave it is not offered.
	auto* const top = find_by_id<Wt::WPushButton>(*screen, "documents-heading-up-" + std::to_string(first));
	REQUIRE(top != nullptr);
	CHECK_FALSE(top->isEnabled());
}

TEST_CASE("a heading with documents under it is not deleted", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	documents_admin_fixture    f;

	const auto trips = f.heading("Field trips");
	f.document(trips, "Permission slip");
	auto screen = f.open();

	click(*screen, "documents-heading-delete-" + std::to_string(trips));
	CHECK(summary(*screen) == "Move or delete its documents first.");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*screen, "documents-confirm")->is_open());
	CHECK(f.db.headings().size() == 1);
}

TEST_CASE("an empty heading is deleted behind its question", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	documents_admin_fixture    f;

	const auto empty = f.heading("Old heading");
	auto       screen = f.open();

	click(*screen, "documents-heading-delete-" + std::to_string(empty));
	REQUIRE(find_by_id<ui::modal_dialog>(*screen, "documents-confirm")->is_open());
	click(*screen, "documents-delete-heading-action");
	CHECK(f.db.headings().empty());
	CHECK_FALSE(has(render(*screen), "documents-heading-" + std::to_string(empty) + "\""));
}

TEST_CASE("a document deleted elsewhere before Delete is confirmed says so, and its row is gone",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	documents_admin_fixture    f;

	const auto trips = f.heading("Field trips");
	const auto slip  = f.document(trips, "Permission slip");
	auto       screen = f.open();

	click(*screen, "documents-delete-" + std::to_string(slip));
	REQUIRE(find_by_id<ui::modal_dialog>(*screen, "documents-confirm")->is_open());
	CHECK(has(render(*screen), "Delete Permission slip?"));
	CHECK(has(render(*screen), "Members will no longer be able to download it."));

	// Another coach's session deletes it first.
	REQUIRE(documents::remove_document(f.db, f.fixture.media_root, slip).has_value());

	click(*screen, "documents-delete-document-action");
	CHECK(summary(*screen) == "That document no longer exists.");
	CHECK_FALSE(has(render(*screen), "documents-row-" + std::to_string(slip)));
}

TEST_CASE("a document is deleted, row and file", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	documents_admin_fixture    f;

	const auto trips = f.heading("Field trips");
	const auto slip  = f.document(trips, "Permission slip");
	const auto file  = documents::stored_path(f.fixture.media_root, slip, "pdf");
	REQUIRE(std::filesystem::exists(file));
	auto screen = f.open();

	click(*screen, "documents-delete-" + std::to_string(slip));
	click(*screen, "documents-delete-document-action");
	CHECK_FALSE(f.db.find(slip).has_value());
	CHECK_FALSE(std::filesystem::exists(file));
	CHECK_FALSE(has(render(*screen), "documents-row-" + std::to_string(slip)));
}

TEST_CASE("a heading is added and renamed in the popup", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	documents_admin_fixture    f;
	auto                       screen = f.open();

	click(*screen, "documents-add-heading");
	REQUIRE(find_by_id<ui::modal_dialog>(*screen, "documents-heading-dialog")->is_open());
	// Nothing typed: the heading's own sentence, and the popup stays.
	click(*screen, "documents-heading-save");
	CHECK(text_of(*screen, "documents-heading-dialog-summary") == "Give the heading a title.");
	CHECK(f.db.headings().empty());

	type_into(*screen, "documents-heading-title", "  Field trips ");
	click(*screen, "documents-heading-save");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*screen, "documents-heading-dialog")->is_open());
	REQUIRE(f.db.headings().size() == 1);
	const auto id = f.db.headings().front().id;
	CHECK(f.db.headings().front().title == "Field trips");
	CHECK(has(render(*screen), "documents-heading-" + std::to_string(id) + "\""));

	click(*screen, "documents-heading-rename-" + std::to_string(id));
	type_into(*screen, "documents-heading-title", "Trips");
	click(*screen, "documents-heading-save");
	CHECK(f.db.headings().front().title == "Trips");
	CHECK(has(render(*screen), ">Trips<"));
}

TEST_CASE("a heading renamed after another session deleted it says so, and is gone", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	documents_admin_fixture    f;

	const auto old   = f.heading("Old heading");
	auto       screen = f.open();

	click(*screen, "documents-heading-rename-" + std::to_string(old));
	REQUIRE(find_by_id<ui::modal_dialog>(*screen, "documents-heading-dialog")->is_open());
	REQUIRE(f.db.delete_heading(old).has_value());

	type_into(*screen, "documents-heading-title", "New name");
	click(*screen, "documents-heading-save");
	CHECK(summary(*screen) == "That heading no longer exists.");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*screen, "documents-heading-dialog")->is_open());
	CHECK_FALSE(has(render(*screen), "documents-heading-" + std::to_string(old) + "\""));
}

TEST_CASE("a press after the viewer lost administer_site changes nothing", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	documents_admin_fixture    f;

	const auto first  = f.heading("First");
	const auto second = f.heading("Second");
	auto       screen = f.open();

	f.fixture.demote(f.coach_id, auth::role::mentor);
	click(*screen, "documents-heading-down-" + std::to_string(first));
	CHECK(f.db.headings().front().id == first);
	CHECK(f.db.headings().back().id == second);
	CHECK(summary(*screen).find("you are no longer permitted to manage team documents") != std::string::npos);
}

TEST_CASE("a press after the account is gone signs out and changes nothing", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	documents_admin_fixture    f;

	const auto first = f.heading("First");
	f.heading("Second");
	auto screen = f.open();

	f.fixture.remove_account(f.coach_id);
	click(*screen, "documents-heading-down-" + std::to_string(first));
	CHECK(f.fixture.signed_out);
	CHECK(f.db.headings().front().id == first);
}

TEST_CASE("the no-JavaScript pages answer on their paths and nowhere else", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	documents_admin_fixture    f;

	const auto trips = f.heading("Field trips");
	const auto slip  = f.document(trips, "Permission slip");
	const auto t     = std::to_string(trips);
	const auto s     = std::to_string(slip);

	CHECK(has(render(*f.open("/admin/documents/headings/new")), "id=\"documents-heading-title\""));
	CHECK(has(render(*f.open("/admin/documents/headings/" + t)), "value=\"Field trips\""));
	CHECK(has(render(*f.open("/admin/documents/headings/" + t + "/delete")), "Move or delete its documents first."));
	CHECK(has(render(*f.open("/admin/documents/" + s + "/delete")), "id=\"documents-delete-document-action\""));

	auto ctx      = f.fixture.context();
	ctx.documents = &f.db;
	for(const auto* path: {"/admin/documents/", "/admin/documents/headings", "/admin/documents/headings/x",
	                       "/admin/documents/headings/" "1/x", "/admin/documents/x/delete", "/admin/documents/1/delete/x"})
	{
		INFO(path);
		CHECK(admin::make_documents_screen(path, ctx) == nullptr);
	}
	// No store, no screen: routing's 404.
	CHECK(admin::make_documents_screen("/admin/documents", f.fixture.context()) == nullptr);
}

TEST_CASE("the delete page deletes the document and the heading page renames", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	documents_admin_fixture    f;

	const auto trips = f.heading("Field trips");
	const auto slip  = f.document(trips, "Permission slip");

	auto page = f.open("/admin/documents/" + std::to_string(slip) + "/delete");
	click(*page, "documents-delete-document-action");
	CHECK_FALSE(f.db.find(slip).has_value());

	auto rename = f.open("/admin/documents/headings/" + std::to_string(trips));
	type_into(*rename, "documents-heading-title", "Trips");
	click(*rename, "documents-heading-save");
	CHECK(f.db.headings().front().title == "Trips");

	auto heading_delete = f.open("/admin/documents/headings/" + std::to_string(trips) + "/delete");
	click(*heading_delete, "documents-delete-heading-action");
	CHECK(f.db.headings().empty());
}
