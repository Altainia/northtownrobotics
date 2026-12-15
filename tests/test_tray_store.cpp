#include <vips/vips.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include "db/immediate_sqlite3.hpp"
#include "held_write.hpp"
#include "media/image_shrink.hpp"
#include "media/tray_store.hpp"
#include "media/upload_guard.hpp"
#include "temp_path.hpp"

namespace
{
	struct vips_init_once
	{
		vips_init_once() { media::init_vips(); }
	} const init_once;

	// A JPEG of the given size carrying an EXIF block (orientation 1 is written
	// as EXIF by libvips), so the stored file's lack of one is a real change.
	std::string make_jpeg(int width, int height)
	{
		VipsImage* base = nullptr;
		REQUIRE(vips_black(&base, width, height, "bands", 3, nullptr) == 0);
		vips_image_set_int(base, VIPS_META_ORIENTATION, 1);
		void*       data = nullptr;
		std::size_t size = 0;
		REQUIRE(vips_jpegsave_buffer(base, &data, &size, "Q", 80, nullptr) == 0);
		std::string out(static_cast<const char*>(data), size);
		g_free(data);
		g_object_unref(base);
		return out;
	}

	std::string read(const std::filesystem::path& p)
	{
		std::ifstream f{p, std::ios::binary};
		return {std::istreambuf_iterator<char>{f}, {}};
	}

	struct env
	{
		std::filesystem::path root;
		media::tray_db        db;
		env(const std::string& stem): root{test_support::unique_temp_path(stem)}, db{root.string() + ".sqlite3"}
		{
			std::filesystem::create_directories(root);
		}
	};
} // namespace

TEST_CASE("next_tray_key skips taken keys", "[tray_store]")
{
	CHECK(media::next_tray_key("2026-12-01", {"photo.2026-12-01-1", "photo.2026-12-01-2"}) == "photo.2026-12-01-3");
	CHECK(media::next_tray_key("2026-12-01", {}) == "photo.2026-12-01-1");
	// The lowest unused, not the highest plus one.
	CHECK(media::next_tray_key("2026-12-01", {"photo.2026-12-01-2"}) == "photo.2026-12-01-1");
	CHECK(media::next_tray_key("2026-12-02", {"photo.2026-12-01-1"}) == "photo.2026-12-02-1");
}

TEST_CASE("a tray upload never uses the uploaded name", "[tray_store]")
{
	env               e{"tray-store-name"};
	media::tray_photo p;
	const auto        err =
	  media::accept_tray_upload(e.db, e.root, {}, make_jpeg(40, 30), "ava-quill-headshot.jpg", 5, "2026-12-01", &p);
	REQUIRE(err.empty());
	CHECK(p.key.find("ava") == std::string::npos);
	CHECK(p.file.find("ava") == std::string::npos);
	CHECK(p.key == "photo.2026-12-01-1");
	CHECK(p.file == "2026-12-01-1.jpg");
	CHECK(p.original_name == "ava-quill-headshot.jpg");
	CHECK(e.db.find_by_key(p.key)->uploaded_by == 5);
	CHECK(std::filesystem::exists(e.root / "tray" / p.file));
}

TEST_CASE("a tray upload is stripped and shrunk", "[tray_store]")
{
	env        e{"tray-store-shrink"};
	const auto input = make_jpeg(4000, 3000);
	REQUIRE(input.find(std::string("Exif\0\0", 6)) != std::string::npos);
	media::tray_photo p;
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, input, "a.jpg", 5, "2026-12-01", &p).empty());
	CHECK(p.width == 2400);
	CHECK(p.height == 1800);
	const auto stored = read(e.root / "tray" / p.file);
	CHECK(stored.find(std::string("Exif\0\0", 6)) == std::string::npos);
	VipsImage* img = vips_image_new_from_buffer(stored.data(), stored.size(), "", nullptr);
	REQUIRE(img != nullptr);
	CHECK(vips_image_get_width(img) == 2400);
	g_object_unref(img);
}

