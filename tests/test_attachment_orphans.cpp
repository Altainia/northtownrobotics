// test_attachment_orphans -- reconciling <media_dir>/tasks/ against the
// task_attachment table, in BOTH directions, and never touching either.
//
// The gap this closes is docs/known-issues.md's "Nothing scans media/tasks/
// for orphans": a row whose file was hand-deleted, or a file whose row was,
// had no automated path back into agreement and nothing reported the
// disagreement. The worst of the three orphans that entry records is a file
// left behind by a FAILED unlink during a takedown -- the row is gone, and
// attachment_resource serves the bytes straight off disk without ever reading
// a row, so the photograph somebody asked to have removed is still live to the
// whole board and the screen's only way to list it has just gone.
//
// Every case here also asserts that NOTHING WAS DELETED. That is not padding:
// media::scan, the closest thing in this codebase, prunes database rows on a
// clean scan, and the wrong instinct copied from it here would destroy student
// photographs with no backup and no undo. See attachment_orphans.hpp.
#include <unistd.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "tasks/attachment_orphans.hpp"
#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	// A database and a media directory that go away together. media_root is
	// built beside the database file and under the system temp directory, and
	// the destructor's remove_all is only safe because of it -- the same rule
	// (and the same reasoning) as tests/admin_test_fixture.hpp's editor_fixture.
	struct orphan_fixture
	{
		temp_db               file{"tasks-orphans"};
		std::filesystem::path media_root;
		tasks::task_db        db;
		long long             task_id{0};

		orphan_fixture(): media_root{file.path() + "-media"}, db{file.path()}
		{
			const auto canonical_temp = std::filesystem::weakly_canonical(std::filesystem::temp_directory_path());
			const auto canonical_media = std::filesystem::weakly_canonical(media_root);
			const auto mismatch_at     = std::mismatch(canonical_temp.begin(), canonical_temp.end(),
			                                           canonical_media.begin(), canonical_media.end());
			REQUIRE(mismatch_at.first == canonical_temp.end());

			task_id = db.create_task(minimal_task("Rebuild the intake"), /*actor_id=*/1);
			REQUIRE(task_id != 0);
		}

		~orphan_fixture()
		{
			std::error_code ec;
			// Restored first: a case that locked the directory to force a
			// listing failure cannot be allowed to defeat its own cleanup.
			std::filesystem::permissions(media_root / "tasks", std::filesystem::perms::owner_all,
			                             std::filesystem::perm_options::replace, ec);
			std::filesystem::remove_all(media_root, ec);
		}

		orphan_fixture(const orphan_fixture&)            = delete;
		orphan_fixture& operator=(const orphan_fixture&) = delete;

		// A row only -- no bytes. The half a hand edit leaves behind.
		long long add_row(const std::string& display_name, const std::string& kind = "jpeg")
		{
			const tasks::accepted_attachment accepted{kind, "fake-bytes", display_name};
			const auto id = db.add_attachment(task_id, /*uploader_id=*/2, accepted, "");
			REQUIRE(id != 0);
			return id;
		}

		// A file only -- no row. The other half.
		std::filesystem::path write_file(const std::string& name, const std::string& bytes = "fake-bytes")
		{
			std::filesystem::create_directories(media_root / "tasks");
			const auto path = media_root / "tasks" / name;
			std::ofstream out{path, std::ios::binary};
			out << bytes;
			out.close();
			REQUIRE(std::filesystem::exists(path));
			return path;
		}

		// Both, at the name comment_thread.cpp's store_attachment writes:
		// <media_dir>/tasks/<id>.<kind>.
		long long attach(const std::string& display_name, const std::string& kind = "jpeg")
		{
			const auto id = add_row(display_name, kind);
			write_file(std::to_string(id) + "." + kind);
			return id;
		}

		tasks::attachment_orphan_report scan() { return tasks::find_attachment_orphans(db, media_root); }

		std::size_t files_on_disk() const
		{
			std::error_code ec;
			std::size_t     count = 0;
			for(auto it = std::filesystem::directory_iterator{media_root / "tasks", ec};
			    !ec && it != std::filesystem::directory_iterator{}; it.increment(ec))
			{
				++count;
			}
			return count;
		}
	};

	bool names_file(const tasks::attachment_orphan_report& report, const std::string& stored_name)
	{
		return std::any_of(report.files_without_rows.begin(), report.files_without_rows.end(),
		                   [&](const tasks::orphan_file& f) { return f.stored_name == stored_name; });
	}

	bool names_row(const tasks::attachment_orphan_report& report, long long id)
	{
		return std::any_of(report.rows_without_files.begin(), report.rows_without_files.end(),
		                   [&](const tasks::orphan_row& r) { return r.id == id; });
	}

	bool names_unrecognised(const tasks::attachment_orphan_report& report, const std::string& name)
	{
		return std::find(report.unrecognised_files.begin(), report.unrecognised_files.end(), name)
		       != report.unrecognised_files.end();
	}
} // namespace

