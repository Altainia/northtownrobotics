#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <string>
#include <system_error>
#include <unistd.h>

#include "admin/people_editor.hpp"
#include "admin_test_fixture.hpp"

namespace
{
	media::manifest_document with_one_of_each()
	{
		media::manifest_document document;

		staff_entry coach;
		coach.name      = "A Coach";
		coach.role      = "Head coach";
		coach.email     = "coach@example.edu";
		coach.ordinal   = 1;
		coach.published = true;
		document.staff.push_back(coach);

		alumni_entry alumnus;
		alumnus.name      = "A Graduate";
		alumnus.grad_year = 2020;
		alumnus.team_role = "Driver";
		alumnus.note      = "Studying engineering";
		alumnus.published = true;
		document.alumni.push_back(alumnus);

		return document;
	}

	// A manifest with one of everything: an asset and a media item besides
	// the staff and alumni entry, so a test can assert that mutating people
	// leaves the rest of the document untouched. See manifest_writer::save:
	// it writes what it is handed, and the rescan then prunes everything
	// absent from it — so an editor that reconstructs a fresh document from
	// only the fields it renders would silently delete every asset and every
	// gallery entry on its first save.
	media::manifest_document with_one_of_everything()
	{
		media::manifest_document document = with_one_of_each();

		asset_entry asset;
		asset.key      = "team.photo";
		asset.path     = "img/team.jpg";
		asset.alt_text = "The team, posed in the shop";
		asset.credit   = "A parent volunteer";
		document.assets.push_back(asset);

		media_item_entry item;
		item.year      = 2025;
		item.album     = "Build season";
		item.caption   = "Assembling the drivetrain";
		item.asset_key = "team.photo";
		item.ordinal   = 1;
		document.media_items.push_back(item);

		return document;
	}

	int count_files(const std::filesystem::path& directory)
	{
		if(!std::filesystem::exists(directory))
		{
			return 0;
		}
		int found = 0;
		for(const auto& entry: std::filesystem::directory_iterator{directory})
		{
			if(entry.is_regular_file())
			{
				++found;
			}
		}
		return found;
	}
} // namespace

TEST_CASE("the people editor lists staff and alumni", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-list"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("A Coach") != std::string::npos);
	CHECK(html.find("A Graduate") != std::string::npos);
}

TEST_CASE("unpublishing hides someone without deleting them", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-unpublish"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-unpublish-0");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.staff.size() == 1);
	// Still there, not shown. This stays available and unchanged for the case
	// where the data may be wanted again.
	CHECK_FALSE(reloaded.document.staff[0].published);
	CHECK(fixture.media.load_staff(true).empty());
	CHECK(fixture.media.load_staff(false).size() == 1);
}

TEST_CASE("deleting a person removes them from the manifest and from the store", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-delete"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);
	REQUIRE(fixture.media.load_staff(false).size() == 1);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-delete-0");

	// The full takedown sequence: rewrite the manifest without the entry, then
	// re-scan, which prunes their database rows. No restart.
	CHECK(fixture.manifest.load().document.staff.empty());
	CHECK(fixture.media.load_staff(false).empty());
}

TEST_CASE("deleting a person purges every manifest backup", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-purge"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	// A second save, so there is a backup naming nobody in particular as well
	// as one naming the person about to be removed.
	auto second = with_one_of_each();
	second.alumni[0].note = "A different note";
	REQUIRE(fixture.seed_manifest(second).ok);
	REQUIRE(count_files(fixture.manifest.backups_dir()) >= 1);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-delete-0");

	// ALL of them. A backup is a copy of the manifest, and a manifest that
	// still names someone who asked to be removed is a retained record of
	// exactly what they asked to have removed. A selective scrub is one missed
	// field away from an incomplete takedown with nothing to make the failure
	// visible.
	CHECK(count_files(fixture.manifest.backups_dir()) == 0);
}

TEST_CASE("the delete control says what it will destroy before it is pressed", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-warning"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	// The cost of the whole-directory purge is real — rollback for unrelated
	// recent edits is discarded too — so the screen says so before the delete
	// proceeds rather than after.
	CHECK(html.find("cannot be undone") != std::string::npos);
	CHECK(html.find("every backup") != std::string::npos);
}

TEST_CASE("no tier-2 edit records a revision", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-no-history"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-unpublish-0");
	click(*widget, "alumni-delete-0");

	// Tier-2 gets NO revision history. A revision retains what a row used to
	// say, which for tier-2 means retaining a student's name or an alumni entry
	// after they have asked to be removed — quietly breaking the guarantee
	// README.md makes in as many words. The timestamped manifest backups are
	// the rollback mechanism, and a takedown purges those.
	CHECK(fixture.revisions.recent(50).empty());
}

