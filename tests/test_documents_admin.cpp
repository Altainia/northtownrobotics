#include <Wt/Test/WTestEnvironment.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WComboBox.h>
#include <Wt/WFileUpload.h>
#include <Wt/WPushButton.h>
#include <Wt/WRadioButton.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <regex>
#include <string>
#include <utility>
#include <vector>

#include "admin/documents_admin.hpp"
#include "admin/list_order.hpp"
#include "admin_test_fixture.hpp"
#include "auth/role.hpp"
#include "documents/document_db.hpp"
#include "documents/document_store.hpp"
#include "media/request_limit.hpp"
#include "request_limit_guard.hpp"
#include "tasks/attachment_limits.hpp"
#include "widgets/form_switch.hpp"
#include "widgets/modal_dialog.hpp"
#include "toast_capture.hpp"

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
			  documents::document_fields{
			    .heading_id = heading_id, .title = title, .description = {}, .roles = role_bit(auth::role::parent)},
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

	bool has(const std::string& html, const std::string& needle)
	{
		return html.find(needle) != std::string::npos;
	}

	std::string summary(Wt::WWidget& root)
	{
		return text_of(root, "documents-admin-summary");
	}
} // namespace

TEST_CASE("the tab lists headings and their documents in order, with their ids", "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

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
	CHECK(at(html, "id=\"documents-row-" + std::to_string(list) + "\"") <
	      at(html, "id=\"documents-heading-" + o + "\""));
	CHECK(at(html, "id=\"documents-heading-" + o + "\"") <
	      at(html, "id=\"documents-row-" + std::to_string(med) + "\""));

	for(const auto* suffix: {"up-", "down-", "rename-", "delete-"})
	{
		CHECK(has(html, "id=\"documents-heading-" + std::string{suffix} + t + "\""));
	}
	for(const auto* suffix: {"up-", "down-", "edit-", "delete-"})
	{
		CHECK(has(html, "id=\"documents-" + std::string{suffix} + std::to_string(slip) + "\""));
	}
	CHECK(has(html, "id=\"documents-add-heading\""));
	CHECK(has(html, "id=\"documents-add-" + t + "\""));
	CHECK(has(html, "id=\"documents-add-" + o + "\""));
	CHECK_FALSE(has(html, "id=\"documents-add\""));
	// Each table is captioned, and the roles are drawn as labels.
	CHECK(has(html, "<caption"));
	CHECK(has(html, "Documents under Field trips"));
	CHECK(has(html, ">Parents<"));
	CHECK(has(html, "PDF, 2.0 KB"));
}

TEST_CASE("Move down then Move up restores the order of headings and of documents", "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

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
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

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
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto empty  = f.heading("Old heading");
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
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto trips  = f.heading("Field trips");
	const auto slip   = f.document(trips, "Permission slip");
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
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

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
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	auto                        screen = f.open();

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
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto old    = f.heading("Old heading");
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
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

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
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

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
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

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
	                       "/admin/documents/headings/"
	                       "1/x",
	                       "/admin/documents/x/delete", "/admin/documents/1/delete/x"})
	{
		INFO(path);
		CHECK(admin::make_documents_screen(path, ctx) == nullptr);
	}
	// No store, no screen: routing's 404.
	CHECK(admin::make_documents_screen("/admin/documents", f.fixture.context()) == nullptr);
}

TEST_CASE("the delete page deletes the document and the heading page renames", "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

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

// ── Adding and editing a document (Task 6) ──────────────────────────────────

namespace
{
	void tick(Wt::WWidget& root, const std::string& id, bool on = true)
	{
		auto* const box = find_by_id<Wt::WCheckBox>(root, id);
		REQUIRE(box != nullptr);
		box->setChecked(on);
	}

	admin::document_form& form_in(Wt::WWidget& root)
	{
		auto* const form = find_by_id<admin::document_form>(root, "documents-form");
		REQUIRE(form != nullptr);
		return *form;
	}

	std::string read_bytes(const std::filesystem::path& path)
	{
		std::ifstream in{path, std::ios::binary};
		return std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
	}

	std::string value_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const control = find_by_id<Wt::WFormWidget>(root, id);
		REQUIRE(control != nullptr);
		return control->valueText().toUTF8();
	}

	const std::string pdf = "%PDF-1.4 the permission slip";
} // namespace

TEST_CASE("with no heading yet the page says to add one and offers no Add document", "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	auto                        screen = f.open();

	const auto html = render(*screen);
	CHECK(has(html, "Add a heading, then add documents under it."));
	CHECK_FALSE(has(html, "id=\"documents-add\""));
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());
}

TEST_CASE("the add popup holds every field, and each refusal is said on its field with the rest kept",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  trips  = f.heading("Field trips");
	auto                        screen = f.open();

	click(*screen, "documents-add-" + std::to_string(trips));
	REQUIRE(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());
	const auto html = render(*screen);
	for(const auto* id: {"documents-file", "documents-title", "documents-description", "documents-heading-select",
	                     "documents-role-student", "documents-role-parent", "documents-role-mentor",
	                     "documents-role-coach", "documents-role-admin", "documents-upload-note", "documents-save"})
	{
		INFO(id);
		CHECK(has(html, "id=\"" + std::string{id} + "\""));
	}
	CHECK(has(html, "Files are shared exactly as uploaded, including any location a camera saved in a photo."));
	// The types and limit behind the File field's "?", not a line under it.
	CHECK(text_of(*screen, "documents-file-help-text") ==
	      "PDF, Word, Excel, PowerPoint, CSV, Text, STEP, STL, F3D or an image (JPEG, PNG, WebP, SVG), up to " +
	        std::to_string(tasks::attachment_ceiling_mb()) + " MB.");
	CHECK(find_by_id<Wt::WPushButton>(*screen, "documents-file-help-button") != nullptr);
	CHECK_FALSE(has(html, "documents-file-hint"));
	CHECK(has(html, ">Who can open it<"));
	// No Everyone: All and None, a joined pair before the five.
	CHECK_FALSE(has(html, "documents-role-everyone"));
	CHECK_FALSE(has(html, "data-roles-everyone"));
	CHECK(std::regex_search(html, std::regex{"<div[^>]*role=\"group\"[^>]*aria-label=\"Select roles\"|<div[^>]*"
	                                         "aria-label=\"Select roles\"[^>]*role=\"group\""}));
	REQUIRE(find_by_id<Wt::WPushButton>(*screen, "documents-roles-first") != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*screen, "documents-roles-first")->text().toUTF8() == "All");
	REQUIRE(find_by_id<Wt::WPushButton>(*screen, "documents-roles-second") != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*screen, "documents-roles-second")->text().toUTF8() == "None");
	CHECK(has(html, "data-roles-set=\"all\""));
	CHECK(has(html, "data-roles-set=\"none\""));
	CHECK(at(html, "id=\"documents-roles-first\"") < at(html, "id=\"documents-role-student\""));
	for(const auto* id: {"student", "parent", "mentor", "coach", "admin"})
	{
		INFO(id);
		const auto box = find_by_id<Wt::WCheckBox>(*screen, "documents-role-" + std::string{id});
		REQUIRE(box != nullptr);
		CHECK(dynamic_cast<ui::form_switch*>(box) != nullptr);
		CHECK(std::regex_search(html, std::regex{"<label[^>]*for=\"documents-role-" + std::string{id} + "\""}));
	}
	CHECK(at(html, ">Students<") < at(html, ">Parents<"));
	CHECK(at(html, ">Parents<") < at(html, ">Mentors<"));
	CHECK(at(html, ">Mentors<") < at(html, ">Coaches<"));
	CHECK(at(html, ">Coaches<") < at(html, ">Admins<"));

	// No file: said on the file, and the title and the tick kept.
	type_into(*screen, "documents-title", "Permission slip");
	tick(*screen, "documents-role-parent");
	click(*screen, "documents-save");
	CHECK(text_of(*screen, "documents-file-error") == "Choose a file to upload.");
	CHECK(value_of(*screen, "documents-title") == "Permission slip");
	CHECK(find_by_id<Wt::WCheckBox>(*screen, "documents-role-parent")->isChecked());
	CHECK(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());

	// No title.
	type_into(*screen, "documents-title", "   ");
	form_in(*screen).deliver("slip.pdf", pdf);
	CHECK(text_of(*screen, "documents-title-error") == "Give the document a title.");
	CHECK(text_of(*screen, "documents-file-error").empty());
	CHECK(find_by_id<Wt::WCheckBox>(*screen, "documents-role-parent")->isChecked());

	// No role.
	type_into(*screen, "documents-title", "Permission slip");
	tick(*screen, "documents-role-parent", false);
	form_in(*screen).deliver("slip.pdf", pdf);
	CHECK(text_of(*screen, "documents-roles-error") == "Choose at least one role.");
	CHECK(text_of(*screen, "documents-title-error").empty());
	CHECK(value_of(*screen, "documents-title") == "Permission slip");

	// A file of a kind not taken, and one named as an image that is not one.
	tick(*screen, "documents-role-parent");
	form_in(*screen).deliver("setup.exe", "MZ");
	CHECK(text_of(*screen, "documents-file-error") ==
	      "That file type is not accepted. Accepted: PDF, Word, Excel, PowerPoint, CSV, Text, STEP, STL, F3D and "
	      "images (JPEG, PNG, WebP, SVG).");
	form_in(*screen).deliver("photo.jpg", "not a picture");
	CHECK(text_of(*screen, "documents-file-error") == "That file is named as an image but is not one.");

	CHECK(f.db.documents().empty());
	CHECK(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());
}