TEST_CASE("a store whose files and rows agree reports nothing", "[attachment_orphans]")
{
	orphan_fixture f;
	f.attach("intake.jpg");
	f.attach("drawing.pdf", "pdf");

	const auto report = f.scan();

	CHECK(report.in_agreement());
	CHECK(report.disagreement_count() == 0);
	CHECK(report.files_without_rows.empty());
	CHECK(report.rows_without_files.empty());
	CHECK(report.unrecognised_files.empty());
	CHECK(report.errors.empty());
	CHECK_FALSE(report.listing_failed);
	CHECK_FALSE(report.directory_absent);
	// Both files survive a scan that found them in order.
	CHECK(f.files_on_disk() == 2);
}

TEST_CASE("a WebP and an SVG attachment, with their files, are in agreement", "[attachment_orphans]")
{
	// The kinds the site's image types brought: a scan that did not know them
	// would call each file unrecognised and each row missing its file.
	orphan_fixture f;
	f.attach("photo.webp", "webp");
	f.attach("layout.svg", "svg");

	const auto report = f.scan();

	CHECK(report.in_agreement());
	CHECK(report.unrecognised_files.empty());
	CHECK(f.files_on_disk() == 2);
}

TEST_CASE("a file whose row was hand-deleted is found, and left alone", "[attachment_orphans]")
{
	// The severe direction. attachment_resource resolves
	// <media_dir>/tasks/<id>.<kind> straight off disk and never reads the
	// task_attachment row, so this file is still being served to every
	// use_task_board holder with nothing in the database recording it.
	orphan_fixture f;
	const auto     kept = f.attach("intake.jpg");
	f.write_file("999.jpeg", "twelve-bytes");

	const auto report = f.scan();

	CHECK_FALSE(report.in_agreement());
	REQUIRE(report.files_without_rows.size() == 1);
	CHECK(report.files_without_rows.front().stored_name == "999.jpeg");
	CHECK(report.files_without_rows.front().path == f.media_root / "tasks" / "999.jpeg");
	CHECK(report.files_without_rows.front().byte_size == 12);
	// The other direction is clean, and the healthy row is not swept up in it.
	CHECK(report.rows_without_files.empty());
	CHECK_FALSE(names_file(report, std::to_string(kept) + ".jpeg"));
	CHECK(f.db.all_attachments().size() == 1);

	// NEVER deleted. This is the whole position of this module.
	CHECK(std::filesystem::exists(f.media_root / "tasks" / "999.jpeg"));
	CHECK(f.files_on_disk() == 2);
}

TEST_CASE("a row whose file is missing is found, and the row is left alone", "[attachment_orphans]")
{
	orphan_fixture f;
	const auto     healthy = f.attach("intake.jpg");
	const auto     broken  = f.add_row("lost.jpg");

	const auto report = f.scan();

	CHECK_FALSE(report.in_agreement());
	REQUIRE(report.rows_without_files.size() == 1);
	CHECK(report.rows_without_files.front().id == broken);
	CHECK(report.rows_without_files.front().task_id == f.task_id);
	CHECK(report.rows_without_files.front().display_name == "lost.jpg");
	CHECK(report.rows_without_files.front().stored_name == std::to_string(broken) + ".jpeg");
	CHECK(report.rows_without_files.front().expected_path
	      == f.media_root / "tasks" / (std::to_string(broken) + ".jpeg"));
	CHECK(report.files_without_rows.empty());
	CHECK_FALSE(names_row(report, healthy));

	// The row is still there: this reports, it does not prune. media::scan
	// prunes rows on a clean scan and that is exactly the instinct this
	// module refuses -- the database is the authority here, not the disk.
	CHECK(f.db.all_attachments().size() == 2);
}

