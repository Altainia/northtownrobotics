#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "auth/role.hpp"
#include "db/immediate_sqlite3.hpp"
#include "documents/document.hpp"
#include "documents/document_db.hpp"
#include "documents/document_store.hpp"
#include "held_write.hpp"
#include "temp_path.hpp"

namespace
{
	std::string read(const std::filesystem::path& p)
	{
		std::ifstream f{p, std::ios::binary};
		return {std::istreambuf_iterator<char>{f}, {}};
	}

	// A JPEG whose APP1 carries an Exif block naming a place: the bytes a
	// phone writes, which a document keeps (the site's image path strips it).
	std::string jpeg_with_exif()
	{
		const std::string exif = std::string{"Exif\0\0", 6} + "GPSLatitude 41.8781 GPSLongitude -87.6298";
		std::string       out{"\xFF\xD8", 2};
		out += std::string{"\xFF\xE1", 2};
		const auto length = exif.size() + 2;
		out.push_back(static_cast<char>((length >> 8) & 0xFF));
		out.push_back(static_cast<char>(length & 0xFF));
		out += exif;
		out += std::string{"\xFF\xD9", 2};
		return out;
	}

	struct env
	{
		std::filesystem::path  root;
		std::string            db_path;
		documents::document_db db;
		long long              heading{0};

		explicit env(const std::string& stem):
		  root{test_support::unique_temp_path(stem)}, db_path{root.string() + ".sqlite3"}, db{db_path}
		{
			std::filesystem::create_directories(root);
			heading = *db.add_heading("Handbooks");
		}

		documents::new_document doc(const std::string& title, const std::string& filename) const
		{
			return {.fields          = {.heading_id  = heading,
			                            .title       = title,
			                            .description = "",
			                            .roles       = documents::role_bit(auth::role::student)},
			        .client_filename = filename,
			        .uploaded_by     = 4};
		}
	};
} // namespace

TEST_CASE("accept_document judges an image by its bytes and anything else by its name", "[document_store]")
{
	const auto plan = documents::accept_document("plan.docx", "PK\x03\x04 a word file");
	REQUIRE(plan.has_value());
	CHECK(plan->kind == "docx");
	CHECK(plan->display_name == "plan.docx");
	CHECK(plan->bytes == "PK\x03\x04 a word file");

	// An image of any name is its image kind.
	const auto photo = documents::accept_document("notes.TXT", jpeg_with_exif());
	REQUIRE(photo.has_value());
	CHECK(photo->kind == "jpeg");
	CHECK(photo->bytes == jpeg_with_exif());

	const auto upper = documents::accept_document("REPORT.PDF", "%PDF-1.7");
	REQUIRE(upper.has_value());
	CHECK(upper->kind == "pdf");

	// Only the base name is kept.
	CHECK(documents::accept_document("C:\\Users\\coach\\plan.pdf", "%PDF")->display_name == "plan.pdf");
}

TEST_CASE("accept_document refuses a fake image and a type not on the list, in the plan's words",
          "[document_store]")
{
	for(const auto* name: {"logo.png", "logo.JPG", "photo.jpeg", "art.webp", "mark.svg"})
	{
		INFO(name);
		const auto refused = documents::accept_document(name, "this is not an image");
		REQUIRE_FALSE(refused.has_value());
		CHECK(refused.error() == "That file is named as an image but is not one.");
	}

	for(const auto* name: {"setup.exe", "noextension", "archive.zip", ".pdf"})
	{
		INFO(name);
		const auto refused = documents::accept_document(name, "MZ...");
		REQUIRE_FALSE(refused.has_value());
		CHECK(refused.error() ==
		      "That file type is not accepted. Accepted: PDF, Word, Excel, PowerPoint, CSV, Text, STEP, STL, F3D and "
		      "images (JPEG, PNG, WebP, SVG).");
	}

	const auto none = documents::accept_document("", "");
	REQUIRE_FALSE(none.has_value());
	CHECK(none.error() == "Choose a file to upload.");
}

TEST_CASE("an added document's file is <id>.<kind> holding the exact bytes, Exif included", "[document_store]")
{
	env        e{"document-store-add"};
	const auto accepted = documents::accept_document("team-photo.jpg", jpeg_with_exif());
	REQUIRE(accepted.has_value());

	const auto id = documents::add_document(e.db, e.root, e.doc("  Team photo ", "team-photo.jpg"), *accepted);
	REQUIRE(id.has_value());

	const auto file = e.root / "documents" / (std::to_string(*id) + ".jpeg");
	CHECK(documents::stored_path(e.root, *id, "jpeg") == file);
	REQUIRE(std::filesystem::exists(file));
	CHECK(read(file) == jpeg_with_exif());
	CHECK(read(file).find("GPSLatitude") != std::string::npos);

	const auto row = e.db.find(*id);
	REQUIRE(row.has_value());
	CHECK(row->title == "Team photo");
	CHECK(row->display_name == "team-photo.jpg");
	CHECK(row->kind == "jpeg");
	CHECK(row->size_bytes == static_cast<std::int64_t>(jpeg_with_exif().size()));
	CHECK(row->uploaded_by == 4);

	// Nothing under the uploaded name.
	CHECK_FALSE(std::filesystem::exists(e.root / "documents" / "team-photo.jpg"));
}