TEST_CASE("a heading deleted while the form was open is refused, and the Heading select no longer offers it",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	f.heading("Forms");
	const auto trips = f.heading("Field trips");
	f.heading("Robots");
	auto screen = f.open();

	click(*screen, "documents-add-" + std::to_string(trips));
	type_into(*screen, "documents-title", "Permission slip");
	find_by_id<Wt::WComboBox>(*screen, "documents-heading-select")->setCurrentIndex(1);
	tick(*screen, "documents-role-parent");
	// Another session deletes Field trips, empty, while the popup is open.
	REQUIRE(f.db.delete_heading(trips).has_value());
	form_in(*screen).deliver("slip.pdf", pdf);

	CHECK(text_of(*screen, "documents-heading-select-error") == "That heading no longer exists.");
	CHECK(f.db.documents().empty());
	REQUIRE(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());
	auto* const select = find_by_id<Wt::WComboBox>(*screen, "documents-heading-select");
	REQUIRE(select != nullptr);
	REQUIRE(select->count() == 2);
	CHECK(select->itemText(0).toUTF8() == "Forms");
	CHECK(select->itemText(1).toUTF8() == "Robots");
	CHECK(value_of(*screen, "documents-title") == "Permission slip");

	// Saved again, it goes under the heading the select now shows.
	select->setCurrentIndex(1);
	form_in(*screen).deliver("slip.pdf", pdf);
	const auto docs = f.db.documents();
	REQUIRE(docs.size() == 1);
	CHECK(docs.front().heading_id == f.db.headings().back().id);
}

TEST_CASE("a valid add creates the row and the file, byte for byte, and closes the popup", "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	f.heading("Forms");
	const auto trips  = f.heading("Field trips");
	auto       screen = f.open();

	click(*screen, "documents-add-" + std::to_string(trips));
	type_into(*screen, "documents-title", "  Permission slip ");
	type_into(*screen, "documents-description", "Sign and return by Friday.");
	find_by_id<Wt::WComboBox>(*screen, "documents-heading-select")->setCurrentIndex(1);
	tick(*screen, "documents-role-parent");
	tick(*screen, "documents-role-mentor");
	form_in(*screen).deliver("C:\\fakepath\\slip.pdf", pdf);

	const auto docs = f.db.documents();
	REQUIRE(docs.size() == 1);
	const auto& d = docs.front();
	CHECK(d.title == "Permission slip");
	CHECK(d.description == "Sign and return by Friday.");
	CHECK(d.heading_id == trips);
	CHECK(d.roles == (role_bit(auth::role::parent) | role_bit(auth::role::mentor)));
	CHECK(d.kind == "pdf");
	CHECK(d.uploaded_by == f.coach_id);
	CHECK(read_bytes(documents::stored_path(f.fixture.media_root, d.id, "pdf")) == pdf);

	CHECK_FALSE(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());
	CHECK(has(render(*screen), "id=\"documents-row-" + std::to_string(d.id) + "\""));
	CHECK(test_support::toast_said() == "Added Permission slip.");
}

TEST_CASE("a file over the limit is refused with the limit, and one the server refused with the server's",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment        environment;
	Wt::WApplication                  app{environment};
	test_support::toast_capture       toasts;
	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(4LL * 1024 * 1024);

	documents_admin_fixture f;
	const auto              trips  = f.heading("Field trips");
	auto                    screen = f.open();
	click(*screen, "documents-add-" + std::to_string(trips));
	type_into(*screen, "documents-title", "Plan");
	tick(*screen, "documents-role-parent");

	// 4 MB less the 2 MB margin: 2 MB is the largest.
	form_in(*screen).deliver("plan.pdf", "%PDF" + std::string(2 * 1024 * 1024, 'x'));
	CHECK(text_of(*screen, "documents-file-error") == "This file is larger than the limit of 2 MB.");
	CHECK(f.db.documents().empty());

	media::set_max_request_bytes(20LL * 1024 * 1024);
	auto* const upload = find_by_id<Wt::WFileUpload>(*screen, "documents-file");
	REQUIRE(upload != nullptr);
	upload->fileTooLarge().emit(21LL * 1024 * 1024);
	CHECK(text_of(*screen, "documents-file-error") ==
	      "That file is larger than the server accepts (20 MB). Nothing was uploaded.");
	CHECK(value_of(*screen, "documents-title") == "Plan");
}

TEST_CASE("edit changes title, description, heading and roles, and never offers a file", "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	f.heading("Field trips");
	const auto forms  = f.heading("Forms");
	const auto slip   = f.document(f.db.headings().front().id, "Permission slip");
	auto       screen = f.open();

	click(*screen, "documents-edit-" + std::to_string(slip));
	REQUIRE(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());
	const auto html = render(*screen);
	CHECK_FALSE(has(html, "id=\"documents-file\""));
	CHECK_FALSE(has(html, "id=\"documents-upload-note\""));
	CHECK(value_of(*screen, "documents-title") == "Permission slip");
	CHECK(find_by_id<Wt::WCheckBox>(*screen, "documents-role-parent")->isChecked());
	CHECK_FALSE(find_by_id<Wt::WCheckBox>(*screen, "documents-role-student")->isChecked());

	type_into(*screen, "documents-title", "Signed slip");
	type_into(*screen, "documents-description", "Bring it Monday.");
	find_by_id<Wt::WComboBox>(*screen, "documents-heading-select")->setCurrentIndex(1);
	tick(*screen, "documents-role-student");
	click(*screen, "documents-save");

	const auto d = f.db.find(slip);
	REQUIRE(d.has_value());
	CHECK(d->title == "Signed slip");
	CHECK(d->description == "Bring it Monday.");
	CHECK(d->heading_id == forms);
	CHECK(d->roles == (role_bit(auth::role::student) | role_bit(auth::role::parent)));
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());
	CHECK(test_support::toast_said() == "Saved Signed slip.");
}