TEST_CASE("a file under a name this store never writes is reported, not ignored", "[attachment_orphans]")
{
	// parse_attachment_kind refuses every one of these, so attachment_resource
	// will not serve them -- they are inert. Reported anyway: something that
	// nothing in this codebase wrote is in the store, which is the same drift
	// arriving by a different route.
	orphan_fixture f;
	f.attach("intake.jpg");
	f.write_file("partial-upload.tmp");
	f.write_file("42.bmp");          // a kind this store cannot hold
	f.write_file("42.jpeg.step");    // two dots
	f.write_file("notanumber.jpeg"); // no numeric id
	std::filesystem::create_directories(f.media_root / "tasks" / "7.jpeg");

	const auto report = f.scan();

	CHECK_FALSE(report.in_agreement());
	CHECK(names_unrecognised(report, "partial-upload.tmp"));
	CHECK(names_unrecognised(report, "42.bmp"));
	CHECK(names_unrecognised(report, "42.jpeg.step"));
	CHECK(names_unrecognised(report, "notanumber.jpeg"));
	// A DIRECTORY named like an attachment. safe_resolve requires a regular
	// file, so this is not served either -- but a subdirectory nothing wrote
	// must not be silently skipped, and it must not crash the scan.
	CHECK(names_unrecognised(report, "7.jpeg"));
	CHECK(report.unrecognised_files.size() == 5);
	// Sorted, so the screen renders the same order every time.
	CHECK(std::is_sorted(report.unrecognised_files.begin(), report.unrecognised_files.end()));
	// None of them is claimed as a servable orphan, and none is a row.
	CHECK(report.files_without_rows.empty());
	CHECK(report.rows_without_files.empty());

	CHECK(std::filesystem::exists(f.media_root / "tasks" / "partial-upload.tmp"));
	CHECK(std::filesystem::exists(f.media_root / "tasks" / "7.jpeg"));
}

TEST_CASE("a missing media/tasks directory is the normal state, not an error", "[attachment_orphans]")
{
	// Nothing has ever been uploaded on this deployment. CLAUDE.md records
	// that media/tasks/ is created on first upload rather than provisioned,
	// so a media/ tree copied from elsewhere has no such directory at all.
	orphan_fixture f;
	REQUIRE_FALSE(std::filesystem::exists(f.media_root / "tasks"));

	const auto report = f.scan();

	CHECK(report.directory_absent);
	CHECK(report.in_agreement());
	CHECK(report.errors.empty());
	CHECK_FALSE(report.listing_failed);
	CHECK(report.disagreement_count() == 0);
}

TEST_CASE("with no directory at all, every row is still reported as missing its file", "[attachment_orphans]")
{
	// The absent directory is not an error, but it is not a free pass either:
	// if rows exist and the directory does not, every one of those rows really
	// has lost its file, and saying "in agreement" here would hide it.
	orphan_fixture f;
	const auto     a = f.add_row("one.jpg");
	const auto     b = f.add_row("two.jpg");
	REQUIRE_FALSE(std::filesystem::exists(f.media_root / "tasks"));

	const auto report = f.scan();

	CHECK(report.directory_absent);
	CHECK_FALSE(report.in_agreement());
	CHECK(report.rows_without_files.size() == 2);
	CHECK(names_row(report, a));
	CHECK(names_row(report, b));
	CHECK(report.errors.empty());
}

TEST_CASE("a directory that cannot be read is an error, and neither side is guessed at", "[attachment_orphans]")
{
	if(::geteuid() == 0)
	{
		FAIL("running as root (uid 0): filesystem permissions are not enforced, so an unreadable directory "
		     "cannot be produced and this branch goes unexercised. Run as a non-root user.");
	}

	orphan_fixture f;
	f.attach("intake.jpg");
	std::error_code ec;
	std::filesystem::permissions(f.media_root / "tasks", std::filesystem::perms::none,
	                             std::filesystem::perm_options::replace, ec);
	REQUIRE_FALSE(ec);

	const auto report = f.scan();

	CHECK(report.listing_failed);
	CHECK_FALSE(report.in_agreement());
	REQUIRE(report.errors.size() == 1);
	CHECK(report.errors.front().find("tasks") != std::string::npos);
	// All-or-nothing, exactly as media::scan_result::reconciliation_skipped:
	// a half-read directory would report every row as having lost its file,
	// which is indistinguishable from a store that really had.
	CHECK(report.files_without_rows.empty());
	CHECK(report.rows_without_files.empty());
	CHECK(report.unrecognised_files.empty());
}