TEST_CASE("add_document refuses bad fields before writing anything", "[document_store]")
{
	env        e{"document-store-refuse"};
	const auto accepted = *documents::accept_document("plan.pdf", "%PDF");
	auto       blank    = e.doc("  ", "plan.pdf");
	CHECK(documents::add_document(e.db, e.root, blank, accepted).error() == documents::document_error::empty_title);
	auto nobody         = e.doc("Plan", "plan.pdf");
	nobody.fields.roles = 0;
	CHECK(documents::add_document(e.db, e.root, nobody, accepted).error() == documents::document_error::no_roles);
	auto lost              = e.doc("Plan", "plan.pdf");
	lost.fields.heading_id = 9999;
	CHECK(documents::add_document(e.db, e.root, lost, accepted).error() ==
	      documents::document_error::heading_not_found);
	CHECK(e.db.documents().empty());
	CHECK_FALSE(std::filesystem::exists(e.root / "documents" / "1.pdf"));
}

TEST_CASE("a file that cannot be written leaves no row", "[document_store]")
{
	env        e{"document-store-readonly"};
	const auto dir = e.root / "documents";
	std::filesystem::create_directories(dir);
	std::filesystem::permissions(dir, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);

	const auto accepted = *documents::accept_document("plan.pdf", "%PDF-1.7 the plan");
	const auto id       = documents::add_document(e.db, e.root, e.doc("Plan", "plan.pdf"), accepted);

	std::filesystem::permissions(dir, std::filesystem::perms::owner_all);
	REQUIRE_FALSE(id.has_value());
	CHECK(id.error() == documents::document_error::file_failed);
	CHECK(e.db.documents().empty());
	CHECK(std::filesystem::is_empty(dir));
}

TEST_CASE("remove_document removes the file and the row", "[document_store]")
{
	env        e{"document-store-remove"};
	const auto accepted = *documents::accept_document("plan.pdf", "%PDF");
	const auto id       = *documents::add_document(e.db, e.root, e.doc("Plan", "plan.pdf"), accepted);
	const auto file     = documents::stored_path(e.root, id, "pdf");
	REQUIRE(std::filesystem::exists(file));

	CHECK(documents::remove_document(e.db, e.root, id).has_value());
	CHECK_FALSE(std::filesystem::exists(file));
	CHECK_FALSE(e.db.find(id).has_value());
	CHECK(documents::remove_document(e.db, e.root, id).error() == documents::document_error::not_found);
}

TEST_CASE("remove_document drops a row whose file is already gone", "[document_store]")
{
	env        e{"document-store-gone"};
	const auto accepted = *documents::accept_document("plan.pdf", "%PDF");
	const auto id       = *documents::add_document(e.db, e.root, e.doc("Plan", "plan.pdf"), accepted);
	std::filesystem::remove(documents::stored_path(e.root, id, "pdf"));

	CHECK(documents::remove_document(e.db, e.root, id).has_value());
	CHECK_FALSE(e.db.find(id).has_value());
}

TEST_CASE("remove_document under a write held past the busy timeout answers busy and keeps both",
          "[document_store]")
{
	env        e{"document-store-busy"};
	const auto accepted = *documents::accept_document("plan.pdf", "%PDF");
	const auto id       = *documents::add_document(e.db, e.root, e.doc("Plan", "plan.pdf"), accepted);

	std::expected<void, documents::document_error> result;
	const auto                                     outcome = run_under_held_write(
    e.db_path, [&] { result = documents::remove_document(e.db, e.root, id); },
    std::chrono::milliseconds{db::busy_timeout_ms + 1000});
	INFO(outcome.what);
	CHECK_FALSE(outcome.threw);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == documents::document_error::busy);
	CHECK(std::filesystem::exists(documents::stored_path(e.root, id, "pdf")));
	CHECK(e.db.find(id).has_value());
}

TEST_CASE("add_document under a write held past the busy timeout answers file_failed and leaves nothing",
          "[document_store]")
{
	env        e{"document-store-add-busy"};
	const auto accepted = *documents::accept_document("plan.pdf", "%PDF-1.7 the plan");

	std::expected<long long, documents::document_error> result  = 0;
	const auto                                          outcome = run_under_held_write(
    e.db_path, [&] { result = documents::add_document(e.db, e.root, e.doc("Plan", "plan.pdf"), accepted); },
    std::chrono::milliseconds{db::busy_timeout_ms + 1000});
	INFO(outcome.what);
	CHECK_FALSE(outcome.threw);
	REQUIRE_FALSE(result.has_value());
	// Never busy: an uploader always reads "nothing was added".
	CHECK(result.error() == documents::document_error::file_failed);
	CHECK(e.db.documents().empty());
	const auto dir = e.root / "documents";
	CHECK((!std::filesystem::exists(dir) || std::filesystem::is_empty(dir)));
}