TEST_CASE("an edit saved after another session deleted the document says so, and closes", "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  trips  = f.heading("Field trips");
	const auto                  slip   = f.document(trips, "Permission slip");
	auto                        screen = f.open();

	click(*screen, "documents-edit-" + std::to_string(slip));
	REQUIRE(documents::remove_document(f.db, f.fixture.media_root, slip).has_value());
	click(*screen, "documents-save");
	CHECK(summary(*screen) == "That document no longer exists.");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());
	CHECK_FALSE(has(render(*screen), "documents-row-" + std::to_string(slip)));
}

namespace
{
	// Stands in for Wt's progressive bootstrap: a page rendered as plain HTML,
	// then upgraded, calls enableAjax() down the widget tree.
	struct upgradable_host: Wt::WContainerWidget
	{
		void upgrade() { enableAjax(); }
	};
} // namespace

TEST_CASE("the add page loaded without scripts gains the upload preview when scripts arrive", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	f.heading("Field trips");

	upgradable_host host;
	host.addWidget(f.open("/admin/documents/new"));
	CHECK(has(render(host), "id=\"documents-file\""));
	CHECK_FALSE(has(render(host), "id=\"documents-file-preview\""));

	environment.setAjax(true);
	host.upgrade();
	const auto html = render(host);
	CHECK(has(html, "id=\"documents-file-preview\""));
	CHECK(has(html, "id=\"documents-file-preview-fallback\""));
	// Built once: a second upgrade adds nothing.
	host.upgrade();
	const auto again = render(host);
	CHECK(again.find("id=\"documents-file-preview\"") == again.rfind("id=\"documents-file-preview\""));
}

TEST_CASE("the no-JavaScript add and edit pages", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	// No heading yet: said, and no form.
	{
		const auto html = render(*f.open("/admin/documents/new"));
		CHECK(has(html, "Add a heading first."));
		CHECK_FALSE(has(html, "id=\"documents-file\""));
	}

	const auto trips = f.heading("Field trips");
	const auto slip  = f.document(trips, "Permission slip");
	{
		const auto html = render(*f.open("/admin/documents/new"));
		CHECK(has(html, "id=\"documents-file\""));
		CHECK(has(html, "id=\"documents-upload-note\""));
		CHECK(has(html, "id=\"documents-back\""));
		// All and None only with scripts, and no sentence in their place.
		CHECK_FALSE(has(html, "documents-roles-first"));
		CHECK_FALSE(has(html, "documents-roles-second"));
		CHECK_FALSE(has(html, "Select roles"));
		CHECK_FALSE(has(html, "documents-role-everyone"));
		CHECK_FALSE(has(html, "script-needed"));
	}
	auto edit = f.open("/admin/documents/" + std::to_string(slip));
	CHECK_FALSE(has(render(*edit), "id=\"documents-file\""));
	type_into(*edit, "documents-title", "Signed slip");
	tick(*edit, "documents-role-student");
	click(*edit, "documents-save");
	CHECK(f.db.find(slip)->title == "Signed slip");
	CHECK(f.db.find(slip)->roles == (role_bit(auth::role::student) | role_bit(auth::role::parent)));

	// Saving with no file, without JavaScript: said on the file.
	auto add = f.open("/admin/documents/new");
	type_into(*add, "documents-title", "Plan");
	tick(*add, "documents-role-parent");
	click(*add, "documents-save");
	CHECK(text_of(*add, "documents-file-error") == "Choose a file to upload.");

	// A document that is gone.
	CHECK(has(render(*f.open("/admin/documents/999999")), "That document no longer exists."));
}

TEST_CASE("a heading rename held up by a busy database keeps the popup and the typing", "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  trips  = f.heading("Field trips");
	auto                        screen = f.open();

	click(*screen, "documents-heading-rename-" + std::to_string(trips));
	type_into(*screen, "documents-heading-title", "Trips");
	{
		// Another connection holds the write past the busy timeout.
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(f.fixture.db_path.string()));
		Wt::Dbo::Transaction held{other};
		other.execute("create table if not exists held_write_probe (x integer)");
		other.execute("insert into held_write_probe (x) values (1)");
		click(*screen, "documents-heading-save");
		held.commit();
	}
	CHECK(find_by_id<ui::modal_dialog>(*screen, "documents-heading-dialog")->is_open());
	CHECK(text_of(*screen, "documents-heading-dialog-summary") ==
	      documents::heading_sentence_for(documents::document_error::busy));
	CHECK(value_of(*screen, "documents-heading-title") == "Trips");
	CHECK(f.db.headings().front().title == "Field trips");
}

TEST_CASE("a heading delete refused for its documents shows the documents another session added",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  trips  = f.heading("Field trips");
	auto                        screen = f.open();

	const auto slip = f.document(trips, "Permission slip");
	click(*screen, "documents-heading-delete-" + std::to_string(trips));
	CHECK(summary(*screen) == "Move or delete its documents first.");
	CHECK(has(render(*screen), "id=\"documents-row-" + std::to_string(slip) + "\""));
}

TEST_CASE("a document delete refused at commit says nothing changed, and keeps the row and the file",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  trips  = f.heading("Field trips");
	const auto                  slip   = f.document(trips, "Permission slip");
	const auto                  file   = documents::stored_path(f.fixture.media_root, slip, "pdf");
	auto                        screen = f.open();

	click(*screen, "documents-delete-" + std::to_string(slip));
	{
		// Another connection holds a read past the busy timeout: the delete
		// takes the write lock and runs, and only its COMMIT is refused.
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(f.fixture.db_path.string()));
		Wt::Dbo::Transaction held{other};
		other.query<int>("select count(*) from sqlite_master").resultValue();
		CHECK_NOTHROW(click(*screen, "documents-delete-document-action"));
		held.commit();
	}
	CHECK(summary(*screen) == "That could not be done just now, so nothing changed. Try again in a moment.");
	CHECK(has(render(*screen), "id=\"documents-row-" + std::to_string(slip) + "\""));
	CHECK(std::filesystem::exists(file));
	documents::document_db fresh{f.fixture.db_path.string()};
	CHECK(fresh.find(slip).has_value());
}

TEST_CASE("each heading's Add document opens the popup with that heading chosen", "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	f.heading("Forms");
	const auto trips = f.heading("Field trips");
	f.heading("Robots");
	auto screen = f.open();

	click(*screen, "documents-add-" + std::to_string(trips));
	REQUIRE(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());
	CHECK(find_by_id<Wt::WComboBox>(*screen, "documents-heading-select")->currentText().toUTF8() == "Field trips");
}