TEST_CASE("a file whose kind no longer matches its row counts in both directions", "[attachment_orphans]")
{
	// Neither half of this pair is servable as the other: the route builds the
	// name from the row's own id AND kind, so "3.png" beside a row recorded as
	// jpeg is a file nothing can reach and a row whose bytes are gone.
	orphan_fixture f;
	const auto     id = f.add_row("photo.jpg", "jpeg");
	f.write_file(std::to_string(id) + ".png");

	const auto report = f.scan();

	CHECK_FALSE(report.in_agreement());
	CHECK(report.disagreement_count() == 2);
	CHECK(names_file(report, std::to_string(id) + ".png"));
	CHECK(names_row(report, id));
}

TEST_CASE("an empty board with an empty directory is in agreement", "[attachment_orphans]")
{
	orphan_fixture f;
	std::filesystem::create_directories(f.media_root / "tasks");

	const auto report = f.scan();

	CHECK(report.in_agreement());
	CHECK_FALSE(report.directory_absent);
	CHECK(report.errors.empty());
}

TEST_CASE("orphans on an archived task's attachment are found too", "[attachment_orphans]")
{
	// all_attachments() covers the whole board including archived tasks --
	// which is where the oldest photographs are, and where a takedown request
	// reaches. An orphan check that stopped at live tasks would miss exactly
	// the ones that matter most.
	orphan_fixture f;
	const auto     id = f.add_row("old-photo.jpg");
	const auto     task = f.db.find_task(f.task_id);
	REQUIRE(task.has_value());
	REQUIRE(f.db.archive_task(f.task_id, task->version, /*actor_id=*/1).has_value());

	const auto report = f.scan();

	CHECK(names_row(report, id));
}

TEST_CASE("many orphan files come back sorted", "[attachment_orphans]")
{
	// Directory iteration order is unspecified, so without an explicit sort
	// the screen below would reorder itself between rebuilds.
	orphan_fixture f;
	f.write_file("31.jpeg");
	f.write_file("4.png");
	f.write_file("128.pdf");

	const auto report = f.scan();

	REQUIRE(report.files_without_rows.size() == 3);
	CHECK(std::is_sorted(report.files_without_rows.begin(), report.files_without_rows.end(),
	                     [](const tasks::orphan_file& a, const tasks::orphan_file& b)
	                     { return a.stored_name < b.stored_name; }));
}

TEST_CASE("something that is not a regular file at a row's stored name does not make the row look healthy",
          "[attachment_orphans]")
{
	// The disk side of this reconciliation is "is the row's file THERE", and
	// a name is not a file. attachment_resource::safe_resolve requires a
	// REGULAR file, so a directory (or a dangling symlink, or a socket) at
	// <id>.<kind> serves nothing -- the attachment is just as broken as if
	// nothing were there at all, and reporting the row as healthy because the
	// NAME was taken is a misreport in the one feature whose whole job is
	// reporting accurately.
	//
	// Both lines have to appear: the row is missing its file, AND there is
	// something unrecognised in the folder. A coach shown only the second has
	// been told the confusing half.
	orphan_fixture f;
	const auto     id = f.add_row("photo.jpg", "jpeg");
	std::filesystem::create_directories(f.media_root / "tasks" / (std::to_string(id) + ".jpeg"));

	const auto report = f.scan();

	CHECK(names_row(report, id));
	CHECK(names_unrecognised(report, std::to_string(id) + ".jpeg"));
	CHECK(report.disagreement_count() == 2);
	// Not claimed as a servable orphan either: nothing can serve a directory.
	CHECK(report.files_without_rows.empty());
}

TEST_CASE("a dangling symlink at a row's stored name is the same broken row", "[attachment_orphans]")
{
	// The shape a restored media/ tree produces when the target it pointed at
	// was not restored with it. is_regular_file follows the link and reports
	// false, so this must land exactly where the directory above does.
	orphan_fixture f;
	const auto     id = f.add_row("photo.jpg", "jpeg");
	std::filesystem::create_directories(f.media_root / "tasks");
	std::error_code ec;
	std::filesystem::create_symlink(f.media_root / "tasks" / "nothing-here", 
	                                f.media_root / "tasks" / (std::to_string(id) + ".jpeg"), ec);
	REQUIRE_FALSE(ec);

	const auto report = f.scan();

	CHECK(names_row(report, id));
	CHECK(names_unrecognised(report, std::to_string(id) + ".jpeg"));
	CHECK(report.files_without_rows.empty());
}