TEST_CASE("no alt text is asked for, and a taken key is skipped", "[tray_store]")
{
	env               e{"tray-store-taken"};
	media::tray_photo p;
	REQUIRE(media::accept_tray_upload(e.db, e.root, {"photo.2026-12-01-1"}, make_jpeg(20, 20), "a.jpg", 5,
	                                  "2026-12-01", &p)
	          .empty());
	CHECK(p.key == "photo.2026-12-01-2");
	// The tray's own rows count too.
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, make_jpeg(20, 20), "b.jpg", 5, "2026-12-01", &p).empty());
	CHECK(p.key == "photo.2026-12-01-1");
}

TEST_CASE("a tray upload hands back what an SVG's cleaner removed", "[tray_store]")
{
	env                      e{"tray-store-svg-notes"};
	std::vector<std::string> notes{"left over"};
	const std::string        svg = "<svg xmlns=\"http://www.w3.org/2000/svg\"><image href=\"#x\"/>"
	                               "<rect width=\"2\" height=\"2\"/></svg>";
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, svg, "a.svg", 5, "2026-12-01", nullptr, &notes).empty());
	CHECK(media::notes_sentence(notes) == "Removed from the SVG: an embedded picture.");

	// A raster has nothing to say, and what was there before is replaced.
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, make_jpeg(20, 20), "b.jpg", 5, "2026-12-01", nullptr, &notes)
	          .empty());
	CHECK(notes.empty());
}

TEST_CASE("a refused upload leaves no file and no row", "[tray_store]")
{
	env        e{"tray-store-refused"};
	const auto err = media::accept_tray_upload(e.db, e.root, {}, "not an image at all", "a.jpg", 5, "2026-12-01");
	CHECK_FALSE(err.empty());
	CHECK(e.db.list().empty());
	const auto dir = e.root / "tray";
	if(std::filesystem::exists(dir))
	{
		CHECK(std::filesystem::is_empty(dir));
	}
}

TEST_CASE("an SVG is accepted cleaned and is not shrunk", "[tray_store]")
{
	env               e{"tray-store-svg"};
	const std::string svg =
	  R"(<svg xmlns="http://www.w3.org/2000/svg" width="10" height="10"><rect width="10" height="10"/></svg>)";
	media::tray_photo p;
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, svg, "logo.svg", 5, "2026-12-01", &p).empty());
	CHECK(p.file == "2026-12-01-1.svg");
	CHECK(read(e.root / "tray" / p.file).find("<rect") != std::string::npos);
}

TEST_CASE("delete_tray_photo removes the file and then the row", "[tray_store]")
{
	env               e{"tray-store-delete"};
	media::tray_photo p;
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, make_jpeg(20, 20), "a.jpg", 5, "2026-12-01", &p).empty());
	REQUIRE(std::filesystem::exists(e.root / "tray" / p.file));
	CHECK(media::delete_tray_photo(e.db, e.root, p.id).empty());
	CHECK_FALSE(std::filesystem::exists(e.root / "tray" / p.file));
	CHECK_FALSE(e.db.find(p.id).has_value());
	CHECK_FALSE(media::delete_tray_photo(e.db, e.root, p.id).empty());
}

// The Photos tab's Delete while another session writes. It used to remove the
// file and then the row, so a row delete that gave up after the busy timeout
// threw (ending the person's session) with the file already gone. The write
// lock is taken before anything is touched: a lock that never comes leaves the
// file and the row, and says so, and nothing is thrown.
TEST_CASE("delete_tray_photo that cannot get the write lock keeps the file and the row", "[tray_store]")
{
	env               e{"tray-store-busy"};
	media::tray_photo p;
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, make_jpeg(20, 20), "a.jpg", 5, "2026-12-01", &p).empty());

	std::string error;
	const auto  outcome = run_under_held_write(
    e.root.string() + ".sqlite3", [&] { error = media::delete_tray_photo(e.db, e.root, p.id); },
    std::chrono::milliseconds{db::busy_timeout_ms + 1000});
	INFO("delete: " << outcome.what);
	CHECK_FALSE(outcome.threw);
	CHECK(error == "That photo could not be deleted just now, so nothing was removed. Try again in a moment.");
	CHECK(std::filesystem::exists(e.root / "tray" / p.file));
	CHECK(e.db.find(p.id).has_value());
}