TEST_CASE("/admin/documents/new/<heading id> shows the form with that heading chosen", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	f.heading("Forms");
	const auto trips = f.heading("Field trips");

	auto page = f.open("/admin/documents/new/" + std::to_string(trips));
	CHECK(has(render(*page), "id=\"documents-file\""));
	CHECK(find_by_id<Wt::WComboBox>(*page, "documents-heading-select")->currentText().toUTF8() == "Field trips");

	auto ctx      = f.fixture.context();
	ctx.documents = &f.db;
	CHECK(admin::make_documents_screen("/admin/documents/new/999999", ctx) == nullptr);
	CHECK(admin::make_documents_screen("/admin/documents/new/x", ctx) == nullptr);
}

namespace
{
	// Each heading's documents, in the order the database lists them.
	std::vector<std::pair<long long, long long>> placement(documents::document_db& db)
	{
		std::vector<std::pair<long long, long long>> out;
		for(const auto& d: db.documents())
		{
			out.emplace_back(d.heading_id, d.id);
		}
		return out;
	}

	// A heading's list as drawn: its data-documents-build.
	std::string stamp_of(Wt::WWidget& screen, long long heading)
	{
		auto* const section = find_by_id<Wt::WContainerWidget>(screen, "documents-heading-" + std::to_string(heading));
		REQUIRE(section != nullptr);
		return section->attributeValue("data-documents-build").toUTF8();
	}

	// What documents_drag.js sends for a drop from heading `from` to `to`: the
	// source's stamp, then "|" and the target's when it is another heading.
	std::string build_for(Wt::WWidget& screen, long long from, long long to)
	{
		return from == to ? stamp_of(screen, from) : stamp_of(screen, from) + "|" + stamp_of(screen, to);
	}

	void drop(Wt::WWidget& screen, long long doc, long long heading, int index, const std::string& build)
	{
		auto* const bridge = find_by_id<admin::documents_drop_bridge>(screen, "documents-drop-bridge");
		REQUIRE(bridge != nullptr);
		bridge->dropped().emit(std::to_string(doc), std::to_string(heading), index, build);
	}
} // namespace

TEST_CASE("with scripts each document has a grip, and Move up and Move down are stacked icon buttons named for it",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto trips  = f.heading("Field trips");
	const auto slip   = f.document(trips, "Permission slip");
	const auto pack   = f.document(trips, "Packing list");
	auto       screen = f.open();
	const auto html   = render(*screen);
	const auto s      = std::to_string(slip);
	const auto t      = std::to_string(trips);

	// The grip, a named icon button.
	CHECK(has(html, "id=\"documents-grip-" + s + "\""));
	CHECK(has(html, ">Move Permission slip</span>"));
	CHECK(has(html, "data-documents-grip"));
	// The two moves, stacked after Edit… and Delete…, named for the document
	// and showing "Move up" / "Move down".
	CHECK(has(html, ">Move Permission slip up</span>"));
	CHECK(has(html, ">Move Permission slip down</span>"));
	CHECK(has(html, "class=\"icon-tooltip\" aria-hidden=\"true\">Move up</span>"));
	CHECK(has(html, "class=\"icon-tooltip\" aria-hidden=\"true\">Move down</span>"));
	CHECK(at(html, "id=\"documents-delete-" + s + "\"") < at(html, "id=\"documents-up-" + s + "\""));
	CHECK(at(html, "id=\"documents-up-" + s + "\"") < at(html, "id=\"documents-down-" + s + "\""));
	CHECK(has(html, "documents-move-stack"));
	// A heading's moves are the same icon buttons.
	CHECK(has(html, ">Move Field trips up</span>"));
	CHECK(has(html, ">Move Field trips down</span>"));
	// Each heading is a list the drag can drop into, and the build is stamped.
	CHECK(has(html, "data-documents-heading=\"" + t + "\""));
	CHECK(stamp_of(*screen, trips) == s + "," + std::to_string(pack));
	// The grip is in a cell of its own before the row header, which names the
	// row by its title alone.
	const auto row    = html.substr(at(html, "id=\"documents-row-" + s + "\""));
	const auto header = row.substr(at(row, "scope=\"row\""));
	CHECK(at(row, "id=\"documents-grip-" + s + "\"") < at(row, "scope=\"row\""));
	CHECK(header.substr(0, at(header, "</th>")).find("Move") == std::string::npos);
	CHECK(has(html, ">Move</span>"));
}

TEST_CASE("without scripts there is no grip, and the moves still post", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto trips  = f.heading("Field trips");
	const auto a      = f.document(trips, "Alpha");
	const auto b      = f.document(trips, "Beta");
	auto       screen = f.open();
	const auto html   = render(*screen);
	CHECK_FALSE(has(html, "documents-grip-"));
	auto* const down = find_by_id<Wt::WPushButton>(*screen, "documents-down-" + std::to_string(a));
	REQUIRE(down != nullptr);
	// An icon button is type="button", which posts nothing: these submit.
	CHECK(down->attributeValue("type") == "submit");
	click(*screen, "documents-down-" + std::to_string(a));
	CHECK(placement(f.db) == std::vector<std::pair<long long, long long>>{{trips, b}, {trips, a}});
}

TEST_CASE("Move up and Move down cross headings, and are disabled only at the very top and bottom",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto first  = f.heading("First");
	const auto second = f.heading("Second");
	const auto a      = f.document(first, "Alpha");
	const auto b      = f.document(second, "Beta");
	const auto c      = f.document(second, "Gamma");
	auto       screen = f.open();

	const auto enabled = [&](const std::string& id) {
		auto* const button = find_by_id<Wt::WPushButton>(*screen, id);
		REQUIRE(button != nullptr);
		return button->isEnabled();
	};
	CHECK_FALSE(enabled("documents-up-" + std::to_string(a)));
	CHECK(enabled("documents-down-" + std::to_string(a)));
	CHECK(enabled("documents-up-" + std::to_string(b)));
	CHECK_FALSE(enabled("documents-down-" + std::to_string(c)));

	using placed = std::vector<std::pair<long long, long long>>;
	// Beta, first under Second, up: the end of First.
	click(*screen, "documents-up-" + std::to_string(b));
	CHECK(placement(f.db) == placed{{first, a}, {first, b}, {second, c}});
	CHECK(toasts.shows("Moved Beta up."));
	// And down again: the start of Second.
	click(*screen, "documents-down-" + std::to_string(b));
	CHECK(placement(f.db) == placed{{first, a}, {second, b}, {second, c}});
	CHECK(toasts.shows("Moved Beta down."));
}

TEST_CASE("a drop moves a document within its heading, to another, and into an empty one", "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto first  = f.heading("First");
	const auto second = f.heading("Second");
	const auto empty  = f.heading("Empty");
	const auto a      = f.document(first, "Alpha");
	const auto b      = f.document(first, "Beta");
	const auto c      = f.document(second, "Gamma");
	auto       screen = f.open();

	using placed = std::vector<std::pair<long long, long long>>;
	drop(*screen, a, first, 1, build_for(*screen, first, first));
	CHECK(placement(f.db) == placed{{first, b}, {first, a}, {second, c}});
	CHECK(toasts.shows("Moved Alpha to position 2 of 2 under First."));

	drop(*screen, a, second, 0, build_for(*screen, first, second));
	CHECK(placement(f.db) == placed{{first, b}, {second, a}, {second, c}});
	CHECK(toasts.shows("Moved Alpha to position 1 of 2 under Second."));

	// An empty heading shows no table, but still takes a drop.
	CHECK(has(render(*screen), "data-documents-heading=\"" + std::to_string(empty) + "\""));
	drop(*screen, c, empty, 0, build_for(*screen, second, empty));
	CHECK(placement(f.db) == placed{{first, b}, {second, a}, {empty, c}});
	CHECK(toasts.shows("Moved Gamma to position 1 of 1 under Empty."));
}