TEST_CASE("remove_document refused at commit keeps the row and the file, and never removes them later",
          "[document_store]")
{
	// The row's delete is written, and only its COMMIT is refused: the file
	// must still be there (the row is deleted first and the file after the
	// commit), and the delete must not ride this instance's next transaction.
	env        e{"document-store-remove-commit"};
	const auto accepted = *documents::accept_document("plan.pdf", "%PDF");
	const auto id       = *documents::add_document(e.db, e.root, e.doc("Plan", "plan.pdf"), accepted);
	const auto file     = documents::stored_path(e.root, id, "pdf");

	std::expected<void, documents::document_error> result;
	const auto                                     outcome = run_under_held_read(
    e.db_path, [&] { result = documents::remove_document(e.db, e.root, id); },
    std::chrono::milliseconds{db::busy_timeout_ms + 1000});
	INFO(outcome.what);
	CHECK_FALSE(outcome.threw);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == documents::document_error::busy);
	CHECK(std::filesystem::exists(file));
	CHECK_NOTHROW(e.db.documents());
	CHECK(e.db.find(id).has_value());
	CHECK_NOTHROW(e.db.add_heading("Later"));
	documents::document_db fresh{e.db_path};
	CHECK(fresh.find(id).has_value());
	CHECK(std::filesystem::exists(file));
}

TEST_CASE("remove_document whose file cannot be removed still removes the row, and leaves the file",
          "[document_store]")
{
	// The row first, then the file: a file that will not go is an orphan
	// nobody can reach (logged), never a listed row pointing at nothing.
	env        e{"document-store-remove-file-stuck"};
	const auto accepted = *documents::accept_document("plan.pdf", "%PDF");
	const auto id       = *documents::add_document(e.db, e.root, e.doc("Plan", "plan.pdf"), accepted);
	const auto file     = documents::stored_path(e.root, id, "pdf");
	const auto dir      = file.parent_path();
	std::filesystem::permissions(dir, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);

	const auto result = documents::remove_document(e.db, e.root, id);
	std::filesystem::permissions(dir, std::filesystem::perms::owner_all);
	CHECK(result.has_value());
	CHECK_FALSE(e.db.find(id).has_value());
	CHECK(std::filesystem::exists(file));
}

TEST_CASE("add_document refused at commit leaves no row and no file, now or later", "[document_store]")
{
	env        e{"document-store-add-commit"};
	const auto accepted = *documents::accept_document("plan.pdf", "%PDF-1.7 the plan");

	std::expected<long long, documents::document_error> result  = 0;
	const auto                                          outcome = run_under_held_read(
    e.db_path, [&] { result = documents::add_document(e.db, e.root, e.doc("Plan", "plan.pdf"), accepted); },
    std::chrono::milliseconds{db::busy_timeout_ms + 1000});
	INFO(outcome.what);
	CHECK_FALSE(outcome.threw);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == documents::document_error::file_failed);
	CHECK_NOTHROW(e.db.documents());
	CHECK(e.db.documents().empty());
	CHECK_NOTHROW(e.db.add_heading("Later"));
	documents::document_db fresh{e.db_path};
	CHECK(fresh.documents().empty());
	const auto dir = e.root / "documents";
	CHECK((!std::filesystem::exists(dir) || std::filesystem::is_empty(dir)));
}

TEST_CASE("document links: deleting a link removes the row and touches no file",
          "[document_store][document_links]")
{
	env        e{"document-store-link"};
	const auto link = e.db.insert_link({.heading_id  = e.heading,
	                                    .title       = "Game manual",
	                                    .description = "",
	                                    .roles       = documents::role_bit(auth::role::student),
	                                    .url         = "https://frc-manual.firstinspires.org/2027/manual.pdf"},
	                                   4);
	REQUIRE(link.has_value());
	// Files a link never has: planted to show nothing on disk is touched.
	const auto dir = e.root / std::string{documents::documents_dirname};
	std::filesystem::create_directories(dir);
	const auto as_link = dir / (std::to_string(*link) + ".link");
	const auto as_pdf  = dir / (std::to_string(*link) + ".pdf");
	std::ofstream{as_link} << "planted";
	std::ofstream{as_pdf} << "%PDF";

	CHECK(documents::remove_document(e.db, e.root, *link).has_value());
	CHECK_FALSE(e.db.find(*link).has_value());
	CHECK(std::filesystem::exists(as_link));
	CHECK(std::filesystem::exists(as_pdf));
}