TEST_CASE("delete_tray_photo waits for a short write and then removes the file and the row", "[tray_store]")
{
	env               e{"tray-store-wait"};
	media::tray_photo p;
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, make_jpeg(20, 20), "a.jpg", 5, "2026-12-01", &p).empty());

	std::string error   = "not run";
	const auto  outcome = run_under_held_write(e.root.string() + ".sqlite3",
	                                           [&] { error = media::delete_tray_photo(e.db, e.root, p.id); });
	INFO("delete: " << outcome.what);
	CHECK_FALSE(outcome.threw);
	CHECK(error.empty());
	CHECK_FALSE(std::filesystem::exists(e.root / "tray" / p.file));
	CHECK_FALSE(e.db.find(p.id).has_value());
}

// Not the lock: another connection takes the table away, so the delete's read
// is a "no such table". It is said as a failure, never as "try again in a
// moment", and nothing was touched.
TEST_CASE("delete_tray_photo failing for anything but the lock says so, and keeps the file", "[tray_store]")
{
	env               e{"tray-store-fault"};
	media::tray_photo p;
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, make_jpeg(20, 20), "a.jpg", 5, "2026-12-01", &p).empty());
	{
		Wt::Dbo::Session other;
		other.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(e.root.string() + ".sqlite3"));
		Wt::Dbo::Transaction t{other};
		other.execute("alter table photo_tray rename to photo_tray_gone");
		t.commit();
	}
	std::string error;
	CHECK_NOTHROW(error = media::delete_tray_photo(e.db, e.root, p.id));
	CHECK(error == "That photo could not be deleted, so nothing was removed.");
	CHECK(std::filesystem::exists(e.root / "tray" / p.file));
}

// The lock had and the file removed, then the commit gives up (another
// session's read outlasts the busy timeout): the row stays, so the answer
// says the file went and the photo is still listed, never "nothing was
// removed". The rolled-back delete is not left queued for this session's next
// transaction to apply, and a second Delete clears the row.
TEST_CASE("delete_tray_photo whose commit fails after the file went says what was removed", "[tray_store]")
{
	env               e{"tray-store-commit"};
	media::tray_photo p;
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, make_jpeg(20, 20), "a.jpg", 5, "2026-12-01", &p).empty());

	std::string error;
	const auto  outcome = run_under_held_read(
    e.root.string() + ".sqlite3", [&] { error = media::delete_tray_photo(e.db, e.root, p.id); },
    std::chrono::milliseconds{db::busy_timeout_ms + 1000});
	INFO("delete: " << outcome.what);
	CHECK_FALSE(outcome.threw);
	CHECK(error == "That photo's file was deleted, but the tray could not be updated, so it is still listed. "
	               "Delete it again to remove it.");
	CHECK_FALSE(std::filesystem::exists(e.root / "tray" / p.file));
	CHECK(e.db.find(p.id).has_value());

	CHECK(media::delete_tray_photo(e.db, e.root, p.id).empty());
	CHECK_FALSE(e.db.find(p.id).has_value());
}

namespace
{
	// Whether another connection could take the write lock right now, waiting
	// for nothing.
	bool write_lock_free(const std::string& db_path)
	{
		Wt::Dbo::backend::Sqlite3 probe{db_path};
		probe.executeSql("pragma busy_timeout = 0");
		try
		{
			probe.executeSql("begin immediate");
			probe.executeSql("rollback");
			return true;
		}
		catch(const Wt::Dbo::Exception&)
		{
			return false;
		}
	}
} // namespace