TEST_CASE("editing a staff member saves the whole document, not just the people slice", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-whole-doc-edit"};
	fixture.write_media_file("img/team.jpg");
	REQUIRE(fixture.seed_manifest(with_one_of_everything()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "staff-role-0", "Assistant coach");
	click(*widget, "staff-save-0");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.staff.size() == 1);
	CHECK(reloaded.document.staff[0].role == "Assistant coach");
	// The asset and the gallery entry this screen never rendered must
	// survive untouched. manifest_writer::save() has no merge: it writes
	// what it is handed, and the rescan prunes everything absent from it.
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "team.photo");
	REQUIRE(reloaded.document.media_items.size() == 1);
	CHECK(reloaded.document.media_items[0].asset_key == "team.photo");
	CHECK(fixture.media.find_asset("team.photo").has_value());
}

TEST_CASE("deleting a staff member saves the whole document, not just the people slice", "[people_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-whole-doc-delete"};
	fixture.write_media_file("img/team.jpg");
	REQUIRE(fixture.seed_manifest(with_one_of_everything()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-delete-0");

	const auto reloaded = fixture.manifest.load();
	CHECK(reloaded.document.staff.empty());
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "team.photo");
	REQUIRE(reloaded.document.media_items.size() == 1);
	CHECK(reloaded.document.media_items[0].asset_key == "team.photo");
	CHECK(fixture.media.find_asset("team.photo").has_value());
}

TEST_CASE("a takedown reports when a manifest backup could not be confirmed purged", "[people_editor]")
{
	// This test's only mechanism for making purge_backups()/
	// backups_dir_is_empty() fail is stripping read permission from
	// backups_dir, below. Root (uid 0) does not obey filesystem
	// permissions — CAP_DAC_OVERRIDE bypasses the read check entirely — so
	// under root the directory_iterator calls this test depends on would
	// both succeed anyway, the purge would actually go through to
	// completion, and the "not confirmed empty" branch this test exists to
	// exercise would never run at all. A skip would let that happen
	// silently; failing loudly here means a root CI run cannot certify a
	// takedown safety-net test that never touched the code it is meant to
	// verify.
	if(::geteuid() == 0)
	{
		FAIL("running as root (uid 0): filesystem permissions are not enforced, so this test cannot force "
		     "purge_backups()/backups_dir_is_empty() to fail by stripping read permission from backups_dir, and "
		     "the incomplete-purge branch in people_editor_screen::delete_staff goes completely unexercised. "
		     "Run this test as a non-root user.");
	}

	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"people-purge-incomplete"};
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);
	// A second save so backups_dir actually gets created (the first save has
	// no prior on-disk manifest to back up) and owner_all-permissioned by
	// manifest_writer itself.
	auto second            = with_one_of_each();
	second.alumni[0].note = "A different note";
	REQUIRE(fixture.seed_manifest(second).ok);

	const auto backups_dir = fixture.manifest.backups_dir();
	REQUIRE(std::filesystem::exists(backups_dir));

	// Strip read permission from backups_dir, keeping write+execute. A stat
	// on a path inside it (what unused_backup_path's exists() check and
	// copy_file's open-by-name both do) needs only search (x) on the
	// directory, so the delete's own save() can still write its rollback
	// backup — but listing the directory's contents (what purge_backups()
	// and backups_dir_is_empty() both do via directory_iterator) needs read
	// (r), which is now denied. That reproduces the exact case
	// backups_dir_is_empty() exists to catch: the purge cannot even tell
	// whether it worked, and fails closed by reporting "not confirmed empty"
	// rather than staying silent.
	std::error_code perm_error;
	std::filesystem::permissions(backups_dir,
	                             std::filesystem::perms::owner_write | std::filesystem::perms::owner_exec,
	                             std::filesystem::perm_options::replace, perm_error);
	REQUIRE_FALSE(perm_error);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-delete-0");

	CHECK_FALSE(fixture.manifest.backups_dir_is_empty());
	const auto summary = text_of(*widget, "people-editor-summary");
	CHECK(summary.find("backups may remain") != std::string::npos);
	CHECK(summary.find(backups_dir.string()) != std::string::npos);

	// Restore permissions so the fixture's own teardown can remove_all()
	// the temp directory tree without leaking files past this test.
	std::filesystem::permissions(backups_dir, std::filesystem::perms::owner_all,
	                             std::filesystem::perm_options::replace, perm_error);
}