TEST_CASE("a drop is refused only when its own heading or its target changed since it was shown",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto first  = f.heading("First");
	const auto second = f.heading("Second");
	const auto other  = f.heading("Other");
	const auto a      = f.document(first, "Alpha");
	const auto b      = f.document(first, "Beta");
	const auto c      = f.document(second, "Gamma");
	auto       screen = f.open();

	// Another session adds a document under an unrelated heading: no matter.
	auto shown = build_for(*screen, first, second);
	f.document(other, "Unrelated");
	drop(*screen, a, second, 1, shown);
	CHECK(summary(*screen).empty());
	CHECK(placement(f.db)[1] == std::pair<long long, long long>{second, c});
	CHECK(placement(f.db)[2] == std::pair<long long, long long>{second, a});

	// The source heading changed since: refused with the sentence, nothing moved.
	shown        = build_for(*screen, first, second);
	const auto d = f.document(first, "Delta");
	drop(*screen, b, second, 0, shown);
	CHECK(summary(*screen) == "This list changed since it was shown. Nothing was moved.");
	CHECK(placement(f.db)[0] == std::pair<long long, long long>{first, b});

	// The target heading changed since: refused the same way.
	shown = build_for(*screen, first, second);
	f.document(second, "Epsilon");
	drop(*screen, d, second, 0, shown);
	CHECK(summary(*screen) == "This list changed since it was shown. Nothing was moved.");
	CHECK(placement(f.db)[1] == std::pair<long long, long long>{first, d});

	// Within one heading, its one stamp; and once redrawn, a drop is honored.
	drop(*screen, d, first, 0, build_for(*screen, first, first));
	CHECK(placement(f.db)[0] == std::pair<long long, long long>{first, d});
	CHECK(placement(f.db)[1] == std::pair<long long, long long>{first, b});

	// A forged drop (ids that do not read, no stamp) moves nothing.
	drop(*screen, d, first, 1, "garbage");
	CHECK(placement(f.db)[0] == std::pair<long long, long long>{first, d});
}

TEST_CASE("a drop re-checks the sign-in and administer_site", "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto first = f.heading("First");
	const auto a     = f.document(first, "Alpha");
	f.document(first, "Beta");
	auto screen = f.open();

	f.fixture.demote(f.coach_id, auth::role::mentor);
	drop(*screen, a, first, 1, build_for(*screen, first, first));
	CHECK(f.db.documents().front().id == a);
	CHECK(summary(*screen).find("you are no longer permitted to manage team documents") != std::string::npos);

	f.fixture.remove_account(f.coach_id);
	drop(*screen, a, first, 1, build_for(*screen, first, first));
	CHECK(f.fixture.signed_out);
	CHECK(f.db.documents().front().id == a);
}

namespace
{
	// What document_headings_drag.js sends: the heading, the place it takes
	// and the headings as drawn (#documents-admin-list's data-headings-build).
	void drop_heading(Wt::WWidget& screen, long long heading, int index, const std::string& build)
	{
		auto* const bridge = find_by_id<admin::documents_drop_bridge>(screen, "documents-drop-bridge");
		REQUIRE(bridge != nullptr);
		bridge->headings_dropped().emit(std::to_string(heading), index, build);
	}

	std::string headings_build(Wt::WWidget& screen)
	{
		auto* const list = find_by_id<Wt::WContainerWidget>(screen, "documents-admin-list");
		REQUIRE(list != nullptr);
		return list->attributeValue("data-headings-build").toUTF8();
	}

	// What section_drag.js's toggle listener reports for a heading's fold.
	void toggle_heading(Wt::WWidget& screen, long long heading, bool open)
	{
		auto* const bridge = find_by_id<admin::documents_drop_bridge>(screen, "documents-drop-bridge");
		REQUIRE(bridge != nullptr);
		bridge->heading_toggled().emit("documents-heading-fold-" + std::to_string(heading), open ? 1 : 0);
	}

	// The <details> of heading `id` as drawn: its opening tag.
	std::string fold_tag(const std::string& html, long long id)
	{
		const auto holder = html.substr(at(html, "id=\"documents-heading-fold-" + std::to_string(id) + "\""));
		const auto start  = holder.substr(at(holder, "<details"));
		return start.substr(0, at(start, ">") + 1);
	}

	std::vector<long long> heading_ids(documents::document_db& db)
	{
		std::vector<long long> ids;
		for(const auto& h: db.headings())
		{
			ids.push_back(h.id);
		}
		return ids;
	}
} // namespace

TEST_CASE("each heading folds: a disclosure drawn open, its h2 the summary, its controls beside it",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto trips = f.heading("Field trips");
	const auto forms = f.heading("Forms");
	const auto empty = f.heading("Empty");
	f.document(trips, "Permission slip");
	f.document(trips, "Packing list");
	f.document(forms, "Medical form");
	auto       screen = f.open();
	const auto html   = render(*screen);
	const auto t      = std::to_string(trips);

	// The section keeps its id and its name; inside it the fold, open.
	const auto section = html.substr(at(html, "id=\"documents-heading-" + t + "\""));
	CHECK(fold_tag(html, trips) == R"(<details class="documents-heading-fold" open="open">)");
	CHECK(fold_tag(html, empty) == R"(<details class="documents-heading-fold" open="open">)");
	const auto summary_at = at(section, "<summary");
	const auto summary    = section.substr(summary_at, at(section, "</summary>") - summary_at);
	CHECK(has(summary, "<h2 id=\"documents-heading-name-" + t + "\""));
	CHECK(has(summary, "Field trips</h2>"));
	CHECK(has(summary, ", 2 documents"));
	CHECK(has(html, ", 1 document<"));
	CHECK(has(html, ", no documents<"));
	// No control inside the summary: the grip, Rename…, Delete… and the moves
	// come before the fold, in the bar.
	CHECK_FALSE(has(summary, "<button"));
	CHECK(at(section, "id=\"documents-heading-grip-" + t + "\"") < summary_at);
	CHECK(at(section, "id=\"documents-heading-rename-" + t + "\"") < summary_at);
	CHECK(at(section, "id=\"documents-heading-down-" + t + "\"") < summary_at);
	CHECK(has(section.substr(0, summary_at), ">Move Field trips</span>"));
	CHECK(has(section.substr(0, summary_at), "data-headings-grip"));
	// Drawn open, so the browser's toggle on arrival is not reported back.
	CHECK(has(section.substr(0, summary_at), "data-documents-fold-open=\"1\""));
	// The headings as drawn, and each one draggable.
	CHECK(headings_build(*screen) == admin::list_stamp({trips, forms, empty}));
	auto* const node = find_by_id<Wt::WContainerWidget>(*screen, "documents-heading-" + t);
	REQUIRE(node != nullptr);
	CHECK(node->attributeValue("data-drag") == "on");
}

TEST_CASE("without scripts a heading still folds, with no grip", "[documents_admin]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto trips  = f.heading("Field trips");
	const auto forms  = f.heading("Forms");
	auto       screen = f.open();
	const auto html   = render(*screen);
	CHECK(fold_tag(html, trips) == R"(<details class="documents-heading-fold" open="open">)");
	CHECK_FALSE(has(html, "documents-heading-grip-"));
	auto* const node = find_by_id<Wt::WContainerWidget>(*screen, "documents-heading-" + std::to_string(forms));
	REQUIRE(node != nullptr);
	// Marked on all the same: a page load renders without scripts first and
	// gains its grips on the upgrade, and a heading with no grip is never lifted.
	CHECK(node->attributeValue("data-drag") == "on");
}