// The Photos tab asks whether a draft uses the photo inside the delete's write
// lock: drafts live in the same database file, so no draft can be saved between
// that answer and the row's delete. A use found keeps the file and the row.
TEST_CASE("delete_tray_photo asks whether the photo is in use under the write lock", "[tray_store]")
{
	env               e{"tray-store-in-use"};
	media::tray_photo p;
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, make_jpeg(20, 20), "a.jpg", 5, "2026-12-01", &p).empty());
	const auto path = e.root.string() + ".sqlite3";

	bool        asked     = false;
	bool        lock_free = true;
	std::string asked_key;
	const auto  error = media::delete_tray_photo(e.db, e.root, p.id, [&](const media::tray_photo& photo) {
    asked     = true;
    asked_key = photo.key;
    lock_free = write_lock_free(path);
    return std::string{"Nothing was deleted. It is used in the draft of the FRC page."};
  });
	CHECK(asked);
	CHECK(asked_key == p.key);
	CHECK_FALSE(lock_free);
	CHECK(error == "Nothing was deleted. It is used in the draft of the FRC page.");
	CHECK(std::filesystem::exists(e.root / "tray" / p.file));
	CHECK(e.db.find(p.id).has_value());

	// Not in use: deleted.
	CHECK(
	  media::delete_tray_photo(e.db, e.root, p.id, [](const media::tray_photo&) { return std::string{}; }).empty());
	CHECK_FALSE(e.db.find(p.id).has_value());
}

TEST_CASE("delete_tray_photo drops a row whose file was removed by hand, and frees its key", "[tray_store]")
{
	env               e{"tray-store-gone"};
	media::tray_photo p;
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, make_jpeg(20, 20), "a.jpg", 5, "2026-12-01", &p).empty());
	std::filesystem::remove(e.root / "tray" / p.file);
	CHECK(media::delete_tray_photo(e.db, e.root, p.id).empty());
	CHECK_FALSE(e.db.find(p.id).has_value());
	media::tray_photo q;
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, make_jpeg(20, 20), "b.jpg", 5, "2026-12-01", &q).empty());
	CHECK(q.key == p.key);
}

TEST_CASE("delete_tray_photo refuses a row naming a path outside tray/", "[tray_store]")
{
	env               e{"tray-store-outside"};
	media::tray_photo bad;
	bad.key         = "photo.2026-12-01-9";
	bad.file        = "../img/x.jpg";
	bad.uploaded_by = 5;
	bad.uploaded_at = Wt::WDateTime::currentDateTime();
	bad.id          = e.db.add(bad);
	REQUIRE(bad.id != 0);
	CHECK_FALSE(media::delete_tray_photo(e.db, e.root, bad.id).empty());
	CHECK(e.db.find(bad.id).has_value());
}

TEST_CASE("an upload never replaces a file already at its key's name", "[tray_store]")
{
	env e{"tray-store-collide"};
	std::filesystem::create_directories(e.root / "tray");
	// A file with no row (hand-copied, or left by a crash) at the first key's name.
	{
		std::ofstream f{e.root / "tray" / "2026-12-01-1.jpg", std::ios::binary};
		f << "earlier file";
	}
	media::tray_photo p;
	REQUIRE(media::accept_tray_upload(e.db, e.root, {}, make_jpeg(20, 20), "a.jpg", 5, "2026-12-01", &p).empty());
	CHECK(p.key == "photo.2026-12-01-2");
	CHECK(read(e.root / "tray" / "2026-12-01-1.jpg") == "earlier file");
	CHECK(std::filesystem::exists(e.root / "tray" / p.file));
	CHECK(e.db.list().size() == 1);
}

TEST_CASE("a key taken in the tray after the choice is skipped and the earlier photo survives", "[tray_store]")
{
	env               e{"tray-store-race"};
	media::tray_photo first;
	REQUIRE(
	  media::accept_tray_upload(e.db, e.root, {}, make_jpeg(20, 20), "a.jpg", 5, "2026-12-01", &first).empty());
	const auto        before = read(e.root / "tray" / first.file);
	media::tray_photo second;
	REQUIRE(
	  media::accept_tray_upload(e.db, e.root, {}, make_jpeg(30, 30), "b.jpg", 6, "2026-12-01", &second).empty());
	CHECK(second.key != first.key);
	CHECK(read(e.root / "tray" / first.file) == before);
	CHECK(e.db.list().size() == 2);
	// No temp files left behind.
	for(const auto& entry: std::filesystem::directory_iterator{e.root / "tray"})
	{
		CHECK(entry.path().filename().string().front() != '.');
	}
}