TEST_CASE("a heading folded in the browser stays folded across a rebuild, and opens when something lands in it",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto first  = f.heading("First");
	const auto second = f.heading("Second");
	const auto third  = f.heading("Third");
	const auto a      = f.document(first, "Alpha");
	const auto b      = f.document(first, "Beta");
	auto       screen = f.open();

	toggle_heading(*screen, second, false);
	toggle_heading(*screen, third, false);
	// A rebuild for a move elsewhere draws both folded, and says so.
	click(*screen, "documents-down-" + std::to_string(a));
	auto html = render(*screen);
	CHECK(fold_tag(html, second) == R"(<details class="documents-heading-fold">)");
	CHECK(fold_tag(html, third) == R"(<details class="documents-heading-fold">)");
	CHECK(fold_tag(html, first) == R"(<details class="documents-heading-fold" open="open">)");
	CHECK(has(html, "data-documents-fold-open=\"0\""));

	// A document moved into Second by Move down opens it.
	click(*screen, "documents-down-" + std::to_string(a));
	html = render(*screen);
	CHECK(f.db.find(a)->heading_id == second);
	CHECK(fold_tag(html, second) == R"(<details class="documents-heading-fold" open="open">)");

	// A heading moved by its button is drawn open.
	click(*screen, "documents-heading-up-" + std::to_string(third));
	CHECK(fold_tag(render(*screen), third) == R"(<details class="documents-heading-fold" open="open">)");

	// Opened in the browser again: drawn open.
	toggle_heading(*screen, second, false);
	toggle_heading(*screen, second, true);
	click(*screen, "documents-up-" + std::to_string(b));
	CHECK(fold_tag(render(*screen), second) == R"(<details class="documents-heading-fold" open="open">)");

	// A report naming nothing this screen drew changes nothing.
	auto* const bridge = find_by_id<admin::documents_drop_bridge>(*screen, "documents-drop-bridge");
	REQUIRE(bridge != nullptr);
	bridge->heading_toggled().emit("section-1", 0);
	bridge->heading_toggled().emit("documents-heading-fold-x", 0);
	click(*screen, "documents-down-" + std::to_string(b));
	CHECK(fold_tag(render(*screen), first) == R"(<details class="documents-heading-fold" open="open">)");
}

TEST_CASE("a heading's drop moves it among the headings, folded or not, and says where it went",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto first  = f.heading("First");
	const auto second = f.heading("Second");
	const auto third  = f.heading("Third");
	const auto a      = f.document(first, "Alpha");
	auto       screen = f.open();

	toggle_heading(*screen, first, false);
	drop_heading(*screen, first, 2, headings_build(*screen));
	CHECK(heading_ids(f.db) == std::vector<long long>{second, third, first});
	CHECK(f.db.find(a)->heading_id == first);
	CHECK(toasts.shows("Moved First to position 3 of 3."));
	// A dragged heading keeps its fold.
	const auto html = render(*screen);
	CHECK(fold_tag(html, first) == R"(<details class="documents-heading-fold">)");
	CHECK(at(html, "id=\"documents-heading-" + std::to_string(second) + "\"") <
	      at(html, "id=\"documents-heading-" + std::to_string(first) + "\""));
	CHECK(headings_build(*screen) == admin::list_stamp({second, third, first}));

	// Dropped back where it was: nothing said.
	toasts.clear();
	drop_heading(*screen, third, 1, headings_build(*screen));
	CHECK(heading_ids(f.db) == std::vector<long long>{second, third, first});
	CHECK(summary(*screen).empty());
	CHECK_FALSE(toasts.shows("Moved Third to position 2 of 3."));
}

TEST_CASE("a heading's drop is refused when the place drawn is gone, and re-checks the sign-in",
          "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto first  = f.heading("First");
	const auto second = f.heading("Second");
	const auto third  = f.heading("Third");
	auto       screen = f.open();

	// A heading added elsewhere since refuses nothing.
	auto       shown  = headings_build(*screen);
	const auto fourth = f.heading("Fourth");
	drop_heading(*screen, third, 0, shown);
	CHECK(heading_ids(f.db) == std::vector<long long>{third, first, second, fourth});

	// The heading drawn after the place deleted since: refused, nothing moved.
	shown = headings_build(*screen);
	REQUIRE(f.db.delete_heading(first).has_value());
	drop_heading(*screen, fourth, 1, shown);
	CHECK(summary(*screen) == "This list changed since it was shown. Nothing was moved.");
	CHECK(heading_ids(f.db) == std::vector<long long>{third, second, fourth});

	// Forged: a build that does not read moves nothing, refused as stale.
	drop_heading(*screen, fourth, 0, "garbage");
	CHECK(heading_ids(f.db) == std::vector<long long>{third, second, fourth});
	CHECK(summary(*screen) == "This list changed since it was shown. Nothing was moved.");

	// Forged: a heading id that does not read. Redrawn (the outline gone, the
	// focus sent to the page's h1 by ui::focus_heading_in_place, in the
	// browser), nothing moved and nothing said.
	auto* const bridge = find_by_id<admin::documents_drop_bridge>(*screen, "documents-drop-bridge");
	REQUIRE(bridge != nullptr);
	auto* const drawn = find_by_id<Wt::WContainerWidget>(*screen, "documents-admin-list");
	bridge->headings_dropped().emit("x", 0, headings_build(*screen));
	CHECK(heading_ids(f.db) == std::vector<long long>{third, second, fourth});
	CHECK(find_by_id<Wt::WContainerWidget>(*screen, "documents-admin-list") != drawn);
	CHECK(find_by_id<Wt::WText>(*screen, "documents-admin-summary")->isHidden());
	bridge->headings_dropped().emit(std::to_string(fourth), -1, headings_build(*screen));
	CHECK(heading_ids(f.db) == std::vector<long long>{third, second, fourth});
	CHECK(find_by_id<Wt::WText>(*screen, "documents-admin-summary")->isHidden());

	f.fixture.demote(f.coach_id, auth::role::mentor);
	drop_heading(*screen, fourth, 0, headings_build(*screen));
	CHECK(heading_ids(f.db) == std::vector<long long>{third, second, fourth});
	CHECK(summary(*screen).find("you are no longer permitted to manage team documents") != std::string::npos);

	f.fixture.remove_account(f.coach_id);
	drop_heading(*screen, fourth, 0, headings_build(*screen));
	CHECK(f.fixture.signed_out);
	CHECK(heading_ids(f.db) == std::vector<long long>{third, second, fourth});
}

TEST_CASE("a heading alone has no grip and is not marked for dragging", "[documents_admin]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;

	const auto only   = f.heading("Only");
	auto       screen = f.open();
	const auto html   = render(*screen);
	CHECK_FALSE(has(html, "documents-heading-grip-"));
	auto* const node = find_by_id<Wt::WContainerWidget>(*screen, "documents-heading-" + std::to_string(only));
	REQUIRE(node != nullptr);
	CHECK(node->attributeValue("data-drag") == "off");

	// A second heading: both gain their grips.
	const auto other = f.heading("Other");
	click(*screen, "documents-heading-down-" + std::to_string(only));
	const auto after = render(*screen);
	CHECK(has(after, "id=\"documents-heading-grip-" + std::to_string(only) + "\""));
	CHECK(has(after, "id=\"documents-heading-grip-" + std::to_string(other) + "\""));
}

// ── Links as team documents (spec 2026-12-17-document-links-design.md) ──────

namespace
{
	const std::string url_note =
	  "Who can open it only hides this link on Documents. Anyone with the address can still open the page.";

	long long add_link(documents_admin_fixture& f, long long heading, const std::string& title,
	                   const std::string& url)
	{
		const auto id = f.db.insert_link(documents::document_fields{.heading_id  = heading,
		                                                            .title       = title,
		                                                            .description = {},
		                                                            .roles       = role_bit(auth::role::parent),
		                                                            .url         = url},
		                                 f.coach_id);
		REQUIRE(id.has_value());
		return *id;
	}

	void choose_source(Wt::WWidget& root, const std::string& id)
	{
		auto* const radio = find_by_id<Wt::WRadioButton>(root, id);
		REQUIRE(radio != nullptr);
		REQUIRE(radio->group() != nullptr);
		radio->group()->setCheckedButton(radio);
	}

	bool documents_dir_empty(const documents_admin_fixture& f)
	{
		const auto dir = f.fixture.media_root / "documents";
		return !std::filesystem::exists(dir) || std::filesystem::is_empty(dir);
	}
} // namespace

TEST_CASE("document links: the add popup offers A file or A link, A file chosen, with the address and its note",
          "[documents_admin][document_links]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  trips  = f.heading("Field trips");
	auto                        screen = f.open();

	click(*screen, "documents-add-" + std::to_string(trips));
	const auto html = render(*screen);
	for(const auto* id: {"documents-source", "documents-source-file", "documents-source-link", "documents-file-part",
	                     "documents-file", "documents-link-part", "documents-url", "documents-url-note"})
	{
		INFO(id);
		CHECK(has(html, "id=\"" + std::string{id} + "\""));
	}
	CHECK(has(html, ">What to add<"));
	CHECK(has(html, ">A file<"));
	CHECK(has(html, ">A link<"));
	CHECK(find_by_id<Wt::WRadioButton>(*screen, "documents-source-file")->isChecked());
	CHECK_FALSE(find_by_id<Wt::WRadioButton>(*screen, "documents-source-link")->isChecked());
	CHECK(text_of(*screen, "documents-url-note") == url_note);
	auto* const url = find_by_id<Wt::WFormWidget>(*screen, "documents-url");
	REQUIRE(url != nullptr);
	CHECK(url->attributeValue("aria-describedby") == "documents-url-note documents-url-error");
	CHECK(url->attributeValue("inputmode") == "url");
	CHECK(url->attributeValue("autocomplete") == "off");
	CHECK_FALSE(has(html, "type=\"url\""));
	// The choice comes first, then the file's part, then the link's.
	CHECK(at(html, "id=\"documents-source\"") < at(html, "id=\"documents-file-part\""));
	CHECK(at(html, "id=\"documents-file-part\"") < at(html, "id=\"documents-link-part\""));
	CHECK(at(html, "id=\"documents-link-part\"") < at(html, "id=\"documents-title\""));
}

TEST_CASE("document links: a link is added with a bare host completed, and Edit shows its address and no choice",
          "[documents_admin][document_links]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  trips  = f.heading("Field trips");
	auto                        screen = f.open();

	click(*screen, "documents-add-" + std::to_string(trips));
	choose_source(*screen, "documents-source-link");
	type_into(*screen, "documents-title", "Game manual");
	type_into(*screen, "documents-url", "frc-manual.firstinspires.org/2027/manual.pdf");
	tick(*screen, "documents-role-parent");
	click(*screen, "documents-save");

	const auto docs = f.db.documents();
	REQUIRE(docs.size() == 1);
	const auto& d = docs.front();
	CHECK(d.kind == "link");
	CHECK(d.url == "https://frc-manual.firstinspires.org/2027/manual.pdf");
	CHECK(d.roles == role_bit(auth::role::parent));
	CHECK(documents_dir_empty(f));
	CHECK(test_support::toast_said() == "Added Game manual.");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());
	const auto html = render(*screen);
	CHECK(has(html, ">Type<"));
	CHECK_FALSE(has(html, "Type and size"));
	CHECK(has(html, ">Link, frc-manual.firstinspires.org<"));

	click(*screen, "documents-edit-" + std::to_string(d.id));
	REQUIRE(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());
	CHECK(value_of(*screen, "documents-url") == "https://frc-manual.firstinspires.org/2027/manual.pdf");
	const auto edit = render(*screen);
	CHECK_FALSE(has(edit, "id=\"documents-source\""));
	CHECK_FALSE(has(edit, "id=\"documents-file\""));
	CHECK(has(edit, "id=\"documents-url-note\""));
}

TEST_CASE("document links: a refused address is said on its field, the rest kept, nothing added",
          "[documents_admin][document_links]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  trips  = f.heading("Field trips");
	const auto                  before = f.db.documents().size();
	auto                        screen = f.open();

	click(*screen, "documents-add-" + std::to_string(trips));
	choose_source(*screen, "documents-source-link");
	type_into(*screen, "documents-title", "Game manual");
	type_into(*screen, "documents-url", "javascript:alert(1)");
	click(*screen, "documents-save");

	const std::string not_web = "Enter a web address, such as https://www.firstinspires.org.";
	CHECK(text_of(*screen, "documents-url-error") == not_web);
	CHECK(text_of(*screen, "documents-roles-error") == "Choose at least one role.");
	const auto said = text_of(*screen, "documents-dialog-summary");
	CHECK(said.find(not_web) != std::string::npos);
	CHECK(said.find("Choose at least one role.") != std::string::npos);
	CHECK(value_of(*screen, "documents-url") == "javascript:alert(1)");
	CHECK(value_of(*screen, "documents-title") == "Game manual");
	CHECK(f.db.documents().size() == before);
	// The file's checks are not run for a link.
	CHECK(text_of(*screen, "documents-file-error").empty());
	CHECK(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());

	type_into(*screen, "documents-url", "   ");
	tick(*screen, "documents-role-parent");
	click(*screen, "documents-save");
	CHECK(text_of(*screen, "documents-url-error") == "Enter the link's address.");
	CHECK(f.db.documents().size() == before);
}

TEST_CASE("document links: Edit on a file never offers an address, and a link's edit never offers a file",
          "[documents_admin][document_links]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  trips  = f.heading("Field trips");
	const auto                  slip   = f.document(trips, "Permission slip");
	const auto                  link   = add_link(f, trips, "Game manual", "https://www.firstinspires.org");
	auto                        screen = f.open();

	click(*screen, "documents-edit-" + std::to_string(slip));
	{
		const auto html = render(*screen);
		for(const auto* id:
		    {"documents-source", "documents-link-part", "documents-url", "documents-url-note", "documents-file"})
		{
			INFO(id);
			CHECK_FALSE(has(html, "id=\"" + std::string{id} + "\""));
		}
	}
	click(*screen, "documents-edit-" + std::to_string(link));
	{
		const auto html = render(*screen);
		for(const auto* id: {"documents-source", "documents-file-part", "documents-file", "documents-upload-note"})
		{
			INFO(id);
			CHECK_FALSE(has(html, "id=\"" + std::string{id} + "\""));
		}
		CHECK(has(html, "id=\"documents-url\""));
	}

	// The pages without JavaScript draw the same.
	CHECK_FALSE(has(render(*f.open("/admin/documents/" + std::to_string(slip))), "id=\"documents-url\""));
	const auto page = render(*f.open("/admin/documents/" + std::to_string(link)));
	CHECK(has(page, "id=\"documents-url\""));
	CHECK_FALSE(has(page, "id=\"documents-file\""));
	CHECK_FALSE(has(page, "id=\"documents-source\""));
}

TEST_CASE("document links: a link's edit changes its address; a bad one is refused and keeps the old",
          "[documents_admin][document_links]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  trips  = f.heading("Field trips");
	const auto                  link   = add_link(f, trips, "Game manual", "https://www.firstinspires.org");
	auto                        screen = f.open();

	click(*screen, "documents-edit-" + std::to_string(link));
	type_into(*screen, "documents-url", "firstinspires.org/robotics/frc ");
	click(*screen, "documents-save");
	CHECK(f.db.find(link)->url == "https://firstinspires.org/robotics/frc");
	CHECK(f.db.find(link)->kind == "link");
	CHECK(test_support::toast_said() == "Saved Game manual.");

	click(*screen, "documents-edit-" + std::to_string(link));
	type_into(*screen, "documents-url", "file:///etc/passwd");
	click(*screen, "documents-save");
	CHECK(text_of(*screen, "documents-url-error") == "Enter a web address, such as https://www.firstinspires.org.");
	CHECK(value_of(*screen, "documents-url") == "file:///etc/passwd");
	CHECK(f.db.find(link)->url == "https://firstinspires.org/robotics/frc");
	CHECK(find_by_id<ui::modal_dialog>(*screen, "documents-dialog")->is_open());
}

TEST_CASE("document links: a link's delete asks about the link, removes the row and no file",
          "[documents_admin][document_links]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  trips = f.heading("Field trips");
	const auto                  link  = add_link(f, trips, "Game manual", "https://www.firstinspires.org");
	// An orphan file under the link's id, as a failed file step could leave.
	const auto orphan = documents::stored_path(f.fixture.media_root, link, "pdf");
	std::filesystem::create_directories(orphan.parent_path());
	std::ofstream{orphan, std::ios::binary} << "%PDF-1.4";
	auto screen = f.open();

	const std::string explanation = "Members will no longer see this link. The page it points to is not changed.";
	click(*screen, "documents-delete-" + std::to_string(link));
	REQUIRE(find_by_id<ui::modal_dialog>(*screen, "documents-confirm")->is_open());
	CHECK(text_of(*screen, "documents-delete-document-explanation") == explanation);
	auto* const action = find_by_id<Wt::WPushButton>(*screen, "documents-delete-document-action");
	REQUIRE(action != nullptr);
	CHECK(action->text().toUTF8() == "Delete link");
	click(*screen, "documents-delete-document-action");
	CHECK_FALSE(f.db.find(link).has_value());
	CHECK(std::filesystem::exists(orphan));
	CHECK(test_support::toast_said() == "Deleted Game manual.");
	CHECK_FALSE(has(render(*screen), "documents-row-" + std::to_string(link)));

	// The page without JavaScript asks the same.
	const auto other = add_link(f, trips, "Rules", "https://www.firstinspires.org");
	auto       page  = f.open("/admin/documents/" + std::to_string(other) + "/delete");
	CHECK(text_of(*page, "documents-delete-document-explanation") == explanation);
	CHECK(find_by_id<Wt::WPushButton>(*page, "documents-delete-document-action")->text().toUTF8() == "Delete link");
	click(*page, "documents-delete-document-action");
	CHECK_FALSE(f.db.find(other).has_value());
}

TEST_CASE("document links: a link row has a grip and moves like a file", "[documents_admin][document_links]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  first  = f.heading("First");
	const auto                  second = f.heading("Second");
	const auto                  a      = f.document(first, "Alpha");
	const auto                  link   = add_link(f, first, "Game manual", "https://www.firstinspires.org");
	const auto                  b      = f.document(second, "Beta");
	auto                        screen = f.open();

	CHECK(has(render(*screen), "id=\"documents-grip-" + std::to_string(link) + "\""));

	click(*screen, "documents-up-" + std::to_string(link));
	CHECK(placement(f.db) == std::vector<std::pair<long long, long long>>{{first, link}, {first, a}, {second, b}});

	drop(*screen, link, second, 1, build_for(*screen, first, second));
	CHECK(placement(f.db) == std::vector<std::pair<long long, long long>>{{first, a}, {second, b}, {second, link}});
	CHECK(f.db.find(link)->is_link());
}

TEST_CASE("document links: without scripts the chosen radio decides, and the other part's typing is kept",
          "[documents_admin][document_links]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	documents_admin_fixture     f;
	const auto                  trips = f.heading("Field trips");

	auto       page = f.open("/admin/documents/new/" + std::to_string(trips));
	const auto html = render(*page);
	CHECK(has(html, "id=\"documents-file\""));
	CHECK(has(html, "id=\"documents-url\""));
	CHECK(find_by_id<Wt::WRadioButton>(*page, "documents-source-file")->isChecked());

	type_into(*page, "documents-title", "Game manual");
	type_into(*page, "documents-url", "firstinspires.org/robotics/frc");
	tick(*page, "documents-role-parent");
	click(*page, "documents-save");
	CHECK(text_of(*page, "documents-file-error") == "Choose a file to upload.");
	CHECK(text_of(*page, "documents-url-error").empty());
	CHECK(value_of(*page, "documents-url") == "firstinspires.org/robotics/frc");
	CHECK(f.db.documents().empty());

	choose_source(*page, "documents-source-link");
	click(*page, "documents-save");
	const auto docs = f.db.documents();
	REQUIRE(docs.size() == 1);
	CHECK(docs.front().is_link());
	CHECK(docs.front().url == "https://firstinspires.org/robotics/frc");
	CHECK(documents_dir_empty(f));
}

namespace
{
	// The Address field's label and control, on the add page and a link's edit
	// page: never "(required)", never the required attribute.
	void check_address_not_required(bool ajax)
	{
		Wt::Test::WTestEnvironment environment;
		environment.setAjax(ajax);
		Wt::WApplication            app{environment};
		test_support::toast_capture toasts;
		documents_admin_fixture     f;
		const auto                  trips = f.heading("Field trips");
		const auto                  link  = add_link(f, trips, "Game manual", "https://www.firstinspires.org");

		for(const auto& path:
		    {"/admin/documents/new/" + std::to_string(trips), "/admin/documents/" + std::to_string(link)})
		{
			INFO(path);
			auto       page = f.open(path);
			const auto html = render(*page);
			// The title's label is marked, so the marker is drawn on this form.
			CHECK(has(html, "Title <span class=\"field-required\">(required)</span>"));
			CHECK(has(html, ">Address<"));
			CHECK_FALSE(has(html, "Address <span class=\"field-required\">"));
			auto* const url = find_by_id<Wt::WFormWidget>(*page, "documents-url");
			REQUIRE(url != nullptr);
			CHECK(url->attributeValue("required").empty());
		}
	}
} // namespace

TEST_CASE("document links: the Address field is never marked required, with scripts",
          "[documents_admin][document_links]")
{
	check_address_not_required(true);
}

TEST_CASE("document links: the Address field is never marked required, without scripts",
          "[documents_admin][document_links]")
{
	check_address_not_required(false);
}
