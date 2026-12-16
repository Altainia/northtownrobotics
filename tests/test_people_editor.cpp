#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WFormWidget.h>
#include <Wt/WStringStream.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>
#include <unistd.h>

#include "admin/draft_checks.hpp"
#include "admin/image_picker.hpp"
#include "admin/people_cards.hpp"
#include "admin/people_editor.hpp"
#include "admin/people_order.hpp"
#include "admin_test_fixture.hpp"
#include "admin/media_worklist.hpp"
#include "widgets/form_checkbox.hpp"
#include "widgets/form_switch.hpp"
#include "widgets/modal_dialog.hpp"
#include "png_fixtures.hpp"
#include "put_copy.hpp"
#include "toast_capture.hpp"

// EVERY fixture here signs in as a real administrator, and that is not
// decoration. The staff and alumni takedown re-reads the actor's row immediately
// before it acts, so a session assembled by hand — capabilities set on a
// user_id with no account behind it — is one the delete control correctly
// refuses. Production reaches these screens only behind administer_site
// anyway; the fixtures now say so.

namespace
{
	// A card is a container button: Wt's clicked() on the element itself.
	void open_card(Wt::WWidget& root, const std::string& id)
	{
		auto* const card = find_by_id<Wt::WInteractWidget>(root, id);
		REQUIRE(card != nullptr);
		card->clicked().emit(Wt::WMouseEvent{});
	}

	// A row's Delete asks first: press it, then the question's Delete.
	// "staff-delete-0" opens "staff-delete-confirm-0".
	void confirm_delete(Wt::WWidget& root, const std::string& opener)
	{
		click(root, opener);
		const auto dash = opener.rfind('-');
		click(root, opener.substr(0, dash) + "-confirm" + opener.substr(dash) + "-action");
	}

	media::manifest_document with_one_of_each()
	{
		media::manifest_document document;

		staff_entry coach;
		coach.name      = "A Coach";
		coach.role      = "Head coach";
		coach.email     = "coach@example.edu";
		coach.ordinal   = 1;
		coach.published = true;
		// Words for a photo, should a test give them one: a person's photo
		// is described on their row, or a save is refused.
		coach.words.alt_text = "The head coach at the 2025 regional";
		document.staff.push_back(coach);

		alumni_entry alumnus;
		alumnus.name           = "A Graduate";
		alumnus.grad_year      = 2020;
		alumnus.team_role      = "Driver";
		alumnus.note           = "Studying engineering";
		alumnus.published      = true;
		alumnus.words.alt_text = "A graduate driving the robot";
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
		asset.key  = "team.photo";
		asset.path = "img/team.jpg";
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

	// Three staff, each with a distinct (name, role) identity — the pair
	// staff_matches() checks a row against before a save/publish/delete is
	// allowed to touch it. Used by the concurrent-edit tests below: an
	// out-of-band write removes one of these three while a screen already
	// built from all three is still open.
	media::manifest_document with_three_staff()
	{
		media::manifest_document document;

		staff_entry alice;
		alice.name      = "Alice Coach";
		alice.role      = "Head coach";
		alice.email     = "alice@example.edu";
		alice.ordinal   = 1;
		alice.published = true;
		document.staff.push_back(alice);

		staff_entry bob;
		bob.name      = "Bob Mentor";
		bob.role      = "Build mentor";
		bob.email     = "bob@example.edu";
		bob.ordinal   = 2;
		bob.published = true;
		document.staff.push_back(bob);

		staff_entry carol;
		carol.name      = "Carol Mentor";
		carol.role      = "Electrical mentor";
		carol.email     = "carol@example.edu";
		carol.ordinal   = 3;
		carol.published = true;
		document.staff.push_back(carol);

		return document;
	}

	// Same shape as with_three_staff, for alumni's (name, grad_year)
	// identity instead of staff's (name, role).
	media::manifest_document with_three_alumni()
	{
		media::manifest_document document;

		alumni_entry first;
		first.name      = "Grad One";
		first.grad_year = 2018;
		first.team_role = "Driver";
		first.note      = "Original note for Grad One";
		first.published = true;
		document.alumni.push_back(first);

		alumni_entry second;
		second.name      = "Grad Two";
		second.grad_year = 2019;
		second.team_role = "Programmer";
		second.note      = "Original note for Grad Two";
		second.published = true;
		document.alumni.push_back(second);

		alumni_entry third;
		third.name      = "Grad Three";
		third.grad_year = 2020;
		third.team_role = "Mechanical";
		third.note      = "Original note for Grad Three";
		third.published = true;
		document.alumni.push_back(third);

		return document;
	}

	// Two alumni sharing a (name, grad_year) identity, plus one that doesn't.
	// validate_manifest has no duplicate rule for alumni (unlike staff), so
	// this document saves and scans cleanly on its own — the ambiguity is
	// only a problem for alumni_matches() to catch, which is exactly what
	// the tests below exercise. Modelled on the reproduction that found
	// this: a hand-edited copy of an existing row in media/manifest.json
	// (name and year copied, note not yet changed) IS a duplicate identity,
	// and so is a row edited to match another's. "+ Add alumnus" refuses
	// one, but cannot undo one already there.
	media::manifest_document with_duplicate_alumni_identity()
	{
		media::manifest_document document;

		alumni_entry jane_a;
		jane_a.name      = "Jane Doe";
		jane_a.grad_year = 2019;
		jane_a.team_role = "Driver";
		jane_a.note      = "Jane A's note";
		jane_a.published = true;
		document.alumni.push_back(jane_a);

		alumni_entry jane_b;
		jane_b.name      = "Jane Doe";
		jane_b.grad_year = 2019;
		jane_b.team_role = "Driver";
		jane_b.note      = "Jane B's note";
		jane_b.published = true;
		document.alumni.push_back(jane_b);

		alumni_entry bob;
		bob.name      = "Bob Other";
		bob.grad_year = 2020;
		bob.team_role = "Programmer";
		bob.note      = "Bob's note";
		bob.published = true;
		document.alumni.push_back(bob);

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

	// Restores backups_dir to owner_all in its destructor, regardless of how
	// the enclosing test case exits. A REQUIRE between stripping permissions
	// and manually restoring them throws to unwind the stack immediately —
	// skipping a hand-written restore at the bottom of the test — and leaves
	// backups_dir unreadable for every test afterward, including the
	// fixture's own remove_all() teardown. The error_code overload used here
	// cannot itself throw, so this is safe to run during an unwind that is
	// already in progress.
	struct permission_restorer
	{
		std::filesystem::path dir;

		~permission_restorer()
		{
			std::error_code ec;
			std::filesystem::permissions(dir, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace,
			                             ec);
		}
	};

	// Overrides manifest_writer's protected test-only seam (see its
	// declaration in manifest_writer.hpp) to delete a file at the exact
	// point save() calls it: after the manifest is durably on disk, before
	// the rescan that re-validates it. Lets a test force
	// save_result::rescan_incomplete DETERMINISTICALLY — the same outcome a
	// concurrent hand-edit or cleanup touching media/img/ in that exact
	// window would produce — without racing a real thread against this
	// synchronous, single-threaded call. Same shape as
	// tests/test_manifest_writer.cpp's writer_with_delete_hook; duplicated
	// rather than shared, since the two test binaries do not share a
	// header for test-only fixtures and this is the only place either
	// needs it.
	struct probe_writer: media::manifest_writer
	{
		std::filesystem::path to_delete_before_rescan;

		using media::manifest_writer::manifest_writer;

		void after_write_before_rescan() override
		{
			if(!to_delete_before_rescan.empty())
			{
				std::error_code ec;
				std::filesystem::remove(to_delete_before_rescan, ec);
			}
		}
	};

	// A hand-built render_context pointing at `writer` instead of
	// fixture.manifest, otherwise identical to editor_fixture::context().
	// Needed because editor_fixture's own `manifest` member has the
	// concrete type media::manifest_writer, constructed by value — there is
	// no way to swap in a probe_writer through it, so this reuses every
	// OTHER piece of the fixture and substitutes only the writer and the
	// one field derived from it.
	render_context context_with_writer(editor_fixture& fixture, media::manifest_writer& writer)
	{
		return render_context{.content                = fixture.content,
		                      .media                  = fixture.media,
		                      .contact_store          = fixture.contact_store,
		                      .contact_limiter        = fixture.contact_limiter,
		                      .users                  = fixture.users,
		                      .session                = fixture.session,
		                      .revisions              = fixture.revisions,
		                      .tray                   = fixture.tray,
		                      .drafts                 = fixture.drafts,
		                      .login_ip_limiter       = fixture.login_ip_limiter,
		                      .login_username_limiter = fixture.login_username_limiter,
		                      .source_ip              = "127.0.0.1",
		                      .on_signed_in           = [](const std::string&) {},
		                      .on_signed_out          = [] {},
		                      .manifest               = writer,
		                      .media_dir              = fixture.media_root,
		                      .tasks_store            = fixture.tasks_store,
		                      .mail                   = fixture.mail_service,
		                      .site_url               = "https://northtownrobotics.com",
		                      .email_limiter          = fixture.email_limiter,
		                      .reset_limiter          = fixture.reset_limiter,
		                      .refresh_notifications  = [] {},
		                      .formats                = fixture.formats};
	}
} // namespace

TEST_CASE("the people editor lists staff and alumni", "[people_editor]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-list"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("A Coach") != std::string::npos);
	CHECK(html.find("A Graduate") != std::string::npos);
}

namespace
{
	// What the browser does when a switch is pressed: the new state, then the
	// change.
	void flip(Wt::WWidget& root, const std::string& id, bool on)
	{
		auto* const sw = find_by_id<ui::form_switch>(root, id);
		REQUIRE(sw != nullptr);
		sw->setChecked(on);
		sw->changed().emit();
	}
} // namespace

TEST_CASE("unpublishing hides someone without deleting them", "[people_editor]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-unpublish"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	flip(*widget, "staff-on-site-0", false);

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
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-delete"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);
	REQUIRE(fixture.media.load_staff(false).size() == 1);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	confirm_delete(*widget, "staff-delete-0");

	// The full takedown sequence: rewrite the manifest without the entry, then
	// re-scan, which prunes their database rows. No restart.
	CHECK(fixture.manifest.load().document.staff.empty());
	CHECK(fixture.media.load_staff(false).empty());
}

TEST_CASE("deleting a person purges every manifest backup", "[people_editor]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-purge"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	// A second save, so there is a backup naming nobody in particular as well
	// as one naming the person about to be removed.
	auto second           = with_one_of_each();
	second.alumni[0].note = "A different note";
	REQUIRE(fixture.seed_manifest(second).ok);
	REQUIRE(count_files(fixture.manifest.backups_dir()) >= 1);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	confirm_delete(*widget, "staff-delete-0");

	// ALL of them. A backup is a copy of the manifest, and a manifest that
	// still names someone who asked to be removed is a retained record of
	// exactly what they asked to have removed. A selective scrub is one missed
	// field away from an incomplete takedown with nothing to make the failure
	// visible.
	CHECK(count_files(fixture.manifest.backups_dir()) == 0);
}

TEST_CASE("the delete control says what it will destroy before it is pressed", "[people_editor]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-warning"};
	fixture.sign_in_as(auth::role::admin);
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
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-no-history"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	flip(*widget, "staff-on-site-0", false);
	open_card(*widget, "alumni-card-0");
	confirm_delete(*widget, "alumni-delete-0");

	// Tier-2 gets NO revision history. A revision retains what a row used to
	// say, which for tier-2 means retaining a student's name or an alumni entry
	// after they have asked to be removed — quietly breaking the guarantee
	// README.md makes in as many words. The timestamped manifest backups are
	// the rollback mechanism, and a takedown purges those.
	CHECK(fixture.revisions.recent(50).empty());
}

TEST_CASE("editing a staff member saves the whole document, not just the people slice", "[people_editor]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-whole-doc-edit"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/team.jpg");
	REQUIRE(fixture.seed_manifest(with_one_of_everything()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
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
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-whole-doc-delete"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/team.jpg");
	REQUIRE(fixture.seed_manifest(with_one_of_everything()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	confirm_delete(*widget, "staff-delete-0");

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

	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-purge-incomplete"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);
	// A second save so backups_dir actually gets created (the first save has
	// no prior on-disk manifest to back up) and owner_all-permissioned by
	// manifest_writer itself.
	auto second           = with_one_of_each();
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
	CHECK_FALSE(perm_error);
	// From here on, ANY assertion failure — CHECK or REQUIRE — must not
	// leave backups_dir unreadable. This guard's destructor runs the
	// restore unconditionally, including when a REQUIRE below throws to
	// unwind the stack.
	const permission_restorer restore_guard{backups_dir};

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	confirm_delete(*widget, "staff-delete-0");

	CHECK_FALSE(fixture.manifest.backups_dir_is_empty());
	const auto summary = text_of(*widget, "people-editor-summary");
	CHECK(summary.find("backups may remain") != std::string::npos);
	CHECK(summary.find(backups_dir.string()) != std::string::npos);
}

// The four tests below pin the CRITICAL finding: people_editor's write paths
// used to capture only an index at render time and re-resolve it against a
// freshly reloaded document, with no check that the row still at that index
// was the row a coach actually clicked. All four fail against the pre-fix
// code and pass against staff_matches()/alumni_matches() in
// src/admin/people_editor.cpp.

TEST_CASE("a concurrent removal invalidates a stale row's identity, refusing a delete rather than misdirecting it",
          "[people_editor]")
{
	// Reproduces the finding's first scenario directly: staff [Alice, Bob,
	// Carol]; another session deletes Alice while this screen still shows
	// all three rows at their original indices, so "Staff row 2" here is
	// still index 1, captured with Bob's identity when it was built. In the
	// freshly reloaded (2-person) document, index 1 is now Carol, not Bob.
	// Before the fix, an index-only delete removed whichever row is at
	// index 1 NOW — Carol — while Bob, who the coach actually clicked
	// delete next to, silently survived. The fix must refuse instead.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-identity-delete-refused"};
	fixture.sign_in_as(auth::role::admin);
	const auto seeded = with_three_staff();
	REQUIRE(fixture.seed_manifest(seeded).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	// Alice — "the first" — removed out of band: the intended target of
	// THIS write is gone, while this screen's rendered rows still reflect
	// the three-person document it loaded.
	auto without_alice = seeded;
	without_alice.staff.erase(without_alice.staff.begin());
	REQUIRE(fixture.seed_manifest(without_alice).ok);

	// "Staff row 2" as this screen still shows it.
	open_card(*widget, "staff-card-1");
	confirm_delete(*widget, "staff-delete-1");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.staff.size() == 2);
	// Bob and Carol both survive: neither the person the coach actually
	// clicked (Bob, correctly refused rather than silently deleted from the
	// wrong slot) nor the person the pre-fix bug actually deleted (Carol).
	CHECK(reloaded.document.staff[0].name == "Bob Mentor");
	CHECK(reloaded.document.staff[1].name == "Carol Mentor");

	const auto summary = text_of(*widget, "people-editor-summary");
	CHECK(summary.find("no longer listed") != std::string::npos);
}

TEST_CASE("a concurrent removal that makes the target index out of range is refused, not treated as already done, "
          "and the backups directory is left alone",
          "[people_editor]")
{
	// Reproduces the finding's second scenario: after Alice is removed out
	// of band, "Staff row 3" (Carol, index 2) is out of range against the
	// freshly reloaded 2-person document. Before the fix, an out-of-range
	// index was treated as "the delete is simply already done" — the
	// mutate lambda returned true on a no-op, save() reported ok=true
	// (document unchanged, bytes match), and delete_staff() then purged
	// EVERY manifest backup unconditionally, even though Carol was never
	// touched and is still on the site. The fix must refuse, and a refusal
	// must never purge.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-identity-delete-out-of-range"};
	fixture.sign_in_as(auth::role::admin);
	const auto seeded = with_three_staff();
	REQUIRE(fixture.seed_manifest(seeded).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	auto without_alice = seeded;
	without_alice.staff.erase(without_alice.staff.begin());
	// This second save is what leaves a real backup behind — the first
	// save above had no prior on-disk manifest to back up.
	REQUIRE(fixture.seed_manifest(without_alice).ok);
	REQUIRE(count_files(fixture.manifest.backups_dir()) >= 1);

	// "Staff row 3" as this screen still shows it: index 2, out of range
	// against the freshly reloaded 2-person document.
	open_card(*widget, "staff-card-2");
	confirm_delete(*widget, "staff-delete-2");

	const auto reloaded = fixture.manifest.load();
	// Nobody removed by this click: Bob and Carol, the two people the
	// out-of-band edit left behind, are both still there.
	REQUIRE(reloaded.document.staff.size() == 2);
	CHECK(reloaded.document.staff[0].name == "Bob Mentor");
	CHECK(reloaded.document.staff[1].name == "Carol Mentor");

	// The point of the fix: a refused delete must never purge.
	CHECK(count_files(fixture.manifest.backups_dir()) >= 1);
}

TEST_CASE("a concurrent removal refuses an alumni save rather than overwriting a different graduate",
          "[people_editor]")
{
	// Reproduces the finding's alumni scenario: alumni has no uniqueness
	// rule at all, so before the fix a stale index-only save silently
	// replaced whatever alumni row now occupies that index — name, grad
	// year, team role, note and asset key all overwritten, with no error
	// and a "Saved." confirmation. Tier-2 has no revision history, so
	// nothing would have recovered it.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-identity-alumni-save-refused"};
	fixture.sign_in_as(auth::role::admin);
	const auto seeded = with_three_alumni();
	REQUIRE(fixture.seed_manifest(seeded).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	// Another session removes the first graduate while this screen still
	// shows all three rows at their original indices.
	auto without_first = seeded;
	without_first.alumni.erase(without_first.alumni.begin());
	REQUIRE(fixture.seed_manifest(without_first).ok);

	// "Alumni row 2" as this screen still shows it: index 1, captured with
	// Grad Two's identity when it was built. In the freshly reloaded
	// (2-entry) document, index 1 now belongs to Grad Three.
	open_card(*widget, "alumni-card-1");
	type_into(*widget, "alumni-note-1", "A note meant for Grad Two");
	click(*widget, "alumni-save-1");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.alumni.size() == 2);
	// Grad Three's own record is untouched — not silently overwritten with
	// a note meant for someone else.
	CHECK(reloaded.document.alumni[1].name == "Grad Three");
	CHECK(reloaded.document.alumni[1].note == "Original note for Grad Three");

	const auto summary = text_of(*widget, "people-editor-summary");
	CHECK(summary.find("no longer listed") != std::string::npos);
}

TEST_CASE("a save whose identity still matches the freshly reloaded row still succeeds", "[people_editor]")
{
	// The identity guard must not simply refuse everything: an ordinary,
	// uncontested save — the overwhelming majority of clicks this screen
	// ever sees — has to keep working exactly as before.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-identity-save-still-works"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-1");
	type_into(*widget, "staff-role-1", "Assistant coach");
	click(*widget, "staff-save-1");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.staff.size() == 3);
	CHECK(reloaded.document.staff[1].name == "Bob Mentor");
	CHECK(reloaded.document.staff[1].role == "Assistant coach");

	const auto summary = text_of(*widget, "person-summary");
	CHECK(summary.empty());
}

// The three tests below pin the second CRITICAL finding from the re-review:
// staff_matches()/alumni_matches() checking identity ONLY at the captured
// index — the first wave's fix — is not enough, because validate_manifest
// has no duplicate rule for alumni. Two alumni sharing (name, grad_year)
// save and scan cleanly, and a check that only asks "does the row AT THIS
// INDEX carry this identity" cannot tell the two apart: after a concurrent
// edit removes one of them, the survivor slides into the vacated index and
// matches the captured identity by coincidence, not because it is the same
// row. All three fail against a version of staff_matches()/alumni_matches()
// that checks only `fresh` (the reloaded document) and not also `rendered`
// (m_document, this screen's own snapshot) for uniqueness.

TEST_CASE("a duplicate alumni identity is refused rather than misdirecting a delete onto the wrong graduate",
          "[people_editor]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-duplicate-identity-delete"};
	fixture.sign_in_as(auth::role::admin);
	const auto seeded = with_duplicate_alumni_identity();
	REQUIRE(fixture.seed_manifest(seeded).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	// Jane A — "the first" of the two duplicates — removed out of band.
	// This second save is also what leaves a real backup behind: the first
	// seed above had no prior on-disk manifest to back up.
	auto without_jane_a = seeded;
	without_jane_a.alumni.erase(without_jane_a.alumni.begin());
	REQUIRE(fixture.seed_manifest(without_jane_a).ok);
	const auto backups_before = count_files(fixture.manifest.backups_dir());
	REQUIRE(backups_before >= 1);

	// "Alumni row 1" as this screen still shows it: index 0, captured with
	// Jane A's identity — which is ALSO Jane B's identity. In the freshly
	// reloaded (2-entry) document, index 0 now belongs to Jane B.
	open_card(*widget, "alumni-card-0");
	confirm_delete(*widget, "alumni-delete-0");

	const auto reloaded = fixture.manifest.load();
	// Nobody removed: Jane B and Bob, the two people the out-of-band edit
	// left behind, are both still there — Jane B specifically, not
	// silently deleted in Jane A's place.
	REQUIRE(reloaded.document.alumni.size() == 2);
	CHECK(reloaded.document.alumni[0].name == "Jane Doe");
	CHECK(reloaded.document.alumni[0].note == "Jane B's note");
	CHECK(reloaded.document.alumni[1].name == "Bob Other");

	// The point of the fix: a refused delete must never purge.
	CHECK(count_files(fixture.manifest.backups_dir()) == backups_before);

	// The AMBIGUOUS-identity message, not the generic "someone else changed
	// the manifest" one: this screen's own m_document had two Janes the
	// moment it was built, before the out-of-band removal above ever
	// happened, so the refusal reason is the collision itself, not a
	// concurrent edit — and the message must say so rather than blame an
	// editor who was not actually involved.
	const auto summary = text_of(*widget, "people-editor-summary");
	CHECK(summary.find("cannot tell them apart") != std::string::npos);
	CHECK(summary.find("someone else changed") == std::string::npos);
}

TEST_CASE("a duplicate alumni identity is refused rather than overwriting the wrong graduate's note on save",
          "[people_editor]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-duplicate-identity-save"};
	fixture.sign_in_as(auth::role::admin);
	const auto seeded = with_duplicate_alumni_identity();
	REQUIRE(fixture.seed_manifest(seeded).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	auto without_jane_a = seeded;
	without_jane_a.alumni.erase(without_jane_a.alumni.begin());
	REQUIRE(fixture.seed_manifest(without_jane_a).ok);

	// "Alumni row 1" as this screen still shows it: index 0, captured with
	// Jane A's (== Jane B's) identity. In the freshly reloaded document,
	// index 0 now belongs to Jane B.
	open_card(*widget, "alumni-card-0");
	type_into(*widget, "alumni-note-0", "A note meant for Jane A");
	click(*widget, "alumni-save-0");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.alumni.size() == 2);
	// Jane B's own record is untouched — not silently overwritten with a
	// note meant for a different person who happens to share her name and
	// graduation year.
	CHECK(reloaded.document.alumni[0].name == "Jane Doe");
	CHECK(reloaded.document.alumni[0].note == "Jane B's note");

	const auto summary = text_of(*widget, "people-editor-summary");
	CHECK(summary.find("cannot tell them apart") != std::string::npos);
	CHECK(summary.find("someone else changed") == std::string::npos);
}

TEST_CASE("the ambiguous-identity message names the real cause and remedy, not a concurrent edit that never "
          "happened",
          "[people_editor]")
{
	// I2 from the second re-review, reproduced with NO concurrency at all —
	// the two tests above still involve an out-of-band edit, which is
	// enough to make the reason for refusal ambiguous on its own (was it
	// the collision, or the edit?). This one seeds the duplicate, touches
	// nothing else, and deletes straight away: the only possible cause is
	// the collision itself, so the message had better say that and not
	// blame an editor who was never there.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-duplicate-identity-no-concurrency"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_duplicate_alumni_identity()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "alumni-card-0");
	confirm_delete(*widget, "alumni-delete-0");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.alumni.size() == 3);

	const auto summary = text_of(*widget, "people-editor-summary");
	// Names the real cause...
	CHECK(summary.find("share this name and graduation year") != std::string::npos);
	// ...and the actual remedy, which is a hand edit, not a reload.
	CHECK(summary.find("media/manifest.json") != std::string::npos);
	// ...and does NOT claim a concurrent edit that did not happen.
	CHECK(summary.find("someone else changed") == std::string::npos);
}

TEST_CASE("an unambiguous identity still succeeds even while a duplicate exists elsewhere in the document",
          "[people_editor]")
{
	// The uniqueness guard must not simply refuse the whole screen because
	// SOME row somewhere is ambiguous: Bob's identity is unique even
	// alongside the two Janes, and deleting him has to keep working — no
	// concurrent edit at all here, just the duplicate the document already
	// contains.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-duplicate-identity-unambiguous-still-works"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_duplicate_alumni_identity()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "alumni-card-2");
	confirm_delete(*widget, "alumni-delete-2");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.alumni.size() == 2);
	// Both Janes — the ambiguous pair this click never touched — survive
	// untouched.
	CHECK(reloaded.document.alumni[0].name == "Jane Doe");
	CHECK(reloaded.document.alumni[0].note == "Jane A's note");
	CHECK(reloaded.document.alumni[1].name == "Jane Doe");
	CHECK(reloaded.document.alumni[1].note == "Jane B's note");

	// A real success, not a refusal: the summary stays empty and the live
	// region announces the takedown.
	const auto summary = text_of(*widget, "people-editor-summary");
	CHECK(summary.empty());
	const auto live = test_support::toast_said();
	CHECK(live.find("Removed") != std::string::npos);
}

TEST_CASE("a rename whose own rescan comes back incomplete does not silently report success", "[people_editor]")
{
	// I1 from the second re-review: apply() unconditionally announced
	// confirm() ("Saved.") even when result.rescan_incomplete came back
	// set. media_editor's equivalent path already had this caveat;
	// people_editor did not. The gap matters specifically for a RENAME
	// (unlike publish/unpublish, which changes no identity): scan()'s own
	// reconciliation upserts the new row unconditionally but only PRUNES
	// the old one on a clean rescan, so an incomplete rescan here can leave
	// the old name live on the site right alongside the new one while this
	// screen announces a plain, uncaveated "Saved."
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-rescan-incomplete-save"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/team.jpg");
	REQUIRE(fixture.seed_manifest(with_one_of_everything()).ok);
	REQUIRE(fixture.media.load_staff(false).size() == 1);

	// Forces the rescan this very save triggers to disagree with the
	// checks the same save already ran: the asset's file exists at every
	// check save() makes before writing, and vanishes only in the hook, at
	// the exact point between the write and the rescan.
	probe_writer writer{fixture.media, fixture.media_root};
	writer.to_delete_before_rescan = fixture.media_root / "img" / "team.jpg";

	auto ctx    = context_with_writer(fixture, writer);
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	type_into(*widget, "staff-name-0", "Renamed Person");
	click(*widget, "staff-save-0");

	// The manifest write itself is real and correct.
	const auto reloaded = writer.load();
	REQUIRE(reloaded.document.staff.size() == 1);
	CHECK(reloaded.document.staff[0].name == "Renamed Person");

	// The artifact the caveat exists to warn about: the derived database —
	// what the live site actually reads — still has BOTH names, because
	// the upsert of "Renamed Person" ran unconditionally but the prune of
	// "A Coach" needed the rescan that just failed to confirm.
	CHECK(fixture.media.load_staff(false).size() == 2);

	// The point of the fix: not a bare "Saved." — the coach is told the
	// site's own copy may not reflect this yet.
	const auto summary = text_of(*widget, "person-summary");
	CHECK(summary.find("may not appear") != std::string::npos);
	const auto live = test_support::toast_said();
	CHECK(live.empty());
}

TEST_CASE("a delete whose own rescan comes back incomplete does not purge backups", "[people_editor]")
{
	// I3 from the second re-review: the branch in delete_staff that decides
	// whether every manifest backup survives an incomplete takedown had no
	// test at all — deleting the whole `if(outcome.rescan_incomplete)`
	// block left every other test green. Forces the condition
	// deterministically via probe_writer rather than racing a thread, and
	// asserts the two things that branch exists to guarantee: purge_backups()
	// does not run, and the coach is told the takedown is not complete
	// rather than that it succeeded.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-rescan-incomplete-delete"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/team.jpg");
	const auto seeded = with_one_of_everything();
	REQUIRE(fixture.seed_manifest(seeded).ok);

	// A second save so backups_dir actually holds something to protect —
	// the first save above had no prior on-disk manifest to back up.
	auto second           = seeded;
	second.staff[0].email = "changed@example.edu";
	REQUIRE(fixture.seed_manifest(second).ok);
	const auto backups_before = count_files(fixture.manifest.backups_dir());
	REQUIRE(backups_before >= 1);

	probe_writer writer{fixture.media, fixture.media_root};
	writer.to_delete_before_rescan = fixture.media_root / "img" / "team.jpg";

	auto ctx    = context_with_writer(fixture, writer);
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	confirm_delete(*widget, "staff-delete-0");

	// The write is real: the person is gone from the manifest text on disk.
	const auto reloaded = writer.load();
	CHECK(reloaded.document.staff.empty());

	// The point of the branch under test: an incomplete rescan must never
	// purge — "gone from the site" is not yet true, so destroying the
	// rollback now would be exactly the premature purge this branch exists
	// to prevent. One MORE backup than before is expected and correct: this
	// click's own successful write backs up the pre-delete manifest, same
	// as any other save. What must NOT happen is purge_backups() running
	// afterward and taking the count back down — to 0, or even back to
	// backups_before — which is exactly what the deleted `if` block would
	// have let through.
	CHECK(count_files(writer.backups_dir()) == backups_before + 1);

	const auto summary = text_of(*widget, "people-editor-summary");
	CHECK(summary.find("takedown is not complete yet") != std::string::npos);
}

// ── Mid-session revocation ────────────────────────────────────────────────────

TEST_CASE("a demotion between the render and the press removes nobody", "[people_editor]")
{
	// This is the LEAST recoverable delete on the site, which is why it needs
	// the check most. The takedown erases the person from the manifest and
	// then calls purge_backups(), which discards the whole backup directory —
	// not only the copies naming them. There is no revision, no soft delete
	// and no undo, and the data is minors' and staff PII.
	//
	// Staff and alumni in one case: they are separate handlers, and a guard
	// added to one and forgotten on the other is the likeliest way this ships
	// half-done.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-revocation"};
	const auto     editor_id = fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	// The popup was opened while the account was still an admin; only the
	// ROW changes after: this tab's session struct still says admin.
	open_card(*widget, "staff-card-0");
	fixture.demote(editor_id, auth::role::student);

	confirm_delete(*widget, "staff-delete-0");
	CHECK(fixture.manifest.load().document.staff.size() == 1);
	CHECK(text_of(*widget, "people-editor-summary").find("access changed") != std::string::npos);

	// The refusal closed the popup and rebuilt the screen, and a card no
	// longer opens one: both delete controls are gone with it.
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "person-dialog")->is_open());
	open_card(*widget, "staff-card-0");
	CHECK(find_by_id<Wt::WPushButton>(*widget, "staff-delete-0") == nullptr);
	open_card(*widget, "alumni-card-0");
	CHECK(find_by_id<Wt::WPushButton>(*widget, "alumni-delete-0") == nullptr);

	// The alumni handler, against a render made while the session still said
	// admin — a second tab, opened before the demotion is noticed.
	fixture.session.user_role    = auth::role::admin;
	fixture.session.capabilities = auth::capabilities_for(auth::role::admin);
	auto ctx2                    = fixture.context();
	auto widget2                 = admin::make_people_editor(ctx2);
	REQUIRE(widget2 != nullptr);
	fixture.demote(editor_id, auth::role::admin);
	open_card(*widget2, "alumni-card-0");
	fixture.demote(editor_id, auth::role::student);
	confirm_delete(*widget2, "alumni-delete-0");
	CHECK(fixture.manifest.load().document.alumni.size() == 1);
	CHECK(text_of(*widget2, "people-editor-summary").find("access changed") != std::string::npos);

	// And no purge: the backup directory is the rollback for everything else
	// on this manifest, and a refused takedown must not have spent it.
	CHECK(fixture.signed_out == false);
}

TEST_CASE("a demotion takes the people delete controls off the next render", "[people_editor]")
{
	// Publish/Unpublish is deliberately NOT gated alongside them: it is
	// reversible from this same screen, where a takedown is not.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-revocation-render"};
	const auto     editor_id = fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	{
		auto ctx    = fixture.context();
		auto widget = admin::make_people_editor(ctx);
		open_card(*widget, "staff-card-0");
		REQUIRE(find_by_id<Wt::WPushButton>(*widget, "staff-delete-0") != nullptr);
		open_card(*widget, "alumni-card-0");
		REQUIRE(find_by_id<Wt::WPushButton>(*widget, "alumni-delete-0") != nullptr);
	}

	fixture.demote(editor_id, auth::role::student);
	// What handle_path does at the top of every internal path change.
	REQUIRE(fixture.users.refresh_session(fixture.session) == auth::refresh_result::refreshed);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	CHECK(find_by_id<Wt::WPushButton>(*widget, "staff-delete-0") == nullptr);
	open_card(*widget, "alumni-card-0");
	CHECK(find_by_id<Wt::WPushButton>(*widget, "alumni-delete-0") == nullptr);
	// Opening a person is itself a press that re-checks administer_site, so
	// a demoted account opens nobody: Unpublish is not reachable either.
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "person-dialog")->is_open());
	CHECK(find_by_id<ui::form_switch>(*widget, "staff-on-site-0") == nullptr);
}

TEST_CASE("an account removed between the render and the press is signed out of the people screen",
          "[people_editor]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-removed"};
	const auto     editor_id = fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	fixture.remove_account(editor_id);

	confirm_delete(*widget, "staff-delete-0");

	CHECK(fixture.manifest.load().document.staff.size() == 1);
	CHECK(fixture.signed_out);
	CHECK_FALSE(fixture.session.logged_in);
}

// ── Removing a person can remove their photo (sub-project 12, task 2) ──────

namespace
{
	// A coach and an alumnus, each with a photo nothing else uses, and the
	// photo files on disk.
	media::manifest_document with_photos(editor_fixture& fixture)
	{
		auto document                = with_one_of_each();
		document.staff[0].asset_key  = "coach.photo";
		document.alumni[0].asset_key = "grad.photo";

		fixture.write_media_file("img/coach.jpg");
		fixture.write_media_file("img/grad.jpg");
		asset_entry coach_photo;
		coach_photo.key  = "coach.photo";
		coach_photo.path = "img/coach.jpg";
		document.assets.push_back(coach_photo);
		asset_entry grad_photo;
		grad_photo.key  = "grad.photo";
		grad_photo.path = "img/grad.jpg";
		document.assets.push_back(grad_photo);
		return document;
	}

	bool has_asset(const media::manifest_document& document, const std::string& key)
	{
		return std::ranges::any_of(document.assets, [&key](const asset_entry& a) { return a.key == key; });
	}

	// The file an image-list entry names, "" for none.
	std::string asset_path(const media::manifest_document& document, const std::string& key)
	{
		const auto found = std::ranges::find(document.assets, key, &asset_entry::key);
		return found == document.assets.end() ? std::string{} : found->path;
	}

	// Every byte of every file under backups/, so a test can say none of them
	// still holds a name or a key.
	std::string all_backup_text(const std::filesystem::path& directory)
	{
		std::string all;
		if(!std::filesystem::exists(directory))
		{
			return all;
		}
		for(const auto& entry: std::filesystem::recursive_directory_iterator{directory})
		{
			if(entry.is_regular_file())
			{
				std::ifstream in{entry.path(), std::ios::binary};
				all.append(std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{});
			}
		}
		return all;
	}

	struct photo_row
	{
		std::string prefix;   // "staff" or "alumni"
		std::string name;     // the person's name
		std::string key;      // their photo's key
		std::string filename; // under img/
	};

	// The person page a row's person is edited on without JavaScript.
	admin::people_view person_view_of(const photo_row& row)
	{
		return row.prefix == "staff" ? admin::people_view::staff_person : admin::people_view::alumni_person;
	}

	const photo_row staff_row{"staff", "A Coach", "coach.photo", "coach.jpg"};
	const photo_row alumni_row{"alumni", "A Graduate", "grad.photo", "grad.jpg"};

	bool person_listed(const media::manifest_document& document, const photo_row& row)
	{
		if(row.prefix == "staff")
		{
			return std::ranges::any_of(document.staff, [&row](const staff_entry& p) { return p.name == row.name; });
		}
		return std::ranges::any_of(document.alumni, [&row](const alumni_entry& p) { return p.name == row.name; });
	}

	// What the screen keeps in place beside a confirmation's toast (the
	// status_region note): the popup's when it is showing words, else the
	// screen's. Empty when neither holds any.
	std::string kept_note(Wt::WWidget& root)
	{
		for(const auto* const id: {"person-summary-note", "people-editor-summary-note"})
		{
			if(auto* const note = find_by_id<Wt::WText>(root, id); note != nullptr && !note->text().empty())
			{
				return note->text().toUTF8();
			}
		}
		return {};
	}
} // namespace

TEST_CASE("a takedown that deletes the photo removes every place's words written for it",
          "[people_editor][person_photo]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-places"};
	fixture.sign_in_as(auth::role::admin);
	auto document = with_photos(fixture);
	// A stale place naming the coach's photo (a section that shows another
	// image now): its words name the person, so they leave with the photo.
	document.places.push_back(
	  {.key       = {media::place_kind::section, 91},
	   .image_key = "coach.photo",
	   .words     = {.alt_text = "Coach Jane Smith with the team", .credit = {}, .decorative = false}});
	document.places.push_back({.key       = {media::place_kind::section, 92},
	                           .image_key = "grad.photo",
	                           .words     = {.alt_text = "Graduation day", .credit = {}, .decorative = false}});
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	confirm_delete(*widget, "staff-delete-0");

	const auto loaded = fixture.manifest.load();
	CHECK_FALSE(has_asset(loaded.document, "coach.photo"));
	REQUIRE(loaded.document.places.size() == 1);
	CHECK(loaded.document.places[0].image_key == "grad.photo");
	CHECK(loaded.on_disk_text.find("Coach Jane Smith") == std::string::npos);
	CHECK(all_backup_text(fixture.media_root / "backups").find("Coach Jane Smith") == std::string::npos);
	CHECK_FALSE(fixture.media.find_place({media::place_kind::section, 91}).has_value());
}

TEST_CASE("a shared photo shows the used elsewhere sentence and no checkbox", "[people_editor][person_photo]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-shared"};
	fixture.sign_in_as(auth::role::admin);
	auto document = with_photos(fixture);
	// The coach's photo is also a robot's hero; the graduate's is also a
	// second person row's photo (Review Focus 1: two person rows).
	alumni_entry second;
	second.name           = "Another Graduate";
	second.grad_year      = 2021;
	second.asset_key      = "grad.photo";
	second.words.alt_text = "Another person's photo";
	document.alumni.push_back(second);
	REQUIRE(fixture.seed_manifest(document).ok);
	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Tim";
	robot.slug           = "tim";
	robot.hero_asset_key = "coach.photo";
	fixture.content.add_robot(robot);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	for(const auto& row: {staff_row, alumni_row})
	{
		INFO(row.prefix);
		open_card(*widget, row.prefix + "-card-0");
		CHECK(text_of(*widget, row.prefix + "-photo-kept-0") ==
		      "Their photo is also used elsewhere, so it will be kept.");
	}
	open_card(*widget, "alumni-card-1");
	CHECK(text_of(*widget, "alumni-photo-kept-1") == "Their photo is also used elsewhere, so it will be kept.");

	// Removing one of the two graduates keeps the photo they share.
	open_card(*widget, "alumni-card-0");
	confirm_delete(*widget, "alumni-delete-0");
	const auto reloaded = fixture.manifest.load().document;
	CHECK_FALSE(person_listed(reloaded, alumni_row));
	CHECK(has_asset(reloaded, "grad.photo"));
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "grad.jpg"));
}

TEST_CASE("a row with no photo shows nothing extra", "[people_editor][person_photo]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-none"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	for(const std::string prefix: {"staff", "alumni"})
	{
		open_card(*widget, prefix + "-card-0");
		CHECK(find_by_id<Wt::WWidget>(*widget, prefix + "-delete-photo-0") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*widget, prefix + "-photo-kept-0") == nullptr);
	}
	CHECK(html.find("Also delete their photo") == std::string::npos);
	CHECK(html.find("used elsewhere") == std::string::npos);
}

TEST_CASE(
  "Delete with the box ticked removes the person and their photo in one save, then the file, then the backups",
  "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-takedown"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);
			// A second save, so a backup names the person and the photo key.
			auto again           = with_photos(fixture);
			again.alumni[0].note = "A different note";
			REQUIRE(fixture.seed_manifest(again).ok);
			REQUIRE(all_backup_text(fixture.manifest.backups_dir()).find(row.key) != std::string::npos);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);

			open_card(*widget, row.prefix + "-card-0");
			confirm_delete(*widget, row.prefix + "-delete-0");

			const auto reloaded = fixture.manifest.load().document;
			CHECK_FALSE(person_listed(reloaded, row));
			CHECK_FALSE(has_asset(reloaded, row.key));
			CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			const auto backups = all_backup_text(fixture.manifest.backups_dir());
			CHECK(backups.find(row.name) == std::string::npos);
			CHECK(backups.find(row.key) == std::string::npos);
			// The other person's photo is untouched.
			const auto& other = row.prefix == "staff" ? alumni_row : staff_row;
			CHECK(has_asset(reloaded, other.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / other.filename));

			CHECK(text_of(*widget, "people-editor-summary").empty());
			CHECK(test_support::toast_said() == "Removed " + row.name + " and their photo.");
		}
	}
}

TEST_CASE("Delete with the box unticked keeps the photo, now unused", "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-untick"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);

			open_card(*widget, row.prefix + "-card-0");
			click(*widget, row.prefix + "-delete-0");
			auto* const box = find_by_id<Wt::WCheckBox>(*widget, "person-delete-photo");
			REQUIRE(box != nullptr);
			box->setChecked(false);
			click(*widget, row.prefix + "-delete-confirm-0-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK_FALSE(person_listed(reloaded, row));
			CHECK(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			const auto unused =
			  admin::find_unused_images(admin::collect_image_references(fixture.content, reloaded), reloaded);
			CHECK(std::ranges::any_of(unused, [&row](const asset_entry& a) { return a.key == row.key; }));
			CHECK(test_support::toast_said() == "Removed. Their details are gone from the site and from every backup.");
		}
	}
}

TEST_CASE("a use that appears after the screen was built keeps the photo", "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-late-use"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			click(*widget, row.prefix + "-delete-0");
			auto* const box = find_by_id<Wt::WCheckBox>(*widget, "person-delete-photo");
			REQUIRE(box != nullptr);
			REQUIRE(box->isChecked());

			// Another tab sets a robot's hero to the photo after the question
			// offered to delete it.
			robot_entry robot;
			robot.year           = 2025;
			robot.name           = "Tim";
			robot.slug           = "tim";
			robot.hero_asset_key = row.key;
			fixture.content.add_robot(robot);

			click(*widget, row.prefix + "-delete-confirm-0-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK_FALSE(person_listed(reloaded, row));
			CHECK(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			// The removal is a toast; the photo left on the site stays said.
			CHECK(test_support::toast_said() == "Removed " + row.name + ".");
			CHECK(kept_note(*widget) == "Their photo is now also used elsewhere, so it was kept.");
		}
	}
}

TEST_CASE("a failed photo file delete reports the incomplete takedown", "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-file-fails"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);

			// img/ read-only: the file can be read and stat'ed (so the save
			// validates) but not unlinked.
			const auto img = fixture.media_root / "img";
			std::filesystem::permissions(img, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec,
			                             std::filesystem::perm_options::replace);
			permission_restorer restore{img};

			open_card(*widget, row.prefix + "-card-0");
			confirm_delete(*widget, row.prefix + "-delete-0");

			const auto reloaded = fixture.manifest.load().document;
			CHECK_FALSE(person_listed(reloaded, row));
			CHECK_FALSE(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(img / row.filename));
			// The backups are purged all the same: they hold the person.
			CHECK(count_files(fixture.manifest.backups_dir()) == 0);
			CHECK(text_of(*widget, "people-editor-summary") ==
			      "Removed " + row.name +
			        ", but their photo's file could not be deleted. It is listed on the dashboard under image files "
			        "not in the image list; delete it there to finish the takedown.");
			CHECK(test_support::toast_said().empty());
		}
	}
}

TEST_CASE("a photo whose file another image also names is kept, and the takedown says it is not finished",
          "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-shared-file"};
			fixture.sign_in_as(auth::role::admin);
			auto document = with_photos(fixture);
			// A second image-list entry naming the very same file.
			asset_entry twin;
			twin.key  = "twin.key";
			twin.path = "img/" + row.filename;
			document.assets.push_back(twin);
			REQUIRE(fixture.seed_manifest(document).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			confirm_delete(*widget, row.prefix + "-delete-0");

			const auto reloaded = fixture.manifest.load().document;
			CHECK_FALSE(person_listed(reloaded, row));
			CHECK_FALSE(has_asset(reloaded, row.key));
			CHECK(has_asset(reloaded, "twin.key"));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(count_files(fixture.manifest.backups_dir()) == 0);
			CHECK(text_of(*widget, "people-editor-summary") ==
			      "Removed " + row.name +
			        ", but their photo's file is also used by the image twin.key, so it was kept. Delete or replace "
			        "that image on /admin/media to finish the takedown.");
			CHECK(test_support::toast_said().empty());
		}
	}
}

TEST_CASE("the box acts only on the photo it was offered for", "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-changed"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			click(*widget, row.prefix + "-delete-0");
			auto* const box = find_by_id<Wt::WCheckBox>(*widget, "person-delete-photo");
			REQUIRE(box != nullptr);
			REQUIRE(box->isChecked());

			// Another tab gives the person a different photo, which nothing
			// else uses, after the question offered to delete the old one.
			auto changed = fixture.manifest.load().document;
			fixture.write_media_file("img/new.jpg");
			asset_entry fresh;
			fresh.key  = "new.photo";
			fresh.path = "img/new.jpg";
			changed.assets.push_back(fresh);
			if(row.prefix == "staff")
			{
				changed.staff[0].asset_key = "new.photo";
			}
			else
			{
				changed.alumni[0].asset_key = "new.photo";
			}
			REQUIRE(fixture.seed_manifest(changed).ok);

			click(*widget, row.prefix + "-delete-confirm-0-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK_FALSE(person_listed(reloaded, row));
			CHECK(has_asset(reloaded, "new.photo"));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / "new.jpg"));
			CHECK(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(test_support::toast_said() == "Removed " + row.name + ".");
			CHECK(kept_note(*widget) == "Their photo changed since this page loaded, so it was kept.");
		}
	}
}

// ── Changing a person's photo can remove the previous one (sub-project 12, task 3) ──

namespace
{
	// with_photos, plus a second image nothing names yet, for a row to change
	// its photo to.
	media::manifest_document with_photos_and_a_spare(editor_fixture& fixture)
	{
		auto document = with_photos(fixture);
		fixture.write_media_file("img/spare.jpg");
		asset_entry spare;
		spare.key  = "spare.photo";
		spare.path = "img/spare.jpg";
		document.assets.push_back(spare);
		return document;
	}

	std::string saved_key(const media::manifest_document& document, const photo_row& row)
	{
		return row.prefix == "staff" ? document.staff[0].asset_key : document.alumni[0].asset_key;
	}

	const std::string previous_photo_help =
	  "The previous photo stays in the image list's backups until a takedown purges them.";
} // namespace

TEST_CASE("an alumni row's photo field is labelled Photo, as a staff row's is", "[people_editor][person_photo]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-label"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "alumni-card-0");
	const auto html = render(*widget);

	const auto at = html.find("for=\"alumni-asset-0\"");
	REQUIRE(at != std::string::npos);
	const auto label = html.substr(at, html.find("</label>", at) - at);
	INFO(label);
	CHECK(label.ends_with(">Photo</span>"));
	CHECK(html.find("Asset key") == std::string::npos);
}

TEST_CASE(
  "Save that changes the key, with the box ticked, saves the new key and removes the old entry in one save, "
  "then deletes the old file",
  "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-change"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);
			// A second save, so the backups already hold the old key.
			REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);
			const auto backups_before = count_files(fixture.manifest.backups_dir());
			REQUIRE(backups_before > 0);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);

			open_card(*widget, row.prefix + "-card-0");
			type_into(*widget, row.prefix + "-asset-0", "spare.photo");
			// Words for the new photo: the old ones were written for the old one.
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			click(*widget, row.prefix + "-save-0");
			click(*widget, "person-save-photo-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row) == "spare.photo");
			CHECK(has_asset(reloaded, "spare.photo"));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / "spare.jpg"));
			CHECK_FALSE(has_asset(reloaded, row.key));
			CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			// One save (one more backup), and no purge: the backups keep
			// the old entry.
			CHECK(count_files(fixture.manifest.backups_dir()) == backups_before + 1);
			CHECK(all_backup_text(fixture.manifest.backups_dir()).find(row.key) != std::string::npos);
			// The other person's photo is untouched.
			const auto& other = row.prefix == "staff" ? alumni_row : staff_row;
			CHECK(has_asset(reloaded, other.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / other.filename));

			CHECK(text_of(*widget, "person-summary").empty());
			CHECK(test_support::toast_said() == "Saved. Their previous photo was deleted.");
		}
	}
}

TEST_CASE("Save that clears the key, with the box ticked, deletes the old photo", "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-clear"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);

			open_card(*widget, row.prefix + "-card-0");
			type_into(*widget, row.prefix + "-asset-0", "");
			click(*widget, row.prefix + "-save-0");
			click(*widget, "person-save-photo-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row).empty());
			CHECK_FALSE(has_asset(reloaded, row.key));
			CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(test_support::toast_said() == "Saved. Their previous photo was deleted.");
		}
	}
}

TEST_CASE("Save that changes only the name leaves the photo and asks nothing", "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-rename"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");

			type_into(*widget, row.prefix + "-name-0", "A Renamed Person");
			click(*widget, row.prefix + "-save-0");
			CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "people-confirm")->is_open());

			const auto reloaded = fixture.manifest.load().document;
			const auto name     = row.prefix == "staff" ? reloaded.staff[0].name : reloaded.alumni[0].name;
			CHECK(name == "A Renamed Person");
			CHECK(saved_key(reloaded, row) == row.key);
			CHECK(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(test_support::toast_said() == "Saved.");
		}
	}
}

TEST_CASE("Save that changes the key with the box unticked keeps the old photo", "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-change-untick"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			type_into(*widget, row.prefix + "-asset-0", "spare.photo");
			// Words for the new photo: the old ones were written for the old one.
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			click(*widget, row.prefix + "-save-0");
			auto* const box = find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-previous");
			REQUIRE(box != nullptr);
			box->setChecked(false);
			click(*widget, "person-save-photo-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row) == "spare.photo");
			CHECK(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(test_support::toast_said() == "Saved.");
		}
	}
}

TEST_CASE("a shared saved photo shows no previous-photo box, and a change keeps the old photo",
          "[people_editor][person_photo]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-change-shared"};
	fixture.sign_in_as(auth::role::admin);
	auto         document = with_photos_and_a_spare(fixture);
	alumni_entry second;
	second.name = "Another Graduate";
	// Earlier than the first graduate, so a save (which groups the array
	// by year) leaves the first at index 0.
	second.grad_year      = 2019;
	second.asset_key      = "grad.photo";
	second.words.alt_text = "Another person's photo";
	document.alumni.push_back(second);
	REQUIRE(fixture.seed_manifest(document).ok);
	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Tim";
	robot.slug           = "tim";
	robot.hero_asset_key = "coach.photo";
	fixture.content.add_robot(robot);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	for(const auto& row: {staff_row, alumni_row})
	{
		INFO(row.prefix);
		open_card(*widget, row.prefix + "-card-0");

		type_into(*widget, row.prefix + "-asset-0", "spare.photo");
		// Words for the new photo: the old ones were written for the old one.
		type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
		click(*widget, row.prefix + "-save-0");
		// Nothing to ask: the previous photo is used elsewhere.
		CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "people-confirm")->is_open());

		const auto reloaded = fixture.manifest.load().document;
		CHECK(saved_key(reloaded, row) == "spare.photo");
		CHECK(has_asset(reloaded, row.key));
		CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
		// The second row's "Saved." repeats the first's, so status_region
		// alternates a trailing no-break space to make it a change a screen
		// reader hears; what a person reads is the same.
		auto live = test_support::toast_said();
		if(live.ends_with("\u00a0"))
		{
			live.erase(live.size() - std::string{"\u00a0"}.size());
		}
		CHECK(live == "Saved.");
	}
}

TEST_CASE("a use of the previous photo that appears after the screen was built keeps it",
          "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-change-late-use"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			type_into(*widget, row.prefix + "-asset-0", "spare.photo");
			// Words for the new photo: the old ones were written for the old one.
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			click(*widget, row.prefix + "-save-0");
			REQUIRE(find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-previous") != nullptr);

			robot_entry robot;
			robot.year           = 2025;
			robot.name           = "Tim";
			robot.slug           = "tim";
			robot.hero_asset_key = row.key;
			fixture.content.add_robot(robot);

			click(*widget, "person-save-photo-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row) == "spare.photo");
			CHECK(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(test_support::toast_said() == "Saved.");
			CHECK(kept_note(*widget) == "Their previous photo is now also used elsewhere, so it was kept.");
		}
	}
}

TEST_CASE("the previous-photo box acts only on the photo it was offered for", "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-change-changed"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			type_into(*widget, row.prefix + "-asset-0", "spare.photo");
			// Words for the new photo: the old ones were written for the old one.
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			click(*widget, row.prefix + "-save-0");
			REQUIRE(find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-previous") != nullptr);

			// Another tab sets the person's photo to a third image after the
			// question offered to delete the first.
			auto changed = fixture.manifest.load().document;
			fixture.write_media_file("img/third.jpg");
			asset_entry third;
			third.key  = "third.photo";
			third.path = "img/third.jpg";
			changed.assets.push_back(third);
			(row.prefix == "staff" ? changed.staff[0].asset_key : changed.alumni[0].asset_key) = "third.photo";
			REQUIRE(fixture.seed_manifest(changed).ok);

			click(*widget, "person-save-photo-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row) == "spare.photo");
			CHECK(has_asset(reloaded, "third.photo"));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / "third.jpg"));
			CHECK(has_asset(reloaded, row.key));
			// The plain confirmation fades; what the Save did not do stays.
			CHECK(test_support::toast_said() == "Saved.");
			CHECK(kept_note(*widget) == "Their photo had changed since this page loaded, so none was deleted.");
		}
	}
}

TEST_CASE("a failed previous-photo file delete is reported", "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-change-file-fails"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);

			const auto img = fixture.media_root / "img";
			std::filesystem::permissions(img, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec,
			                             std::filesystem::perm_options::replace);
			permission_restorer restore{img};

			open_card(*widget, row.prefix + "-card-0");
			type_into(*widget, row.prefix + "-asset-0", "spare.photo");
			// Words for the new photo: the old ones were written for the old one.
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			click(*widget, row.prefix + "-save-0");
			click(*widget, "person-save-photo-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row) == "spare.photo");
			CHECK_FALSE(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(img / row.filename));
			CHECK(text_of(*widget, "person-summary") ==
			      "Saved, but their previous photo's file could not be deleted. It is listed on the dashboard under "
			      "image files not in the image list; delete it there to finish removing it.");
			CHECK(test_support::toast_said().empty());
		}
	}
}

TEST_CASE("a previous photo whose file another image also names is kept, and the save says so",
          "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-change-shared-file"};
			fixture.sign_in_as(auth::role::admin);
			auto        document = with_photos_and_a_spare(fixture);
			asset_entry twin;
			twin.key  = "twin.key";
			twin.path = "img/" + row.filename;
			document.assets.push_back(twin);
			REQUIRE(fixture.seed_manifest(document).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);

			open_card(*widget, row.prefix + "-card-0");
			type_into(*widget, row.prefix + "-asset-0", "spare.photo");
			// Words for the new photo: the old ones were written for the old one.
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			click(*widget, row.prefix + "-save-0");
			click(*widget, "person-save-photo-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK_FALSE(has_asset(reloaded, row.key));
			CHECK(has_asset(reloaded, "twin.key"));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(text_of(*widget, "person-summary") ==
			      "Saved, but their previous photo's file is also used by the image twin.key, so it was kept. "
			      "Delete or replace that image on /admin/media to finish removing it.");
			CHECK(test_support::toast_said().empty());
		}
	}
}

TEST_CASE("a demotion between the render and a photo-changing Save saves nothing", "[people_editor][person_photo]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-change-demoted"};
			const auto     editor_id = fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");

			fixture.demote(editor_id, auth::role::student);

			type_into(*widget, row.prefix + "-asset-0", "spare.photo");
			// Words for the new photo: the old ones were written for the old one.
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			click(*widget, row.prefix + "-save-0");

			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row) == row.key);
			CHECK(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(text_of(*widget, "person-summary").find("Nothing was saved") != std::string::npos);
			CHECK(text_of(*widget, "person-summary").find("access changed") != std::string::npos);
		}
	}
}

TEST_CASE("deleting a person whose photo a draft places keeps the photo and says why",
          "[people_editor][person_photo][drafts]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-draft-use"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);
			const auto page = fixture.add_page("frc", true);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			click(*widget, row.prefix + "-delete-0");
			auto* const box = find_by_id<Wt::WCheckBox>(*widget, "person-delete-photo");
			REQUIRE(box != nullptr);
			REQUIRE(box->isChecked());

			// A draft places the photo after the question offered to delete it.
			save_page_draft(fixture, page, {},
			                {{.where = "section:new-1", .key = row.key, .alt_text = "A photo", .from_tray = false}});

			click(*widget, row.prefix + "-delete-confirm-0-action");

			const auto reloaded = fixture.manifest.load().document;
			// The person is still removed...
			CHECK_FALSE(person_listed(reloaded, row));
			// ...and the photo the draft will show is not.
			CHECK(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(test_support::toast_said() == "Removed " + row.name + ".");
			CHECK(kept_note(*widget) == "Their photo was kept because a draft uses it: Draft of the Title frc page.");
		}
	}
}

TEST_CASE("a row whose photo a draft uses says so and offers no box", "[people_editor][person_photo][drafts]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-draft-row"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);
	const auto page = fixture.add_page("frc", true);
	save_page_draft(fixture, page, {},
	                {{.where = "section:new-1", .key = staff_row.key, .alt_text = "A photo", .from_tray = false}});

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, staff_row.prefix + "-card-0");
	CHECK(text_of(*widget, staff_row.prefix + "-photo-kept-0") ==
	      "Their photo is used in a draft (Draft of the Title frc page), so it will be kept.");
	click(*widget, staff_row.prefix + "-delete-0");
	CHECK(find_by_id<Wt::WCheckBox>(*widget, "person-delete-photo") == nullptr);
}

TEST_CASE("a takedown overrides a working copy naming the photo: the photo goes, the copy keeps its other typing",
          "[people_editor][person_photo][unsaved]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-unsaved"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);
			const auto page = fixture.add_page("frc", true);

			// Someone's copy of the page: an image section naming the photo
			// beside one naming another key, a placement and an album add of
			// the photo, and a placement of another key.
			admin::page_snapshot snap;
			snap.page = *fixture.content.find_page_by_id(page);
			section_entry photo_section;
			photo_section.id            = -1;
			photo_section.page_id       = page;
			photo_section.ordinal       = 1;
			photo_section.type          = "hero";
			photo_section.heading       = "Typed heading";
			photo_section.asset_key     = row.key;
			section_entry other_section = photo_section;
			other_section.id            = -2;
			other_section.ordinal       = 2;
			other_section.asset_key     = "site.other";
			snap.sections               = {photo_section, other_section};
			admin::draft_payload copy;
			copy.snapshot_json = admin::to_json(snap);
			copy.placements    = {{.where = "section:new-1", .key = row.key, .alt_text = "A photo", .from_tray = false},
			                      {.where = "section:new-2", .key = "site.other", .alt_text = "Other", .from_tray = false}};
			copy.album_states  = {{.album = "frc", .base = {}, .photos = {{.key = row.key}, {.key = "site.kept"}}}};
			REQUIRE(test_support::put_copy(fixture.drafts, 4242, admin::entity_kind::page, page, copy));
			// A takedown changes only copies, never the live page: it does
			// not move the item on, so the copy is not made stale by it.
			const auto revision_was = fixture.drafts.item_revision(admin::entity_kind::page, page);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			// Offered, ticked: a copy does not keep a person's photo.
			open_card(*widget, row.prefix + "-card-0");
			click(*widget, row.prefix + "-delete-0");
			auto* const box = find_by_id<Wt::WCheckBox>(*widget, "person-delete-photo");
			REQUIRE(box != nullptr);
			REQUIRE(box->isChecked());
			click(*widget, row.prefix + "-delete-confirm-0-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK_FALSE(person_listed(reloaded, row));
			CHECK_FALSE(has_asset(reloaded, row.key));
			CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(test_support::toast_said() == "Removed " + row.name + " and their photo.");

			// The copy no longer names the key, and keeps everything else.
			const auto after = fixture.drafts.find_unsaved(4242, admin::entity_kind::page, page);
			REQUIRE(after.has_value());
			// Marked, so its owner's editor says a photo was taken out.
			CHECK(after->photo_removed);
			CHECK_FALSE(admin::image_keys_of(*after).contains(row.key));
			const auto kept = admin::page_from_json(after->payload.snapshot_json);
			REQUIRE(kept.has_value());
			REQUIRE(kept->sections.size() == 2);
			CHECK(kept->sections[0].asset_key.empty());
			CHECK(kept->sections[0].heading == "Typed heading");
			CHECK(kept->sections[1].asset_key == "site.other");
			REQUIRE(after->payload.placements.size() == 1);
			CHECK(after->payload.placements[0].key == "site.other");
			REQUIRE(after->payload.album_states.size() == 1);
			REQUIRE(after->payload.album_states[0].photos.size() == 1);
			CHECK(after->payload.album_states[0].photos[0].key == "site.kept");

			CHECK(fixture.drafts.item_revision(admin::entity_kind::page, page) == revision_was);
			CHECK_FALSE(admin::stale_copy_refusal(fixture.drafts, *after, "page").has_value());
		}
	}
}

TEST_CASE("a takedown still keeps a photo a saved draft uses, whatever copies do",
          "[people_editor][person_photo][unsaved]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-unsaved-draft"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);
	const auto           page = fixture.add_page("frc", true);
	admin::draft_payload copy;
	copy.placements = {{.where = "section:new-1", .key = staff_row.key, .alt_text = "A photo", .from_tray = false}};
	REQUIRE(test_support::put_copy(fixture.drafts, 4242, admin::entity_kind::page, page, copy));
	save_page_draft(fixture, page, {},
	                {{.where = "section:new-1", .key = staff_row.key, .alt_text = "A photo", .from_tray = false}});

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	// The draft's label only: the copy is neither named nor counted.
	open_card(*widget, staff_row.prefix + "-card-0");
	CHECK(text_of(*widget, staff_row.prefix + "-photo-kept-0") ==
	      "Their photo is used in a draft (Draft of the Title frc page), so it will be kept.");
	// Nothing was detached, so the copy is untouched.
	CHECK(fixture.drafts.find_unsaved(4242, admin::entity_kind::page, page)->payload.placements.size() == 1);
	CHECK_FALSE(fixture.drafts.find_unsaved(4242, admin::entity_kind::page, page)->photo_removed);
}

TEST_CASE("a Save that changes the photo, box ticked, overrides a working copy naming the previous one",
          "[people_editor][person_photo][unsaved]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-change-unsaved"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);
	const auto           page = fixture.add_page("frc", true);
	admin::draft_payload copy;
	copy.placements = {{.where = "section:new-1", .key = staff_row.key, .alt_text = "A photo", .from_tray = false},
	                   {.where = "section:new-2", .key = "spare.photo", .alt_text = "Kept", .from_tray = false}};
	REQUIRE(test_support::put_copy(fixture.drafts, 4242, admin::entity_kind::page, page, copy));

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, staff_row.prefix + "-card-0");
	type_into(*widget, staff_row.prefix + "-asset-0", "spare.photo");
	// Words for the new photo: the old ones were written for the old one.
	type_into(*widget, staff_row.prefix + "-photo-0-alt", "Words for the newer photograph");
	click(*widget, staff_row.prefix + "-save-0");
	click(*widget, "person-save-photo-action");

	CHECK_FALSE(has_asset(fixture.manifest.load().document, staff_row.key));
	const auto after = fixture.drafts.find_unsaved(4242, admin::entity_kind::page, page);
	REQUIRE(after.has_value());
	CHECK(after->photo_removed);
	REQUIRE(after->payload.placements.size() == 1);
	CHECK(after->payload.placements[0].key == "spare.photo");
}

// ── Photo questions at Save and Delete (2026-12-11 spec §2) ──────────────────

namespace
{
	// A key put in a person's Photo field as a typed one arrives: the value,
	// then the field's change.
	void put_key(Wt::WWidget& root, const std::string& id, const std::string& key)
	{
		auto* const field = find_by_id<Wt::WFormWidget>(root, id);
		REQUIRE(field != nullptr);
		field->setValueText(Wt::WString::fromUTF8(key));
		field->changed().emit();
	}

	// A one-pixel PNG the upload path accepts.
	std::string upload_png()
	{
		png_builder builder;
		builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		builder.chunk("IDAT", "compressed image data");
		builder.chunk("IEND", "");
		return builder.bytes;
	}

	// A photo uploaded through the person's picker (its Add tab) under `key`.
	void upload_photo(Wt::WWidget& root, const std::string& field_id, const std::string& key)
	{
		click(root, field_id + "-choose");
		click(root, "picker-tab-add");
		type_into(root, "picker-upload-key", key);
		auto* const picker = find_by_id<admin::image_picker>(root, "image-picker");
		REQUIRE(picker != nullptr);
		picker->receive_upload(upload_png());
		REQUIRE(find_by_id<Wt::WFormWidget>(root, field_id)->valueText().toUTF8() == key);
	}

	// A photo already in the library, picked through the person's picker.
	void pick_photo(Wt::WWidget& root, const std::string& field_id, const std::string& key)
	{
		click(root, field_id + "-choose");
		std::string tile;
		for(int i = 0; i < 20 && tile.empty(); ++i)
		{
			const auto  id     = "picker-tile-" + std::to_string(i);
			auto* const widget = find_by_id<Wt::WWidget>(root, id);
			if(widget == nullptr)
			{
				break;
			}
			if(render(*widget).find(">" + key + "<") != std::string::npos)
			{
				tile = id;
			}
		}
		REQUIRE_FALSE(tile.empty());
		find_by_id<Wt::WInteractWidget>(root, tile)->clicked().emit(Wt::WMouseEvent{});
		click(root, "picker-use");
		REQUIRE(find_by_id<Wt::WFormWidget>(root, field_id)->valueText().toUTF8() == key);
	}

	bool question_open(Wt::WWidget& root)
	{
		auto* const dialog = find_by_id<ui::modal_dialog>(root, "people-confirm");
		return dialog != nullptr && dialog->is_open();
	}

	// A photo-changing Save asks first: its Save, the boxes as drawn.
	void answer_photo_question(Wt::WWidget& root)
	{
		REQUIRE(question_open(root));
		click(root, "person-save-photo-action");
	}

	// with_photos_and_a_spare, plus a second spare.
	media::manifest_document with_two_spares(editor_fixture& fixture)
	{
		auto document = with_photos_and_a_spare(fixture);
		fixture.write_media_file("img/other.jpg");
		asset_entry other;
		other.key  = "other.photo";
		other.path = "img/other.jpg";
		document.assets.push_back(other);
		return document;
	}
} // namespace

TEST_CASE("the person form has no replace or delete photo box", "[people_editor][photo_questions]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-no-boxes"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	for(const auto& row: {staff_row, alumni_row})
	{
		INFO(row.prefix);
		open_card(*widget, row.prefix + "-card-0");
		const auto html = render(*widget);
		CHECK(html.find("-replace-photo-") == std::string::npos);
		CHECK(html.find("-delete-photo-") == std::string::npos);
		CHECK(html.find("Also delete their") == std::string::npos);
	}
}

TEST_CASE("a Save that changes the photo asks, and a ticked confirm deletes the previous photo",
          "[people_editor][photo_questions]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-ask-save"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			put_key(*widget, row.prefix + "-asset-0", "spare.photo");
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			click(*widget, row.prefix + "-save-0");

			// Asked, and nothing saved yet.
			REQUIRE(question_open(*widget));
			CHECK(saved_key(fixture.manifest.load().document, row) == row.key);
			auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "people-confirm");
			const auto  html   = render(*dialog);
			CHECK(text_of(*widget, "people-confirm-title") == "Save " + row.name + "'s changes?");
			CHECK(text_of(*widget, "person-save-photo-explanation") ==
			      "Their previous photo, " + row.key + ", isn't used anywhere else on the site.");
			auto* const box = find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-previous");
			REQUIRE(box != nullptr);
			CHECK(dynamic_cast<ui::form_checkbox*>(box) != nullptr);
			CHECK(box->isChecked());
			CHECK(html.find("Also delete their previous photo") != std::string::npos);
			CHECK(text_of(*widget, "person-save-photo-previous-hint") == previous_photo_help);
			CHECK(box->attributeValue("aria-describedby").toUTF8() == "person-save-photo-previous-hint");
			CHECK(find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-replaced") == nullptr);
			CHECK(find_by_id<Wt::WPushButton>(*widget, "person-save-photo-action")->text() == "Save");
			CHECK(find_by_id<Wt::WPushButton>(*widget, "person-save-photo-safe")->text() == "Cancel");

			click(*widget, "person-save-photo-action");
			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row) == "spare.photo");
			CHECK_FALSE(has_asset(reloaded, row.key));
			CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(test_support::toast_said() == "Saved. Their previous photo was deleted.");
		}
	}
}

TEST_CASE("a Save question answered with the box unticked keeps the previous photo",
          "[people_editor][photo_questions]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-ask-untick"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			put_key(*widget, row.prefix + "-asset-0", "spare.photo");
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			click(*widget, row.prefix + "-save-0");
			find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-previous")->setChecked(false);
			click(*widget, "person-save-photo-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row) == "spare.photo");
			CHECK(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(test_support::toast_said() == "Saved.");
		}
	}
}

TEST_CASE("Cancel on the Save question saves nothing and keeps the typing", "[people_editor][photo_questions]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-ask-cancel"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			put_key(*widget, row.prefix + "-asset-0", "spare.photo");
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			type_into(*widget, row.prefix + "-name-0", "A Renamed Person");
			click(*widget, row.prefix + "-save-0");
			REQUIRE(question_open(*widget));
			click(*widget, "person-save-photo-safe");

			CHECK_FALSE(question_open(*widget));
			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row) == row.key);
			CHECK(has_asset(reloaded, row.key));
			CHECK(person_listed(reloaded, row));
			CHECK(find_by_id<ui::modal_dialog>(*widget, "person-dialog")->is_open());
			CHECK(find_by_id<Wt::WFormWidget>(*widget, row.prefix + "-asset-0")->valueText() == "spare.photo");
			CHECK(find_by_id<Wt::WFormWidget>(*widget, row.prefix + "-name-0")->valueText() == "A Renamed Person");
		}
	}
}

TEST_CASE("a Save that keeps the photo, or whose previous photo is used elsewhere, asks nothing",
          "[people_editor][photo_questions]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-ask-none"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);
	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Tim";
	robot.slug           = "tim";
	robot.hero_asset_key = "coach.photo";
	fixture.content.add_robot(robot);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "alumni-card-0");
	type_into(*widget, "alumni-name-0", "A Renamed Graduate");
	click(*widget, "alumni-save-0");
	CHECK_FALSE(question_open(*widget));
	CHECK(fixture.manifest.load().document.alumni[0].name == "A Renamed Graduate");

	open_card(*widget, "staff-card-0");
	put_key(*widget, "staff-asset-0", "spare.photo");
	type_into(*widget, "staff-photo-0-alt", "Words for the newer photograph");
	click(*widget, "staff-save-0");
	CHECK_FALSE(question_open(*widget));
	const auto reloaded = fixture.manifest.load().document;
	CHECK(reloaded.staff[0].asset_key == "spare.photo");
	CHECK(has_asset(reloaded, "coach.photo"));
}

TEST_CASE("a photo replaced before saving is offered and deleted with the previous one",
          "[people_editor][photo_questions]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-ask-chain"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_two_spares(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			// B uploaded in this edit, then C from the library.
			upload_photo(*widget, row.prefix + "-asset-0", "upload.one");
			const auto uploaded = asset_path(fixture.manifest.load().document, "upload.one");
			REQUIRE_FALSE(uploaded.empty());
			pick_photo(*widget, row.prefix + "-asset-0", "other.photo");
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			click(*widget, row.prefix + "-save-0");

			REQUIRE(question_open(*widget));
			auto* const replaced = find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-replaced");
			REQUIRE(replaced != nullptr);
			CHECK(replaced->isChecked());
			CHECK(render(*find_by_id<ui::modal_dialog>(*widget, "people-confirm"))
			        .find("Also delete the photo you replaced before saving (upload.one)") != std::string::npos);
			REQUIRE(find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-previous") != nullptr);

			click(*widget, "person-save-photo-action");
			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row) == "other.photo");
			CHECK_FALSE(has_asset(reloaded, "upload.one"));
			CHECK_FALSE(std::filesystem::exists(fixture.media_root / uploaded));
			CHECK_FALSE(has_asset(reloaded, row.key));
			CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(has_asset(reloaded, "other.photo"));
			CHECK(test_support::toast_said() ==
			      "Saved. Their previous photo was deleted. The photo you replaced before saving was deleted too.");
		}
	}
}

TEST_CASE("a library photo picked, or a key typed, then replaced is never offered",
          "[people_editor][photo_questions]")
{
	for(const bool typed: {false, true})
	{
		DYNAMIC_SECTION((typed ? "typed" : "picked"))
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-ask-library"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_two_spares(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, "staff-card-0");
			// spare.photo tried out, then other.photo kept.
			if(typed)
			{
				put_key(*widget, "staff-asset-0", "spare.photo");
				put_key(*widget, "staff-asset-0", "other.photo");
			}
			else
			{
				pick_photo(*widget, "staff-asset-0", "spare.photo");
				pick_photo(*widget, "staff-asset-0", "other.photo");
			}
			type_into(*widget, "staff-photo-0-alt", "Words for the newer photograph");
			click(*widget, "staff-save-0");

			// Asked only about the previous photo.
			REQUIRE(question_open(*widget));
			CHECK(find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-replaced") == nullptr);
			REQUIRE(find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-previous") != nullptr);
			click(*widget, "person-save-photo-action");
			const auto reloaded = fixture.manifest.load().document;
			CHECK(reloaded.staff[0].asset_key == "other.photo");
			CHECK(has_asset(reloaded, "spare.photo"));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / "spare.jpg"));
			CHECK(test_support::toast_said() == "Saved. Their previous photo was deleted.");
		}
	}
}

TEST_CASE("the saved photo put back after an upload asks about the upload alone",
          "[people_editor][photo_questions]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-ask-put-back"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_two_spares(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			// A, then B uploaded, then A again.
			upload_photo(*widget, row.prefix + "-asset-0", "upload.one");
			pick_photo(*widget, row.prefix + "-asset-0", row.key);
			click(*widget, row.prefix + "-save-0");

			REQUIRE(question_open(*widget));
			CHECK(find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-previous") == nullptr);
			CHECK(find_by_id<Wt::WWidget>(*widget, "person-save-photo-explanation") == nullptr);
			auto* const replaced = find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-replaced");
			REQUIRE(replaced != nullptr);
			CHECK(replaced->isChecked());
			click(*widget, "person-save-photo-action");

			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row) == row.key);
			CHECK(has_asset(reloaded, row.key));
			CHECK_FALSE(has_asset(reloaded, "upload.one"));
			CHECK(test_support::toast_said() == "Saved. The photo you replaced before saving was deleted.");
		}
	}
}

TEST_CASE("a replaced photo a draft has taken up is kept, naming the draft", "[people_editor][photo_questions]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-ask-replaced-draft"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_two_spares(fixture)).ok);
	const auto page = fixture.add_page("frc", true);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	upload_photo(*widget, "staff-asset-0", "upload.one");
	pick_photo(*widget, "staff-asset-0", "other.photo");
	type_into(*widget, "staff-photo-0-alt", "Words for the newer photograph");
	click(*widget, "staff-save-0");
	REQUIRE(question_open(*widget));
	REQUIRE(find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-replaced") != nullptr);

	// A draft places the upload while the question is open.
	save_page_draft(fixture, page, {},
	                {{.where = "section:new-1", .key = "upload.one", .alt_text = "A photo", .from_tray = false}});

	click(*widget, "person-save-photo-action");
	const auto reloaded = fixture.manifest.load().document;
	CHECK(reloaded.staff[0].asset_key == "other.photo");
	CHECK(has_asset(reloaded, "upload.one"));
	CHECK(test_support::toast_said() == "Saved. Their previous photo was deleted.");
	CHECK(kept_note(*widget) ==
	      "The photo you replaced before saving was kept because a draft uses it: Draft of the Title frc page.");
}

TEST_CASE("several replaced photos are one choice, and a person with no photo is asked about them",
          "[people_editor][photo_questions]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-ask-several"};
	fixture.sign_in_as(auth::role::admin);
	auto document               = with_two_spares(fixture);
	document.staff[0].asset_key = "";
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	// Two uploads, a library photo between them: only the uploads count.
	upload_photo(*widget, "staff-asset-0", "upload.one");
	pick_photo(*widget, "staff-asset-0", "coach.photo");
	upload_photo(*widget, "staff-asset-0", "upload.two");
	pick_photo(*widget, "staff-asset-0", "other.photo");
	type_into(*widget, "staff-photo-0-alt", "Words for the newer photograph");
	click(*widget, "staff-save-0");

	REQUIRE(question_open(*widget));
	CHECK(find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-previous") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "person-save-photo-explanation") == nullptr);
	const auto html = render(*find_by_id<ui::modal_dialog>(*widget, "people-confirm"));
	CHECK(html.find("Also delete the 2 photos you replaced before saving") != std::string::npos);
	find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-replaced")->setChecked(false);
	click(*widget, "person-save-photo-action");
	const auto reloaded = fixture.manifest.load().document;
	CHECK(has_asset(reloaded, "upload.one"));
	CHECK(has_asset(reloaded, "upload.two"));
	CHECK(has_asset(reloaded, "coach.photo"));
	CHECK(has_asset(reloaded, "other.photo"));
	CHECK(test_support::toast_said() == "Saved.");
}

TEST_CASE("a use of the previous photo that appears while the question is open keeps it",
          "[people_editor][photo_questions]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-ask-late-use"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	put_key(*widget, "staff-asset-0", "spare.photo");
	type_into(*widget, "staff-photo-0-alt", "Words for the newer photograph");
	click(*widget, "staff-save-0");
	REQUIRE(question_open(*widget));

	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Tim";
	robot.slug           = "tim";
	robot.hero_asset_key = "coach.photo";
	fixture.content.add_robot(robot);

	click(*widget, "person-save-photo-action");
	const auto reloaded = fixture.manifest.load().document;
	CHECK(reloaded.staff[0].asset_key == "spare.photo");
	CHECK(has_asset(reloaded, "coach.photo"));
	CHECK(test_support::toast_said() == "Saved.");
	CHECK(kept_note(*widget) == "Their previous photo is now also used elsewhere, so it was kept.");
}

TEST_CASE("the Delete question asks about the photo, and unticked keeps it", "[people_editor][photo_questions]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-ask-delete"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			click(*widget, row.prefix + "-delete-0");
			REQUIRE(question_open(*widget));
			auto* const box = find_by_id<Wt::WCheckBox>(*widget, "person-delete-photo");
			REQUIRE(box != nullptr);
			CHECK(dynamic_cast<ui::form_checkbox*>(box) != nullptr);
			CHECK(box->isChecked());
			const auto html = render(*find_by_id<ui::modal_dialog>(*widget, "people-confirm"));
			CHECK(html.find("Also delete their photo") != std::string::npos);
			CHECK(html.find("Their photo is deleted too.") == std::string::npos);

			box->setChecked(false);
			click(*widget, row.prefix + "-delete-confirm-0-action");
			const auto reloaded = fixture.manifest.load().document;
			CHECK_FALSE(person_listed(reloaded, row));
			CHECK(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
		}
	}
}

TEST_CASE("the Delete question offers no photo box for a photo used elsewhere", "[people_editor][photo_questions]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-ask-delete-shared"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);
	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Tim";
	robot.slug           = "tim";
	robot.hero_asset_key = "coach.photo";
	fixture.content.add_robot(robot);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	click(*widget, "staff-delete-0");
	REQUIRE(question_open(*widget));
	CHECK(find_by_id<Wt::WCheckBox>(*widget, "person-delete-photo") == nullptr);
}

TEST_CASE("without JavaScript the person's page asks in place, and an unticked box keeps the photo",
          "[people_editor][photo_questions]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment environment;
			environment.setAjax(false);
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-ask-plain"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_two_spares(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx, person_view_of(row), 0);
			REQUIRE(widget != nullptr);

			// A post carrying B, then the Save's post carrying C: a typed key
			// is never offered, so only the previous photo is asked about.
			type_into(*widget, row.prefix + "-asset-0", "spare.photo");
			click(*widget, row.prefix + "-unpublish-0");
			type_into(*widget, row.prefix + "-asset-0", "other.photo");
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			click(*widget, row.prefix + "-save-0");

			CHECK_FALSE(question_open(*widget));
			CHECK(saved_key(fixture.manifest.load().document, row) == row.key);
			auto* const form = find_by_id<Wt::WContainerWidget>(*widget, row.prefix + "-form-0");
			REQUIRE(form != nullptr);
			CHECK(text_of(*form, "person-save-photo-question") == "Save " + row.name + "'s changes?");
			auto* const previous = find_by_id<Wt::WCheckBox>(*form, "person-save-photo-previous");
			REQUIRE(previous != nullptr);
			CHECK(find_by_id<Wt::WCheckBox>(*form, "person-save-photo-replaced") == nullptr);
			CHECK(previous->isChecked());
			CHECK(find_by_id<Wt::WWidget>(*form, row.prefix + "-save-0")->parent()->parent()->isHidden());

			// The post leaves the previous-photo box out: unticked.
			previous->setChecked(false);
			click(*widget, "person-save-photo-action");
			const auto reloaded = fixture.manifest.load().document;
			CHECK(saved_key(reloaded, row) == "other.photo");
			CHECK(has_asset(reloaded, row.key));
			CHECK(std::filesystem::exists(fixture.media_root / "img" / row.filename));
			CHECK(has_asset(reloaded, "spare.photo"));
			CHECK(find_by_id<Wt::WWidget>(*widget, "person-save-photo-action") == nullptr);
		}
	}
}

TEST_CASE("without JavaScript Cancel on the Save question saves nothing and puts the buttons back",
          "[people_editor][photo_questions]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-ask-plain-cancel"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::staff_person, 0);
	REQUIRE(widget != nullptr);
	type_into(*widget, "staff-asset-0", "spare.photo");
	type_into(*widget, "staff-photo-0-alt", "Words for the newer photograph");
	click(*widget, "staff-save-0");
	REQUIRE(find_by_id<Wt::WWidget>(*widget, "person-save-photo-safe") != nullptr);
	click(*widget, "person-save-photo-safe");
	CHECK(find_by_id<Wt::WWidget>(*widget, "person-save-photo-action") == nullptr);
	CHECK_FALSE(find_by_id<Wt::WWidget>(*widget, "staff-save-0")->parent()->parent()->isHidden());
	CHECK(fixture.manifest.load().document.staff[0].asset_key == "coach.photo");
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-asset-0")->valueText() == "spare.photo");
}

TEST_CASE("without JavaScript the Delete question on a person's page asks about the photo",
          "[people_editor][photo_questions]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-ask-plain-delete"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::staff_person, 0);
	REQUIRE(widget != nullptr);
	click(*widget, "staff-delete-0");
	auto* const box = find_by_id<Wt::WCheckBox>(*widget, "person-delete-photo");
	REQUIRE(box != nullptr);
	CHECK(box->isChecked());
	box->setChecked(false);
	click(*widget, "staff-delete-confirm-0-action");
	const auto reloaded = fixture.manifest.load().document;
	CHECK(reloaded.staff.empty());
	CHECK(has_asset(reloaded, "coach.photo"));
}

// ── Delete asks first (confirmation popups) ──────────────────────────────────

TEST_CASE("a row's Delete removes nobody until the question's Delete", "[people_editor][confirm]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-delete-asks"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);

			const auto confirm_id = row.prefix + "-delete-confirm-0";
			open_card(*widget, row.prefix + "-card-0");
			click(*widget, row.prefix + "-delete-0");
			// Asked, in the screen's popup, and nothing removed yet.
			CHECK(person_listed(fixture.manifest.load().document, row));
			auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "people-confirm");
			REQUIRE(dialog != nullptr);
			CHECK(dialog->is_open());
			CHECK(dialog->title() == "Delete " + row.name + "?");
			const auto html = render(*dialog);
			CHECK(html.find("This removes their name, role and note from the site at once and cannot be undone.") !=
			      std::string::npos);
			// No photo on this row, so nothing said about one.
			CHECK(html.find("Their photo is deleted too.") == std::string::npos);
			auto* const safe   = find_by_id<Wt::WPushButton>(*widget, confirm_id + "-safe");
			auto* const action = find_by_id<Wt::WPushButton>(*widget, confirm_id + "-action");
			REQUIRE(safe != nullptr);
			REQUIRE(action != nullptr);
			CHECK(safe->text().toUTF8() == "Cancel");
			CHECK(action->text().toUTF8() == "Delete");
			CHECK(action->hasStyleClass("button-destructive"));

			// Cancel removes nobody.
			click(*widget, confirm_id + "-safe");
			CHECK_FALSE(dialog->is_open());
			CHECK(person_listed(fixture.manifest.load().document, row));

			// The question's Delete does.
			click(*widget, row.prefix + "-delete-0");
			click(*widget, confirm_id + "-action");
			CHECK_FALSE(person_listed(fixture.manifest.load().document, row));
			CHECK_FALSE(dialog->is_open());
			// The person's popup closed before the takedown, so its words are
			// the screen's.
			CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "person-dialog")->is_open());
			CHECK(test_support::toast_said().starts_with("Removed"));
		}
	}
}

TEST_CASE("without JavaScript a row's Delete asks in place, with the same ids", "[people_editor][confirm]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment environment;
			environment.setAjax(false);
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-delete-asks-plain"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx, person_view_of(row), 0);
			REQUIRE(widget != nullptr);

			const auto confirm_id = row.prefix + "-delete-confirm-0";
			click(*widget, row.prefix + "-delete-0");
			CHECK(person_listed(fixture.manifest.load().document, row));
			CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "people-confirm")->is_open());
			// In the row, in place of its buttons.
			auto* const form = find_by_id<Wt::WWidget>(*widget, row.prefix + "-form-0");
			REQUIRE(form != nullptr);
			CHECK(find_by_id<Wt::WPushButton>(*form, confirm_id + "-action") != nullptr);
			CHECK(text_of(*form, confirm_id + "-question") == "Delete " + row.name + "?");
			CHECK(find_by_id<Wt::WCheckBox>(*form, "person-delete-photo") != nullptr);
			CHECK(find_by_id<Wt::WWidget>(*form, row.prefix + "-delete-0")->parent()->parent()->isHidden());

			// Cancel puts the buttons back and removes nobody.
			click(*widget, confirm_id + "-safe");
			CHECK(find_by_id<Wt::WWidget>(*widget, confirm_id + "-action") == nullptr);
			CHECK_FALSE(find_by_id<Wt::WWidget>(*widget, row.prefix + "-delete-0")->parent()->parent()->isHidden());
			CHECK(person_listed(fixture.manifest.load().document, row));

			click(*widget, row.prefix + "-delete-0");
			click(*widget, confirm_id + "-action");
			const auto reloaded = fixture.manifest.load().document;
			CHECK_FALSE(person_listed(reloaded, row));
			CHECK_FALSE(has_asset(reloaded, row.key));
		}
	}
}

TEST_CASE("without JavaScript a refused delete that rebuilds nothing takes the question away and puts the buttons "
          "back",
          "[people_editor][confirm]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-delete-refused-plain"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::staff_person, 0);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-delete-0");
	REQUIRE(find_by_id<Wt::WWidget>(*widget, "staff-delete-confirm-0-action") != nullptr);
	// The manifest stops parsing between the question and the answer:
	// apply() reports and returns without rebuilding the rows.
	{
		std::ofstream out{fixture.media_root / "manifest.json", std::ios::trunc};
		out << "{ not json";
	}
	click(*widget, "staff-delete-confirm-0-action");

	CHECK(text_of(*widget, "people-editor-summary").find("cannot be parsed") != std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-delete-confirm-0-action") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-delete-confirm-0-question") == nullptr);
	auto* const opener = find_by_id<Wt::WWidget>(*widget, "staff-delete-0");
	REQUIRE(opener != nullptr);
	CHECK_FALSE(opener->parent()->parent()->isHidden());
}

namespace
{
	// What `widget` has queued for the browser. Read before the markup:
	// rendering hands the queued script out once.
	std::string script_of(Wt::WWidget& widget)
	{
		std::stringstream html;
		Wt::WStringStream js;
		widget.htmlText(html, js);
		return js.str();
	}
} // namespace

TEST_CASE("a press for a person who is no longer the one the popup shows closes it and says so on the screen",
          "[people_editor]")
{
	// Another tab removed the first person, so the popup's index 1 now
	// names the third. Every press would be refused again, so the popup
	// ends, the screen says why, and the focus goes to the screen's
	// summary, never to a card found by that stale index.
	for(const std::string kind: {"staff", "alumni"})
	{
		for(const std::string press:
		    std::vector<std::string>{kind + "-save-1", kind + "-unpublish-1", kind + "-delete-1", "person-later"})
		{
			DYNAMIC_SECTION(kind << " " << press)
			{
				Wt::Test::WTestEnvironment  environment;
				Wt::WApplication            app{environment};
				test_support::toast_capture toasts;

				editor_fixture fixture{"people-stale-popup"};
				fixture.sign_in_as(auth::role::admin);
				const bool staff  = kind == "staff";
				auto       seeded = staff ? with_three_staff() : with_three_alumni();
				// One class, so an alumnus has places to move to.
				for(auto& alumnus: seeded.alumni)
				{
					alumnus.grad_year = 2019;
				}
				REQUIRE(fixture.seed_manifest(seeded).ok);

				auto ctx    = fixture.context();
				auto widget = admin::make_people_editor(ctx);
				REQUIRE(widget != nullptr);
				open_card(*widget, kind + "-card-1");
				auto without_first = seeded;
				if(staff)
				{
					without_first.staff.erase(without_first.staff.begin());
				}
				else
				{
					without_first.alumni.erase(without_first.alumni.begin());
				}
				REQUIRE(fixture.seed_manifest(without_first).ok);

				if(press == kind + "-delete-1")
				{
					confirm_delete(*widget, press);
				}
				else if(press == kind + "-unpublish-1")
				{
					flip(*widget, kind + "-on-site-1", false);
				}
				else
				{
					click(*widget, press);
				}

				auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "person-dialog");
				CHECK_FALSE(dialog->is_open());
				const auto script = script_of(*dialog);
				INFO(script);
				CHECK(script.find("ntrDialog.close('person-dialog','people-editor-summary')") != std::string::npos);
				const auto said = text_of(*widget, "people-editor-summary");
				if(press == "person-later")
				{
					CHECK(said == "This list changed since it was shown. Nothing was moved.");
				}
				else
				{
					CHECK(said.find("no longer listed") != std::string::npos);
				}
				const auto now = fixture.manifest.load().document;
				CHECK((staff ? now.staff.size() : now.alumni.size()) == 2);
			}
		}
	}
}

TEST_CASE("a photo Save answered after the person changed elsewhere sends the question's focus to the screen's "
          "summary",
          "[people_editor][confirm]")
{
	// The question was asked; another tab renamed the person before the
	// answer. The Save is refused as stale, the popup ends, and the
	// question's focus goes where the screen says why: there is no Save left
	// to go back to.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-question-stale"};
	fixture.sign_in_as(auth::role::admin);
	const auto seeded = with_photos_and_a_spare(fixture);
	REQUIRE(fixture.seed_manifest(seeded).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, staff_row.prefix + "-card-0");
	type_into(*widget, staff_row.prefix + "-asset-0", "spare.photo");
	type_into(*widget, staff_row.prefix + "-photo-0-alt", "Words for the newer photograph");
	click(*widget, staff_row.prefix + "-save-0");
	REQUIRE(question_open(*widget));

	auto renamed          = seeded;
	renamed.staff[0].name = "Someone Else";
	REQUIRE(fixture.seed_manifest(renamed).ok);
	click(*widget, "person-save-photo-action");

	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "person-dialog")->is_open());
	CHECK_FALSE(question_open(*widget));
	CHECK(text_of(*widget, "people-editor-summary").find("no longer listed") != std::string::npos);
	const auto script = script_of(*find_by_id<ui::modal_dialog>(*widget, "people-confirm"));
	INFO(script);
	CHECK(script.find("ntrDialog.close('people-confirm','people-editor-summary')") != std::string::npos);
	CHECK(fixture.manifest.load().document.staff[0].asset_key == staff_row.key);
}

TEST_CASE("a photo Save the editor refuses sends the question's focus to the popup's summary",
          "[people_editor][confirm]")
{
	// The question was asked and answered, and the Save is refused for a
	// reason the popup states (here a name and role another coach already
	// has). The popup stays open with the reason in its summary, so the
	// question's focus goes there rather than back to Save.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-question-refused"};
	fixture.sign_in_as(auth::role::admin);
	auto seeded = with_photos_and_a_spare(fixture);
	auto other  = seeded.staff[0];
	other.name  = "Another Coach";
	other.asset_key.clear();
	other.words = {};
	seeded.staff.push_back(other);
	REQUIRE(fixture.seed_manifest(seeded).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, staff_row.prefix + "-card-0");
	type_into(*widget, staff_row.prefix + "-name-0", "Another Coach");
	type_into(*widget, staff_row.prefix + "-asset-0", "spare.photo");
	type_into(*widget, staff_row.prefix + "-photo-0-alt", "Words for the newer photograph");
	click(*widget, staff_row.prefix + "-save-0");
	REQUIRE(question_open(*widget));
	click(*widget, "person-save-photo-action");

	CHECK(find_by_id<ui::modal_dialog>(*widget, "person-dialog")->is_open());
	CHECK(text_of(*widget, "person-summary").find("already listed") != std::string::npos);
	const auto script = script_of(*find_by_id<ui::modal_dialog>(*widget, "people-confirm"));
	INFO(script);
	CHECK(script.find("ntrDialog.close('people-confirm','person-summary')") != std::string::npos);
	CHECK(fixture.manifest.load().document.staff[0].asset_key == staff_row.key);
}

TEST_CASE("a person edited to the name another row already has is refused in Add's words, the typing kept",
          "[people_editor]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-edit-duplicate"};
	fixture.sign_in_as(auth::role::admin);
	auto document = with_one_of_each();
	auto second   = document.alumni[0];
	second.name   = "Another Graduate";
	document.alumni.push_back(second);
	auto second_coach    = document.staff[0];
	second_coach.name    = "Another Coach";
	second_coach.ordinal = 2;
	document.staff.push_back(second_coach);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	SECTION("a coach")
	{
		open_card(*widget, "staff-card-0");
		type_into(*widget, "staff-name-0", "Another Coach");
		click(*widget, "staff-save-0");
		CHECK(
		  text_of(*widget, "person-summary").find("Someone with this name and role is already listed under Staff.") !=
		  std::string::npos);
		CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-name-0")->valueText().toUTF8() == "Another Coach");
		CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-name-0")->attributeValue("aria-invalid") == "true");
		CHECK(fixture.manifest.load().document.staff[0].name == "A Coach");
	}
	SECTION("an alumnus")
	{
		open_card(*widget, "alumni-card-0");
		type_into(*widget, "alumni-name-0", "Another Graduate");
		click(*widget, "alumni-save-0");
		CHECK(text_of(*widget, "person-summary")
		        .find("Someone with this name and graduation year is already listed under Alumni.") !=
		      std::string::npos);
		CHECK(find_by_id<Wt::WFormWidget>(*widget, "alumni-name-0")->valueText().toUTF8() == "Another Graduate");
		const auto saved = fixture.manifest.load().document.alumni;
		CHECK(std::ranges::count(saved, std::string{"Another Graduate"}, &alumni_entry::name) == 1);
	}
	SECTION("keeping one's own name and role still saves")
	{
		open_card(*widget, "staff-card-0");
		type_into(*widget, "staff-email-0", "new@example.edu");
		click(*widget, "staff-save-0");
		CHECK(fixture.manifest.load().document.staff[0].email == "new@example.edu");
	}
}

TEST_CASE("a refused delete that is not about who the person is keeps the popup open", "[people_editor][confirm]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-delete-keeps-popup"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	{
		std::ofstream out{fixture.media_root / "manifest.json", std::ios::trunc};
		out << "{ not json";
	}
	confirm_delete(*widget, "staff-delete-0");

	// Closed only once the delete succeeds: the typing is still there.
	CHECK(find_by_id<ui::modal_dialog>(*widget, "person-dialog")->is_open());
	CHECK(text_of(*widget, "person-summary").find("cannot be parsed") != std::string::npos);
}

// ── Alt text per use: a person's photo is described on their row ──────────

TEST_CASE("a person's photo is described on their row, and the words survive a change of name and role",
          "[people_editor][alt_per_use]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-words"};
	fixture.sign_in_as(auth::role::admin);
	auto document = with_photos(fixture);
	document.staff[0].words =
	  media::place_words{.alt_text = "The head coach at the regional", .credit = "A parent", .decorative = false};
	document.alumni[0].words = media::place_words{.alt_text = "", .credit = "", .decorative = true};
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	// Each row has the three fields, filled from the person's own words.
	open_card(*widget, "staff-card-0");
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-photo-0-alt")->valueText().toUTF8() ==
	      "The head coach at the regional");
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-photo-0-credit")->valueText().toUTF8() == "A parent");
	open_card(*widget, "alumni-card-0");
	CHECK(find_by_id<Wt::WCheckBox>(*widget, "alumni-photo-0-decorative")->isChecked());

	open_card(*widget, "staff-card-0");
	type_into(*widget, "staff-name-0", "A Renamed Coach");
	type_into(*widget, "staff-role-0", "Lead mentor");
	click(*widget, "staff-save-0");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.staff.size() == 1);
	CHECK(reloaded.document.staff[0].name == "A Renamed Coach");
	CHECK(reloaded.document.staff[0].words == media::place_words{.alt_text   = "The head coach at the regional",
	                                                             .credit     = "A parent",
	                                                             .decorative = false});
	// The live site's copy, which the staff section draws.
	const auto staff = fixture.media.load_staff(false);
	REQUIRE(staff.size() == 1);
	CHECK(staff[0].words.alt_text == "The head coach at the regional");

	open_card(*widget, "alumni-card-0");
	type_into(*widget, "alumni-note-0", "Now an engineer");
	click(*widget, "alumni-save-0");
	CHECK(fixture.manifest.load().document.alumni[0].words ==
	      media::place_words{.alt_text = "", .credit = "", .decorative = true});
}

TEST_CASE("a person's photo neither described nor Decorative is refused on its row",
          "[people_editor][alt_per_use]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-undescribed"};
	fixture.sign_in_as(auth::role::admin);
	auto document           = with_photos(fixture);
	document.staff[0].words = {};
	REQUIRE(fixture.seed_manifest(document).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	type_into(*widget, "staff-role-0", "Lead mentor");
	click(*widget, "staff-save-0");

	CHECK(text_of(*widget, "person-summary") == "Describe this photo, or tick Decorative.");
	CHECK(text_of(*widget, "staff-photo-0-alt-error") == "Describe this photo, or tick Decorative.");
	CHECK(fixture.manifest.load().on_disk_text == before);

	// Described now, it saves.
	type_into(*widget, "staff-photo-0-alt", "The head coach in the shop");
	click(*widget, "staff-save-0");
	CHECK(fixture.manifest.load().document.staff[0].words.alt_text == "The head coach in the shop");
	CHECK(fixture.manifest.load().document.staff[0].role == "Lead mentor");
}

TEST_CASE("a person with no photo keeps no words, and is never asked for any", "[people_editor][alt_per_use]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-no-photo-words"};
	fixture.sign_in_as(auth::role::admin);
	auto document           = with_one_of_each();
	document.staff[0].words = {};
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	type_into(*widget, "staff-photo-0-alt", "Words for no photo");
	type_into(*widget, "staff-role-0", "Lead mentor");
	click(*widget, "staff-save-0");
	const auto saved = fixture.manifest.load().document.staff.at(0);
	CHECK(saved.role == "Lead mentor");
	CHECK(saved.words == media::place_words{});
}

TEST_CASE("a person's photo changed with its words untouched is refused: words are for the photo they described",
          "[people_editor][alt_per_use]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-change-words"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	for(const auto* const who: {"staff", "alumni"})
	{
		INFO(who);
		const std::string prefix{who};
		open_card(*widget, prefix + "-card-0");
		type_into(*widget, prefix + "-asset-0", "spare.photo");
		click(*widget, prefix + "-save-0");
		CHECK(text_of(*widget, "person-summary") == "Describe this image, or tick Decorative.");
		CHECK(text_of(*widget, prefix + "-photo-0-alt-error") == "Describe this image, or tick Decorative.");
		CHECK(fixture.manifest.load().on_disk_text == before);
	}

	SECTION("new words typed are accepted")
	{
		open_card(*widget, "staff-card-0");
		type_into(*widget, "staff-asset-0", "spare.photo");
		type_into(*widget, "staff-photo-0-alt", "The coach's newer photograph");
		click(*widget, "staff-save-0");
		answer_photo_question(*widget);
		const auto saved = fixture.manifest.load().document.staff.at(0);
		CHECK(saved.asset_key == "spare.photo");
		CHECK(saved.words.alt_text == "The coach's newer photograph");
	}
	SECTION("Decorative ticked is accepted")
	{
		open_card(*widget, "alumni-card-0");
		type_into(*widget, "alumni-asset-0", "spare.photo");
		find_by_id<Wt::WCheckBox>(*widget, "alumni-photo-0-decorative")->setChecked(true);
		click(*widget, "alumni-save-0");
		answer_photo_question(*widget);
		const auto saved = fixture.manifest.load().document.alumni.at(0);
		CHECK(saved.asset_key == "spare.photo");
		CHECK(saved.words.decorative);
	}
	SECTION("a name-only change keeps the photo and its words")
	{
		open_card(*widget, "staff-card-0");
		type_into(*widget, "staff-asset-0", "coach.photo");
		type_into(*widget, "staff-name-0", "A Renamed Coach");
		click(*widget, "staff-save-0");
		const auto saved = fixture.manifest.load().document.staff.at(0);
		CHECK(saved.name == "A Renamed Coach");
		CHECK(saved.words.alt_text == "The head coach at the 2025 regional");
	}
}

TEST_CASE("a changed photo's fields follow the key: blank for a new photo, the row's own words for its own",
          "[people_editor][alt_per_use]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-follow-key"};
	fixture.sign_in_as(auth::role::admin);
	auto document            = with_photos_and_a_spare(fixture);
	document.alumni[0].words = media::place_words{.alt_text = "", .credit = "A parent", .decorative = true};
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	const auto change_key = [&widget](const std::string& id, const std::string& key) {
		type_into(*widget, id, key);
		find_by_id<Wt::WFormWidget>(*widget, id)->changed().emit();
	};

	SECTION("the same words typed again after the change are accepted")
	{
		open_card(*widget, "staff-card-0");
		change_key("staff-asset-0", "spare.photo");
		CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-photo-0-alt")->valueText().empty());
		type_into(*widget, "staff-photo-0-alt", "The head coach at the 2025 regional");
		click(*widget, "staff-save-0");
		answer_photo_question(*widget);
		CHECK(text_of(*widget, "person-summary").empty());
		const auto saved = fixture.manifest.load().document.staff.at(0);
		CHECK(saved.asset_key == "spare.photo");
		CHECK(saved.words.alt_text == "The head coach at the 2025 regional");
	}
	SECTION("a Decorative photo changed and ticked again stays Decorative")
	{
		open_card(*widget, "alumni-card-0");
		change_key("alumni-asset-0", "spare.photo");
		CHECK_FALSE(find_by_id<Wt::WCheckBox>(*widget, "alumni-photo-0-decorative")->isChecked());
		CHECK(find_by_id<Wt::WFormWidget>(*widget, "alumni-photo-0-credit")->valueText().empty());
		find_by_id<Wt::WCheckBox>(*widget, "alumni-photo-0-decorative")->setChecked(true);
		click(*widget, "alumni-save-0");
		answer_photo_question(*widget);
		const auto saved = fixture.manifest.load().document.alumni.at(0);
		CHECK(saved.asset_key == "spare.photo");
		CHECK(saved.words == media::place_words{.alt_text = "", .credit = "", .decorative = true});
	}
	SECTION("the key put back brings back the row's own words")
	{
		open_card(*widget, "alumni-card-0");
		change_key("alumni-asset-0", "spare.photo");
		change_key("alumni-asset-0", "grad.photo");
		CHECK(find_by_id<Wt::WCheckBox>(*widget, "alumni-photo-0-decorative")->isChecked());
		CHECK(find_by_id<Wt::WFormWidget>(*widget, "alumni-photo-0-credit")->valueText().toUTF8() == "A parent");
	}
	SECTION("words the browser emptied, and typed since, are left as they are")
	{
		open_card(*widget, "staff-card-0");
		// part_toggle.js empties the fields before the change is sent; the
		// words typed after are the person's own, the same ones included.
		type_into(*widget, "staff-asset-0", "spare.photo");
		type_into(*widget, "staff-photo-0-alt", "");
		find_by_id<Wt::WFormWidget>(*widget, "staff-asset-0")->changed().emit();
		type_into(*widget, "staff-photo-0-alt", "The head coach at the 2025 regional");
		click(*widget, "staff-save-0");
		CHECK(fixture.manifest.load().document.staff.at(0).words.alt_text == "The head coach at the 2025 regional");
	}
	SECTION("the key field names the fields the browser empties, and the key they were drawn for")
	{
		open_card(*widget, "staff-card-0");
		auto* const key = find_by_id<Wt::WFormWidget>(*widget, "staff-asset-0");
		CHECK(key->attributeValue("data-key-clears") ==
		      "staff-photo-0-alt staff-photo-0-credit staff-photo-0-decorative");
		CHECK(key->attributeValue("data-drawn-key") == "coach.photo");
	}
	SECTION("a pick, like a typed key, empties words typed before it")
	{
		open_card(*widget, "staff-card-0");
		// A typed key's words are emptied by the browser; a pick's by the
		// server, whatever the fields held.
		type_into(*widget, "staff-photo-0-alt", "Typed before choosing");
		change_key("staff-asset-0", "spare.photo");
		CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-photo-0-alt")->valueText().empty());
	}
	SECTION("the key the fields were drawn for follows every change the server makes")
	{
		open_card(*widget, "alumni-card-0");
		auto* const key = find_by_id<Wt::WFormWidget>(*widget, "alumni-asset-0");
		change_key("alumni-asset-0", "spare.photo");
		CHECK(key->attributeValue("data-drawn-key") == "spare.photo");
		change_key("alumni-asset-0", "grad.photo");
		CHECK(key->attributeValue("data-drawn-key") == "grad.photo");
		change_key("alumni-asset-0", "");
		CHECK(key->attributeValue("data-drawn-key").empty());
	}
	SECTION("an untouched change is refused with the image's sentence")
	{
		open_card(*widget, "staff-card-0");
		change_key("staff-asset-0", "spare.photo");
		click(*widget, "staff-save-0");
		CHECK(text_of(*widget, "staff-photo-0-alt-error") == "Describe this image, or tick Decorative.");
		CHECK(fixture.manifest.load().document.staff.at(0).asset_key == "coach.photo");
	}
}

TEST_CASE(
  "without JavaScript a changed photo's untouched words are cleared, and the next save is the person's own",
  "[people_editor][alt_per_use]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-change-nojs"};
	fixture.sign_in_as(auth::role::admin);
	auto document            = with_photos_and_a_spare(fixture);
	document.alumni[0].words = media::place_words{.alt_text = "", .credit = "", .decorative = true};
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	// No changed(): a plain form post carries the key and the old words.
	open_card(*widget, "staff-card-0");
	type_into(*widget, "staff-asset-0", "spare.photo");
	click(*widget, "staff-save-0");
	CHECK(text_of(*widget, "staff-photo-0-alt-error") == "Describe this image, or tick Decorative.");
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-photo-0-alt")->valueText().empty());
	// The same words typed again are the person's choice now.
	type_into(*widget, "staff-photo-0-alt", "The head coach at the 2025 regional");
	click(*widget, "staff-save-0");
	answer_photo_question(*widget);
	auto saved = fixture.manifest.load().document;
	CHECK(saved.staff.at(0).asset_key == "spare.photo");
	CHECK(saved.staff.at(0).words.alt_text == "The head coach at the 2025 regional");

	widget = admin::make_people_editor(ctx);
	open_card(*widget, "alumni-card-0");
	type_into(*widget, "alumni-asset-0", "spare.photo");
	click(*widget, "alumni-save-0");
	CHECK(text_of(*widget, "alumni-photo-0-alt-error") == "Describe this image, or tick Decorative.");
	CHECK_FALSE(find_by_id<Wt::WCheckBox>(*widget, "alumni-photo-0-decorative")->isChecked());
	find_by_id<Wt::WCheckBox>(*widget, "alumni-photo-0-decorative")->setChecked(true);
	click(*widget, "alumni-save-0");
	answer_photo_question(*widget);
	saved = fixture.manifest.load().document;
	CHECK(saved.alumni.at(0).asset_key == "spare.photo");
	CHECK(saved.alumni.at(0).words.decorative);
}

TEST_CASE("a row with no photo hides its words' fields until a key is given", "[people_editor][alt_per_use]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-no-photo-hidden"};
	fixture.sign_in_as(auth::role::admin);
	auto document = with_photos(fixture);
	document.staff[0].asset_key.clear();
	document.staff[0].words = {};
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-photo-0-placement")->isHidden());
	open_card(*widget, "alumni-card-0");
	CHECK_FALSE(find_by_id<Wt::WWidget>(*widget, "alumni-photo-0-placement")->isHidden());

	open_card(*widget, "staff-card-0");
	auto* const box = find_by_id<Wt::WWidget>(*widget, "staff-photo-0-placement");
	REQUIRE(box != nullptr);
	CHECK(box->isHidden());
	auto* const key = find_by_id<Wt::WFormWidget>(*widget, "staff-asset-0");
	key->setValueText("coach.photo");
	key->changed().emit();
	CHECK_FALSE(box->isHidden());
	type_into(*widget, "staff-photo-0-alt", "Typed then dropped");
	key->setValueText("");
	key->changed().emit();
	CHECK(box->isHidden());
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-photo-0-alt")->valueText().empty());

	// Without JavaScript a key typed into the row shows the fields with the
	// refusal, so the words can be given.
	key->setValueText("coach.photo");
	click(*widget, "staff-save-0");
	CHECK(text_of(*widget, "staff-photo-0-alt-error") == "Describe this image, or tick Decorative.");
	CHECK_FALSE(find_by_id<Wt::WWidget>(*widget, "staff-photo-0-placement")->isHidden());
}

TEST_CASE("a person's photo whose key the image list lacks needs no words", "[people_editor][alt_per_use]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-missing-key"};
	fixture.sign_in_as(auth::role::admin);
	auto document           = with_one_of_each();
	document.staff[0].words = {};
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	type_into(*widget, "staff-asset-0", "no.such.photo");
	click(*widget, "staff-save-0");
	CHECK(text_of(*widget, "person-summary").empty());
	const auto saved = fixture.manifest.load().document.staff.at(0);
	CHECK(saved.asset_key == "no.such.photo");
	CHECK(saved.words == media::place_words{});
}

// ── Adding a coach or an alumnus ─────────────────────────────────────────────

TEST_CASE("people add: a coach with only a name is added unpublished at the end of Staff", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-coach"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-add");
	REQUIRE(find_by_id<ui::modal_dialog>(*widget, "staff-add-dialog")->is_open());
	type_into(*widget, "staff-add-name", "Dana Coach");
	click(*widget, "staff-add-save");

	const auto doc = fixture.manifest.load().document;
	REQUIRE(doc.staff.size() == 4);
	CHECK(doc.staff[3].name == "Dana Coach");
	CHECK_FALSE(doc.staff[3].published);
	CHECK(doc.staff[3].ordinal == 4);
	CHECK(doc.staff[3].role.empty());
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "staff-add-dialog")->is_open());
	CHECK(test_support::toast_said() == "Added Dana Coach. They are not on the site until you publish them.");
	open_card(*widget, "staff-card-3");
	CHECK(find_by_id<ui::form_switch>(*widget, "staff-on-site-3") != nullptr);
	CHECK(
	  std::ranges::none_of(fixture.media.load_staff(true), [](const auto& s) { return s.name == "Dana Coach"; }));
	CHECK(
	  std::ranges::any_of(fixture.media.load_staff(false), [](const auto& s) { return s.name == "Dana Coach"; }));
	CHECK(fixture.revisions.recent(50).empty());
}

TEST_CASE("people add: a blank name is refused on the Name field and writes nothing", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-blank"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-add");
	type_into(*widget, "staff-add-name", "   ");
	type_into(*widget, "staff-add-role", "Mentor");
	click(*widget, "staff-add-save");

	CHECK(text_of(*widget, "staff-add-name-error") == "A name is required.");
	CHECK(text_of(*widget, "staff-add-summary") == "Not added: a name is required.");
	CHECK(fixture.manifest.load().on_disk_text == before);
	CHECK(find_by_id<ui::modal_dialog>(*widget, "staff-add-dialog")->is_open());
	// The typing is kept.
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-add-role")->valueText() == "Mentor");
}

TEST_CASE("people add: a coach already listed by name and role is refused", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-duplicate"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-add");
	type_into(*widget, "staff-add-name", "Alice Coach");
	type_into(*widget, "staff-add-role", "Head coach");
	click(*widget, "staff-add-save");

	CHECK(text_of(*widget, "staff-add-name-error") ==
	      "Someone with this name and role is already listed under Staff.");
	CHECK(fixture.manifest.load().on_disk_text == before);
	CHECK(find_by_id<ui::modal_dialog>(*widget, "staff-add-dialog")->is_open());
}

TEST_CASE("people add: a listed photo with no words is refused, and added once described", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-photo"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-add");
	type_into(*widget, "staff-add-name", "Dana Coach");
	type_into(*widget, "staff-add-asset", "coach.photo");
	find_by_id<Wt::WFormWidget>(*widget, "staff-add-asset")->changed().emit();
	click(*widget, "staff-add-save");

	CHECK(text_of(*widget, "staff-add-photo-alt-error") == "Describe this image, or tick Decorative.");
	CHECK(text_of(*widget, "staff-add-summary") == "Describe this image, or tick Decorative.");
	CHECK(fixture.manifest.load().on_disk_text == before);

	type_into(*widget, "staff-add-photo-alt", "A coach in the shop");
	click(*widget, "staff-add-save");
	const auto doc = fixture.manifest.load().document;
	CHECK(doc.staff.back().name == "Dana Coach");
	CHECK(doc.staff.back().asset_key == "coach.photo");
	CHECK(doc.staff.back().words.alt_text == "A coach in the shop");
}

TEST_CASE("people add: a photo key the image list lacks needs no words", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-missing-key"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-add");
	type_into(*widget, "staff-add-name", "Dana Coach");
	type_into(*widget, "staff-add-asset", "nothing.here");
	click(*widget, "staff-add-save");

	const auto doc = fixture.manifest.load().document;
	REQUIRE(doc.staff.size() == 4);
	CHECK(doc.staff.back().asset_key == "nothing.here");
	CHECK(doc.staff.back().words == media::place_words{});
}

TEST_CASE("people add: each open starts empty", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-reopen"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-add");
	type_into(*widget, "staff-add-name", "Half Typed");
	close_dialog_in_browser(*widget, "staff-add-dialog");
	click(*widget, "staff-add");
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-add-name")->valueText().empty());
}

TEST_CASE("people add: a demotion between the render and the press adds nobody", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-demotion"};
	const auto     editor_id = fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "staff-add");
	type_into(*widget, "staff-add-name", "Dana Coach");
	fixture.demote(editor_id, auth::role::student);
	click(*widget, "staff-add-save");

	CHECK(fixture.manifest.load().on_disk_text == before);
	CHECK(text_of(*widget, "staff-add-summary").find("access changed") != std::string::npos);
}

TEST_CASE("people add: the Add control sits after the last staff card", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-place"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	const auto add = html.find("id=\"staff-add\"");
	REQUIRE(add != std::string::npos);
	CHECK(add > html.find("id=\"staff-card-2\""));
	CHECK(add < html.find("id=\"people-alumni-heading\""));
}

namespace
{
	// Alumni kept newest first, as the fixture's own list is: 2020, 2019, 2018.
	media::manifest_document with_three_alumni_newest_first()
	{
		auto document = with_three_alumni();
		std::ranges::reverse(document.alumni);
		return document;
	}

	std::vector<std::string> alumni_names(const media::manifest_document& document)
	{
		std::vector<std::string> names;
		for(const auto& person: document.alumni)
		{
			names.push_back(person.name);
		}
		return names;
	}

	void add_alumnus(Wt::WWidget& root, const std::string& name, const std::string& year)
	{
		click(root, "alumni-add");
		REQUIRE(find_by_id<ui::modal_dialog>(root, "alumni-add-dialog")->is_open());
		type_into(root, "alumni-add-name", name);
		type_into(root, "alumni-add-year", year);
		click(root, "alumni-add-save");
	}
} // namespace

TEST_CASE("people add: an alumnus lands in graduation-year order", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-alumni-order"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_alumni_newest_first()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	add_alumnus(*widget, "Mid Grad", "2019");
	auto doc = fixture.manifest.load().document;
	CHECK(alumni_names(doc) == std::vector<std::string>{"Grad Three", "Grad Two", "Mid Grad", "Grad One"});
	CHECK_FALSE(doc.alumni[2].published);
	CHECK(test_support::toast_said() == "Added Mid Grad. They are not on the site until you publish them.");
	open_card(*widget, "alumni-card-2");
	CHECK(find_by_id<ui::form_switch>(*widget, "alumni-on-site-2") != nullptr);
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "alumni-add-dialog")->is_open());

	add_alumnus(*widget, "New Grad", "2024");
	doc = fixture.manifest.load().document;
	CHECK(doc.alumni.front().name == "New Grad");

	add_alumnus(*widget, "No Year", "");
	doc = fixture.manifest.load().document;
	CHECK(doc.alumni.back().name == "No Year");
	CHECK(doc.alumni.back().grad_year == 0);
	CHECK(fixture.revisions.recent(50).empty());
}

TEST_CASE("people add: a graduation year that is not a number is refused", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-alumni-year"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_alumni()).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	for(const auto* const typed: {"twenty", "20199", "1850"})
	{
		CAPTURE(typed);
		add_alumnus(*widget, "Year Grad", typed);
		CHECK(text_of(*widget, "alumni-add-year-error") == "Enter the graduation year as a number, like 2024.");
		CHECK(text_of(*widget, "alumni-add-summary") == "Enter the graduation year as a number, like 2024.");
		CHECK(fixture.manifest.load().on_disk_text == before);
		close_dialog_in_browser(*widget, "alumni-add-dialog");
	}
}

TEST_CASE("people add: an alumnus already listed by name and year is refused", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-alumni-duplicate"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_alumni()).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	add_alumnus(*widget, "Grad Two", "2019");
	CHECK(text_of(*widget, "alumni-add-name-error") ==
	      "Someone with this name and graduation year is already listed under Alumni.");
	CHECK(fixture.manifest.load().on_disk_text == before);
}

TEST_CASE("people add: every alumnus field is kept", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-alumni-fields"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_alumni()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "alumni-add");
	// A new alumnus has no year until one is typed.
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "alumni-add-year")->valueText().empty());
	type_into(*widget, "alumni-add-name", "Field Grad");
	type_into(*widget, "alumni-add-year", "2021");
	type_into(*widget, "alumni-add-role", "Driver");
	type_into(*widget, "alumni-add-note", "Studying engineering");
	click(*widget, "alumni-add-save");

	const auto doc   = fixture.manifest.load().document;
	const auto found = std::ranges::find_if(doc.alumni, [](const auto& a) { return a.name == "Field Grad"; });
	REQUIRE(found != doc.alumni.end());
	CHECK(found->grad_year == 2021);
	CHECK(found->team_role == "Driver");
	CHECK(found->note == "Studying engineering");
	CHECK(found->asset_key.empty());
	CHECK_FALSE(found->published);
}

TEST_CASE("people add: without JavaScript the Add pages add the same way", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-page"};
	fixture.sign_in_as(auth::role::admin);
	auto document   = with_three_staff();
	document.alumni = with_three_alumni_newest_first().alumni;
	REQUIRE(fixture.seed_manifest(document).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	std::string carried;
	std::string carried_focus;
	auto        ctx  = fixture.context();
	ctx.carry_notice = [&](admin::carried_notice notice) {
		carried       = std::move(notice.text);
		carried_focus = std::move(notice.focus_id);
	};

	{
		auto widget = admin::make_people_editor(ctx, admin::people_view::add_staff);
		REQUIRE(widget != nullptr);
		CHECK(find_by_id<Wt::WWidget>(*widget, "staff-form-0") == nullptr);
		CHECK(find_by_id<Wt::WWidget>(*widget, "people-add-back") != nullptr);
		CHECK(find_by_id<Wt::WWidget>(*widget, "staff-add-cancel") == nullptr);

		click(*widget, "staff-add-save");
		CHECK(text_of(*widget, "people-editor-summary") == "Not added: a name is required.");
		CHECK(text_of(*widget, "staff-add-name-error") == "A name is required.");
		CHECK(fixture.manifest.load().on_disk_text == before);
		CHECK(carried.empty());

		type_into(*widget, "staff-add-name", "Page Coach");
		click(*widget, "staff-add-save");
		const auto doc = fixture.manifest.load().document;
		REQUIRE(doc.staff.size() == 4);
		CHECK(doc.staff.back().name == "Page Coach");
		CHECK_FALSE(doc.staff.back().published);
		CHECK(doc.staff.back().ordinal == 4);
		// The list says it once the page has gone back to it.
		CHECK(carried == "Added Page Coach. They are not on the site until you publish them.");
		CHECK(carried_focus == "staff-card-3");
	}
	{
		auto widget = admin::make_people_editor(ctx, admin::people_view::add_alumni);
		REQUIRE(widget != nullptr);
		type_into(*widget, "alumni-add-name", "Page Grad");
		type_into(*widget, "alumni-add-year", "2019");
		click(*widget, "alumni-add-save");
		const auto doc = fixture.manifest.load().document;
		CHECK(alumni_names(doc) == std::vector<std::string>{"Grad Three", "Grad Two", "Page Grad", "Grad One"});
		CHECK(carried_focus == "alumni-card-2");
	}
}

TEST_CASE("people: a note carried back from a person's page stays in place on the list", "[people_editor]")
{
	// A Save on a person's page without JavaScript returns to the list: the
	// confirmation is a toast there, and what the Save could not do (a photo
	// kept) is kept in the screen's note rather than fading with it.
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-carried-note"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx           = fixture.context();
	ctx.carried_notice = "Saved.";
	ctx.carried_focus  = "people-staff-heading";
	ctx.carried_note   = "Their previous photo was kept because a draft uses it: Draft of the Title frc page.";
	auto widget        = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	CHECK(test_support::toast_said() == "Saved.");
	CHECK(kept_note(*widget) == ctx.carried_note);
}

TEST_CASE("people add: the list says what a page without JavaScript added", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-carried"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx           = fixture.context();
	ctx.carried_notice = "Added Carol Mentor. They are not on the site until you publish them.";
	ctx.carried_focus  = "staff-card-2";
	auto widget        = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	CHECK(test_support::toast_said() == ctx.carried_notice);
	// Plain HTML: the browser focuses the new person's card on load.
	const auto html = render(*widget);
	const auto at   = html.find("id=\"staff-card-2\"");
	REQUIRE(at != std::string::npos);
	const auto tag = html.substr(html.rfind('<', at), html.find('>', at) - html.rfind('<', at));
	CHECK(tag.find("autofocus") != std::string::npos);
}

TEST_CASE("people add: the Add control is a link to its page without JavaScript", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-links"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	const auto staff = html.find("id=\"staff-add\"");
	REQUIRE(staff != std::string::npos);
	const auto staff_tag = html.substr(html.rfind('<', staff), html.find('>', staff) - html.rfind('<', staff));
	CHECK(staff_tag.starts_with("<a"));
	CHECK(staff_tag.find("admin/media/people/staff/new\"") != std::string::npos);
	const auto alumni = html.find("id=\"alumni-add\"");
	REQUIRE(alumni != std::string::npos);
	const auto alumni_tag = html.substr(html.rfind('<', alumni), html.find('>', alumni) - html.rfind('<', alumni));
	CHECK(alumni_tag.find("admin/media/people/alumni/new\"") != std::string::npos);
}

TEST_CASE("people add: a graduation year is a text field, so what was typed reaches the server",
          "[people_editor][add]")
{
	// type=number posts "" for anything the browser cannot read, which the
	// server would take as no year at all.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-year-text"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_alumni()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	for(const auto* const id: {"alumni-add-year", "alumni-year-0"})
	{
		CAPTURE(id);
		// The Add form's year, then a person's own in their popup.
		if(std::string_view{id} == "alumni-add-year")
		{
			click(*widget, "alumni-add");
		}
		else
		{
			close_dialog_in_browser(*widget, "alumni-add-dialog");
			open_card(*widget, "alumni-card-0");
		}
		auto* const field = find_by_id<Wt::WFormWidget>(*widget, id);
		REQUIRE(field != nullptr);
		const auto html = render(*widget);
		const auto at   = html.find(std::string{"id=\""} + id + "\"");
		REQUIRE(at != std::string::npos);
		const auto tag = html.substr(html.rfind('<', at), html.find('>', at) - html.rfind('<', at));
		CHECK(tag.find("type=\"number\"") == std::string::npos);
		CHECK(tag.find("inputmode=\"numeric\"") != std::string::npos);
	}
}

TEST_CASE("a row's graduation year that is not a number is refused, not ignored", "[people_editor]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-row-year"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_alumni()).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "alumni-card-0");
	type_into(*widget, "alumni-year-0", "twenty");
	click(*widget, "alumni-save-0");
	CHECK(text_of(*widget, "alumni-year-0-error") == "Enter the graduation year as a number, like 2024.");
	CHECK(text_of(*widget, "person-summary") == "Enter the graduation year as a number, like 2024.");
	CHECK(fixture.manifest.load().on_disk_text == before);

	type_into(*widget, "alumni-year-0", "2017");
	click(*widget, "alumni-save-0");
	// Grouped by year once saved: 2017 is now the last group.
	const auto doc = fixture.manifest.load().document;
	CHECK(doc.alumni.back().name == "Grad One");
	CHECK(doc.alumni.back().grad_year == 2017);
}

TEST_CASE("people add: without JavaScript a duplicate keeps the typing and marks the name", "[people_editor][add]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-add-page-duplicate"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::add_staff);
	REQUIRE(widget != nullptr);

	type_into(*widget, "staff-add-name", "Alice Coach");
	type_into(*widget, "staff-add-role", "Head coach");
	type_into(*widget, "staff-add-email", "alice.again@example.edu");
	click(*widget, "staff-add-save");

	CHECK(text_of(*widget, "staff-add-name-error") ==
	      "Someone with this name and role is already listed under Staff.");
	CHECK(text_of(*widget, "people-editor-summary") ==
	      "Someone with this name and role is already listed under Staff.");
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-add-name")->valueText() == "Alice Coach");
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-add-email")->valueText() == "alice.again@example.edu");
	CHECK(fixture.manifest.load().on_disk_text == before);
}

TEST_CASE("a row with no graduation year shows it blank and saves", "[people_editor]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-row-no-year"};
	fixture.sign_in_as(auth::role::admin);
	auto document                = with_three_alumni();
	document.alumni[0].grad_year = 0;
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "alumni-card-0");
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "alumni-year-0")->valueText().empty());
	type_into(*widget, "alumni-note-0", "A new note");
	click(*widget, "alumni-save-0");
	CHECK(text_of(*widget, "person-summary").empty());
	// No year is drawn and stored last once the array is grouped.
	const auto doc = fixture.manifest.load().document;
	CHECK(doc.alumni.back().name == "Grad One");
	CHECK(doc.alumni.back().note == "A new note");
	CHECK(doc.alumni.back().grad_year == 0);
}

TEST_CASE("staff rows are drawn by ordinal, not array order", "[people_editor][people_order]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-staff-order"};
	fixture.sign_in_as(auth::role::admin);
	auto document             = with_three_staff();
	document.staff[0].ordinal = 4; // Alice drawn last
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	const auto alice = html.find("Alice Coach");
	const auto bob   = html.find("Bob Mentor");
	const auto carol = html.find("Carol Mentor");
	REQUIRE(alice != std::string::npos);
	CHECK(bob < carol);
	CHECK(carol < alice);
}

TEST_CASE("alumni rows are drawn grouped by year, newest first, in array order within a year",
          "[people_editor][people_order]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-alumni-order"};
	fixture.sign_in_as(auth::role::admin);
	auto document = with_three_alumni(); // 2018, 2019, 2020
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	const auto one   = html.find("Grad One");
	const auto two   = html.find("Grad Two");
	const auto three = html.find("Grad Three");
	REQUIRE(one != std::string::npos);
	CHECK(three < two);
	CHECK(two < one);
}

// ── The person page (no JavaScript) ───────────────────────────────────────

namespace
{
	// 2020: Grad Three; 2019: Grad Two, Grad Two B, Grad Two C; 2018: Grad One.
	media::manifest_document with_a_crowded_year()
	{
		auto         document = with_three_alumni_newest_first();
		const auto   at       = document.alumni.begin() + 2;
		alumni_entry b;
		b.name         = "Grad Two B";
		b.grad_year    = 2019;
		b.published    = true;
		alumni_entry c = b;
		c.name         = "Grad Two C";
		document.alumni.insert(at, {b, c});
		return document;
	}

	std::vector<int> staff_ordinals(const media::manifest_document& document)
	{
		std::vector<int> ordinals;
		for(const auto& person: document.staff)
		{
			ordinals.push_back(person.ordinal);
		}
		return ordinals;
	}

	std::string value_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const control = find_by_id<Wt::WFormWidget>(root, id);
		return control == nullptr ? std::string{} : control->valueText().toUTF8();
	}
} // namespace

TEST_CASE("a coach's page holds only their fields, their position and Back to people",
          "[people_editor][person_page]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-page"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::staff_person, 1);
	REQUIRE(widget != nullptr);

	CHECK(text_of(*widget, "person-heading") == "Bob Mentor");
	CHECK(value_of(*widget, "staff-name-1") == "Bob Mentor");
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-name-0") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-name-2") == nullptr);
	CHECK(text_of(*widget, "person-position") == "Position 2 of 3 \xE2\x80\x94 after \xE2\x80\x9C"
	                                             "Alice Coach\xE2\x80\x9D, before \xE2\x80\x9C"
	                                             "Carol Mentor\xE2\x80\x9D");
	for(const auto* id: {"person-first", "person-earlier", "person-later", "person-last", "staff-save-1",
	                     "staff-unpublish-1", "staff-delete-1"})
	{
		INFO(id);
		CHECK(find_by_id<Wt::WPushButton>(*widget, id) != nullptr);
	}
	CHECK(find_by_id<Wt::WWidget>(*widget, "person-back") != nullptr);
	// Labels are plain: the page is one person's.
	CHECK(render(*widget).find("for staff row") == std::string::npos);
}

TEST_CASE("the first coach's page cannot move earlier", "[people_editor][person_page]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-page-first"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::staff_person, 0);
	REQUIRE(widget != nullptr);
	CHECK_FALSE(find_by_id<Wt::WPushButton>(*widget, "person-first")->isEnabled());
	CHECK_FALSE(find_by_id<Wt::WPushButton>(*widget, "person-earlier")->isEnabled());
	CHECK(find_by_id<Wt::WPushButton>(*widget, "person-later")->isEnabled());
	CHECK(find_by_id<Wt::WPushButton>(*widget, "person-last")->isEnabled());
}

TEST_CASE("a person index past the end is the 404", "[people_editor][person_page]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-page-404"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx = fixture.context();
	CHECK(admin::make_people_editor(ctx, admin::people_view::staff_person, 3) == nullptr);
	CHECK(admin::make_people_editor(ctx, admin::people_view::alumni_person, 0) == nullptr);
	CHECK(admin::make_people_editor(ctx, admin::people_view::staff_person, 2) != nullptr);
}

TEST_CASE("the staff form asks no Order", "[people_editor][person_page]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-no-order"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::staff_person, 1);
	REQUIRE(widget != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-ordinal-1") == nullptr);
	CHECK(render(*widget).find(">Order<") == std::string::npos);

	// A Save keeps the stored order.
	type_into(*widget, "staff-role-1", "Lead mentor");
	click(*widget, "staff-save-1");
	const auto doc = fixture.manifest.load().document;
	CHECK(doc.staff[1].role == "Lead mentor");
	CHECK(staff_ordinals(doc) == std::vector<int>{1, 2, 3});
}

TEST_CASE("Move earlier on a coach's page renumbers the staff", "[people_editor][person_page]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-move-staff"};
	fixture.sign_in_as(auth::role::admin);
	auto document             = with_three_staff();
	document.staff[0].ordinal = 5; // drawn: Bob, Carol, Alice; sparse
	document.staff[1].ordinal = 1;
	document.staff[2].ordinal = 3;
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::staff_person, 2); // Carol, 2 of 3
	REQUIRE(widget != nullptr);
	click(*widget, "person-earlier");

	const auto doc = fixture.manifest.load().document;
	// Carol first, then Bob, then Alice; the array untouched.
	CHECK(doc.staff[0].name == "Alice Coach");
	CHECK(staff_ordinals(doc) == std::vector<int>{3, 2, 1});
	CHECK(test_support::toast_said() == "Position 1 of 3.");
	CHECK(text_of(*widget, "person-position") == "Position 1 of 3 \xE2\x80\x94 first, before \xE2\x80\x9C"
	                                             "Bob Mentor\xE2\x80\x9D");

	click(*widget, "person-last");
	CHECK(staff_ordinals(fixture.manifest.load().document) == std::vector<int>{2, 1, 3});
	CHECK(test_support::toast_said() == "Position 3 of 3.");
}

TEST_CASE("Move later on an alumnus's page stays within their year", "[people_editor][person_page]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-move-alumni"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_a_crowded_year()).ok);

	std::string carried;
	std::string carried_focus;
	auto        ctx  = fixture.context();
	ctx.carry_notice = [&](admin::carried_notice notice) {
		carried       = std::move(notice.text);
		carried_focus = std::move(notice.focus_id);
	};
	auto widget = admin::make_people_editor(ctx, admin::people_view::alumni_person, 1); // Grad Two, 1 of 3 in 2019
	REQUIRE(widget != nullptr);
	CHECK(text_of(*widget, "person-position") ==
	      "Position 1 of 3 in Class of 2019 \xE2\x80\x94 first, before \xE2\x80\x9C"
	      "Grad Two B\xE2\x80\x9D");

	click(*widget, "person-last");
	CHECK(alumni_names(fixture.manifest.load().document) ==
	      std::vector<std::string>{"Grad Three", "Grad Two B", "Grad Two C", "Grad Two", "Grad One"});
	// Their index changed: the page goes to their new address and says where.
	CHECK(carried == "Position 3 of 3.");
	CHECK(Wt::WApplication::instance()->internalPath() == "/admin/media/people/alumni/3");

	// Last again goes nowhere: the last of their year stays before 2018.
	auto again = admin::make_people_editor(ctx, admin::people_view::alumni_person, 3);
	REQUIRE(again != nullptr);
	CHECK_FALSE(find_by_id<Wt::WPushButton>(*again, "person-last")->isEnabled());
	CHECK_FALSE(find_by_id<Wt::WPushButton>(*again, "person-later")->isEnabled());
}

TEST_CASE("a changed year on an alumnus's page moves them last in the new year", "[people_editor][person_page]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-year"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_a_crowded_year()).ok);

	std::string carried;
	auto        ctx  = fixture.context();
	ctx.carry_notice = [&](admin::carried_notice notice) { carried = std::move(notice.text); };
	auto widget      = admin::make_people_editor(ctx, admin::people_view::alumni_person, 4); // Grad One, 2018
	REQUIRE(widget != nullptr);
	type_into(*widget, "alumni-year-4", "2019");
	click(*widget, "alumni-save-4");

	CHECK(alumni_names(fixture.manifest.load().document) ==
	      std::vector<std::string>{"Grad Three", "Grad Two", "Grad Two B", "Grad Two C", "Grad One"});
	// Same index, as it happens: the page stays, and says it saved.
	CHECK(test_support::toast_said() == "Saved.");

	// Grad Three (index 0) into 2019: last of 2019 (Grad One now among
	// them), index 4.
	auto three = admin::make_people_editor(ctx, admin::people_view::alumni_person, 0);
	REQUIRE(three != nullptr);
	type_into(*three, "alumni-year-0", "2019");
	click(*three, "alumni-save-0");
	CHECK(alumni_names(fixture.manifest.load().document) ==
	      std::vector<std::string>{"Grad Two", "Grad Two B", "Grad Two C", "Grad One", "Grad Three"});
	CHECK(carried == "Saved.");
	CHECK(Wt::WApplication::instance()->internalPath() == "/admin/media/people/alumni/4");
}

TEST_CASE("a post whose index now holds someone else changes nothing and says the list changed",
          "[people_editor][person_page]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-stale"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::staff_person, 1); // Bob
	REQUIRE(widget != nullptr);

	// Another tab adds someone before Bob in the array.
	auto        changed = fixture.manifest.load().document;
	staff_entry dana;
	dana.name    = "Dana New";
	dana.role    = "Mentor";
	dana.ordinal = 4;
	changed.staff.insert(changed.staff.begin(), dana);
	REQUIRE(fixture.seed_manifest(changed).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	click(*widget, "person-later");
	CHECK(fixture.manifest.load().on_disk_text == before);
	CHECK(text_of(*widget, "people-editor-summary") == "This list changed since the page was opened.");
	CHECK(find_by_id<Wt::WWidget>(*widget, "person-back") != nullptr);
	// The form is gone: it was for someone no longer there.
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-save-1") == nullptr);
}

TEST_CASE("a Save on a page whose index now holds someone else changes nothing", "[people_editor][person_page]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-stale-save"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_alumni()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::alumni_person, 0);
	REQUIRE(widget != nullptr);

	auto changed = fixture.manifest.load().document;
	changed.alumni.erase(changed.alumni.begin());
	REQUIRE(fixture.seed_manifest(changed).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	type_into(*widget, "alumni-note-0", "Overwritten");
	click(*widget, "alumni-save-0");
	CHECK(fixture.manifest.load().on_disk_text == before);
	CHECK(text_of(*widget, "people-editor-summary") == "This list changed since the page was opened.");
}

TEST_CASE("a move on an ambiguous alumnus is refused with the ambiguity message", "[people_editor][person_page]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-ambiguous"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_duplicate_alumni_identity()).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::alumni_person, 1); // Jane, 2019
	REQUIRE(widget != nullptr);
	click(*widget, "person-earlier");
	CHECK(fixture.manifest.load().on_disk_text == before);
	CHECK(text_of(*widget, "people-editor-summary").find("Two alumni entries share this name and graduation year") !=
	      std::string::npos);
}

TEST_CASE("a demotion between render and a move moves nobody", "[people_editor][person_page]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-demoted"};
	const auto     editor_id = fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::staff_person, 1);
	REQUIRE(widget != nullptr);
	fixture.demote(editor_id, auth::role::student);
	click(*widget, "person-first");
	CHECK(fixture.manifest.load().on_disk_text == before);
	CHECK(text_of(*widget, "people-editor-summary").find("access changed") != std::string::npos);
}

TEST_CASE("Delete on a person's page is asked in place, then goes back to people", "[people_editor][person_page]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-delete"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	std::string carried;
	std::string carried_focus;
	auto        ctx  = fixture.context();
	ctx.carry_notice = [&](admin::carried_notice notice) {
		carried       = std::move(notice.text);
		carried_focus = std::move(notice.focus_id);
	};
	auto widget = admin::make_people_editor(ctx, admin::people_view::staff_person, 1);
	REQUIRE(widget != nullptr);
	click(*widget, "staff-delete-1");
	REQUIRE(find_by_id<Wt::WPushButton>(*widget, "staff-delete-confirm-1-action") != nullptr);
	CHECK(fixture.manifest.load().document.staff.size() == 3);
	click(*widget, "staff-delete-confirm-1-action");
	CHECK(fixture.manifest.load().document.staff.size() == 2);
	CHECK(carried == "Removed. Their details are gone from the site and from every backup.");
	CHECK(carried_focus == "people-staff-heading");
	CHECK(Wt::WApplication::instance()->internalPath() == "/admin/media/people");
}

TEST_CASE("any alumni write leaves the array grouped", "[people_editor][people_order]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"person-grouped"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_alumni()).ok); // 2018, 2019, 2020: out of order

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx, admin::people_view::alumni_person, 1); // Grad Two
	REQUIRE(widget != nullptr);
	flip(*widget, "alumni-on-site-1", false);
	const auto doc = fixture.manifest.load().document;
	CHECK(alumni_names(doc) == std::vector<std::string>{"Grad Three", "Grad Two", "Grad One"});
	CHECK_FALSE(doc.alumni[1].published);
}

// ── Cards and the person popup ────────────────────────────────────────────

namespace
{
	std::string attribute_of(Wt::WWidget& root, const std::string& id, const std::string& name)
	{
		auto* const widget = find_by_id<Wt::WWebWidget>(root, id);
		return widget == nullptr ? std::string{} : widget->attributeValue(name).toUTF8();
	}

	bool person_popup_open(Wt::WWidget& root)
	{
		auto* const dialog = find_by_id<ui::modal_dialog>(root, "person-dialog");
		return dialog != nullptr && dialog->is_open();
	}
} // namespace

TEST_CASE("the people screen draws a card per person and no fields", "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards"};
	fixture.sign_in_as(auth::role::admin);
	auto document   = with_three_staff();
	document.alumni = with_three_alumni().alumni;
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	for(const auto* id:
	    {"staff-card-0", "staff-card-1", "staff-card-2", "alumni-card-0", "alumni-card-1", "alumni-card-2"})
	{
		INFO(id);
		CHECK(find_by_id<Wt::WWidget>(*widget, id) != nullptr);
	}
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-name-0") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "alumni-save-0") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "people-staff-grid") != nullptr);
	CHECK_FALSE(person_popup_open(*widget));
}

TEST_CASE("a card without a photo, or whose key names nothing, draws the person placeholder",
          "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-placeholder"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/coach.jpg");
	auto        document = with_three_staff();
	asset_entry asset;
	asset.key  = "coach.photo";
	asset.path = "img/coach.jpg";
	document.assets.push_back(asset);
	document.staff[0].asset_key      = "coach.photo";
	document.staff[0].words.alt_text = "Alice at the regional";
	document.staff[1].asset_key      = "names.nothing";
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto card = [&](const std::string& id) {
		auto* const w = find_by_id<Wt::WWidget>(*widget, id);
		REQUIRE(w != nullptr);
		return render(*w);
	};
	const auto alice = card("staff-card-0");
	CHECK(alice.find("img/coach.jpg") != std::string::npos);
	CHECK(alice.find("person-card-placeholder") == std::string::npos);
	CHECK(card("staff-card-1").find("person-card-placeholder") != std::string::npos);
	CHECK(card("staff-card-2").find("person-card-placeholder") != std::string::npos);
	CHECK(card("staff-card-1").find("<img") == std::string::npos);
}

TEST_CASE("a card's name says its position or its class", "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-names"};
	fixture.sign_in_as(auth::role::admin);
	auto document                = with_three_staff();
	document.alumni              = with_three_alumni_newest_first().alumni;
	document.alumni[2].grad_year = 0;
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	CHECK(attribute_of(*widget, "staff-card-1", "aria-label") == "Bob Mentor, position 2 of 3");
	CHECK(attribute_of(*widget, "alumni-card-1", "aria-label") == "Grad Two, Class of 2019");
	CHECK(attribute_of(*widget, "alumni-card-2", "aria-label") == "Grad One, no year");
	CHECK(attribute_of(*widget, "staff-card-1", "aria-haspopup") == "dialog");
}

TEST_CASE("a person not on the site carries Not on site", "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-off"};
	fixture.sign_in_as(auth::role::admin);
	auto document               = with_three_staff();
	document.staff[1].published = false;
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	CHECK(text_of(*widget, "staff-card-1-off") == "Not on site");
	CHECK(attribute_of(*widget, "staff-card-1", "aria-describedby") == "staff-card-1-off");
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-card-0-off") == nullptr);
}

TEST_CASE("alumni cards are grouped newest first with No year last", "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-years"};
	fixture.sign_in_as(auth::role::admin);
	auto         document = with_three_alumni(); // 2018, 2019, 2020: out of order
	alumni_entry none;
	none.name = "No Year Grad";
	document.alumni.insert(document.alumni.begin(), none);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html    = render(*widget);
	const auto y20     = html.find("id=\"people-alumni-year-2020\"");
	const auto y19     = html.find("id=\"people-alumni-year-2019\"");
	const auto y18     = html.find("id=\"people-alumni-year-2018\"");
	const auto none_at = html.find("id=\"people-alumni-year-none\"");
	REQUIRE(none_at != std::string::npos);
	CHECK(y20 < y19);
	CHECK(y19 < y18);
	CHECK(y18 < none_at);
	CHECK(text_of(*widget, "people-alumni-year-2019") == "Class of 2019");
	CHECK(text_of(*widget, "people-alumni-year-none") == "No year");
	// Each card under its own year's grid.
	auto* const grid = find_by_id<Wt::WWidget>(*widget, "people-alumni-grid-none");
	REQUIRE(grid != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*grid, "alumni-card-0") != nullptr);
}

TEST_CASE("an empty section says so", "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-empty"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("No coaches yet.") != std::string::npos);
	CHECK(html.find("No alumni yet.") != std::string::npos);
}

TEST_CASE("opening a card fills the person popup with that person and their position", "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-open"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-1");
	REQUIRE(person_popup_open(*widget));
	CHECK(text_of(*widget, "person-dialog-title") == "Bob Mentor");
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-name-1")->valueText() == "Bob Mentor");
	CHECK(text_of(*widget, "person-position") == "Position 2 of 3 \xE2\x80\x94 after \xE2\x80\x9C"
	                                             "Alice Coach\xE2\x80\x9D, before \xE2\x80\x9C"
	                                             "Carol Mentor\xE2\x80\x9D");

	// Another card refills it.
	open_card(*widget, "staff-card-2");
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-name-1") == nullptr);
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-name-2")->valueText() == "Carol Mentor");
}

TEST_CASE("Move later in the popup redraws the grid and the position but keeps typed fields",
          "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-move"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	type_into(*widget, "staff-role-0", "Typed, not saved");
	click(*widget, "person-later");

	CHECK(staff_ordinals(fixture.manifest.load().document) == std::vector<int>{2, 1, 3});
	CHECK(person_popup_open(*widget));
	CHECK(text_of(*widget, "person-position") == "Position 2 of 3 \xE2\x80\x94 after \xE2\x80\x9C"
	                                             "Bob Mentor\xE2\x80\x9D, before \xE2\x80\x9C"
	                                             "Carol Mentor\xE2\x80\x9D");
	CHECK(test_support::toast_said() == "Position 2 of 3.");
	CHECK(find_by_id<Wt::WFormWidget>(*widget, "staff-role-0")->valueText() == "Typed, not saved");
	CHECK(attribute_of(*widget, "staff-card-0", "aria-label") == "Alice Coach, position 2 of 3");

	// The typed role saves for the same person.
	click(*widget, "staff-save-0");
	CHECK(fixture.manifest.load().document.staff[0].role == "Typed, not saved");
}

TEST_CASE("an alumnus moved in the popup is saved at their new index", "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-alumni-move"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_a_crowded_year()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "alumni-card-1"); // Grad Two
	type_into(*widget, "alumni-note-1", "Typed note");
	click(*widget, "person-last");
	CHECK(alumni_names(fixture.manifest.load().document) ==
	      std::vector<std::string>{"Grad Three", "Grad Two B", "Grad Two C", "Grad Two", "Grad One"});
	click(*widget, "alumni-save-1");
	const auto doc = fixture.manifest.load().document;
	CHECK(doc.alumni[3].note == "Typed note");
	CHECK(doc.alumni[1].note.empty());
}

TEST_CASE("a stale move from the popup changes nothing and says so", "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-stale"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-1");
	auto        changed = fixture.manifest.load().document;
	staff_entry dana;
	dana.name    = "Dana New";
	dana.role    = "Mentor";
	dana.ordinal = 4;
	changed.staff.insert(changed.staff.begin(), dana);
	REQUIRE(fixture.seed_manifest(changed).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	click(*widget, "person-later");
	CHECK(fixture.manifest.load().on_disk_text == before);
	CHECK(text_of(*widget, "people-editor-summary") == "This list changed since it was shown. Nothing was moved.");
	// The grid behind shows the list as it is now.
	CHECK(attribute_of(*widget, "staff-card-0", "aria-label") == "Dana New, position 4 of 4");
}

TEST_CASE("a name with markup is plain text on the card", "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-markup"};
	fixture.sign_in_as(auth::role::admin);
	auto document          = with_three_staff();
	document.staff[0].name = "<b>Al</b> & \"Co\"";
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	auto* const card = find_by_id<Wt::WWidget>(*widget, "staff-card-0");
	REQUIRE(card != nullptr);
	const auto html = render(*card);
	CHECK(html.find("<b>") == std::string::npos);
	CHECK(html.find("&lt;b&gt;Al&lt;/b&gt;") != std::string::npos);
	CHECK(attribute_of(*widget, "staff-card-0", "aria-label") == "<b>Al</b> & \"Co\", position 1 of 3");
}

TEST_CASE("Delete in the popup asks over it and closes it", "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-delete"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-1");
	click(*widget, "staff-delete-1");
	CHECK(person_popup_open(*widget));
	REQUIRE(find_by_id<ui::modal_dialog>(*widget, "people-confirm")->is_open());
	CHECK(fixture.manifest.load().document.staff.size() == 3);
	click(*widget, "staff-delete-confirm-1-action");
	CHECK(fixture.manifest.load().document.staff.size() == 2);
	CHECK_FALSE(person_popup_open(*widget));
	CHECK(test_support::toast_said() == "Removed. Their details are gone from the site and from every backup.");
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-card-2") == nullptr);
}

TEST_CASE("a refusal in the popup is said in the popup", "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-refusal"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	type_into(*widget, "staff-name-0", "");
	click(*widget, "staff-save-0");
	CHECK(text_of(*widget, "person-summary") == "Not saved: a name is required.");
	CHECK(person_popup_open(*widget));
}

TEST_CASE("without JavaScript each card is a link to the person's page", "[people_editor][cards]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-cards-links"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	auto* const link = find_by_id<Wt::WAnchor>(*widget, "staff-card-1");
	REQUIRE(link != nullptr);
	CHECK(link->link().url().find("admin/media/people/staff/1") != std::string::npos);
	CHECK(attribute_of(*widget, "staff-card-1", "aria-label") == "Bob Mentor, position 2 of 3");
}

TEST_CASE("a Delete answered in the person popup with the photo box unticked removes them and keeps the photo",
          "[people_editor][cards][person_photo]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-popup-delete-keep"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	open_card(*widget, "staff-card-0");
	click(*widget, "staff-delete-0");
	find_by_id<Wt::WCheckBox>(*widget, "person-delete-photo")->setChecked(false);
	click(*widget, "staff-delete-confirm-0-action");

	const auto document = fixture.manifest.load().document;
	CHECK(document.staff.empty());
	CHECK(has_asset(document, staff_row.key));
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "person-dialog")->is_open());
	CHECK(find_by_id<Wt::WWidget>(*widget, "person-status") == nullptr);
	CHECK(test_support::toast_said() == "Removed. Their details are gone from the site and from every backup.");
}

namespace
{
	// The build a grid was drawn in (its data-people-build), as the page
	// holds it now; 0 for a grid not on the page.
	int drawn_build(Wt::WWidget& root, const std::string& grid)
	{
		auto* const list = find_by_id<Wt::WWidget>(root, grid);
		return list == nullptr ? 0 : std::stoi(list->attributeValue("data-people-build").toUTF8());
	}

	// A drag's drop, as people_drag.js reports it: the grid, the lifted
	// card's place in it, the place it takes and the build the grid was
	// drawn in.
	void drop_in(Wt::WWidget& root, const std::string& grid, int from, int to, int build)
	{
		auto* const bridge = find_by_id<admin::people_drop_bridge>(root, "people-drop-bridge");
		REQUIRE(bridge != nullptr);
		bridge->dropped().emit(grid, from, to, build);
	}

	void drop(Wt::WWidget& root, const std::string& grid, int from, int to)
	{
		drop_in(root, grid, from, to, drawn_build(root, grid));
	}
} // namespace

TEST_CASE("a drop renumbers the staff and says where it went", "[people_editor][people_drag]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-drop-staff"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	drop(*widget, "people-staff-grid", 0, 2);

	const auto doc = fixture.manifest.load().document;
	// The array is untouched (a card's index is its address); the order is
	// the ordinals, renumbered.
	CHECK(doc.staff[0].name == "Alice Coach");
	CHECK(staff_ordinals(doc) == std::vector<int>{3, 1, 2});
	CHECK(test_support::toast_said() == "Moved Alice Coach to position 3 of 3.");
	CHECK(attribute_of(*widget, "staff-card-0", "aria-label") == "Alice Coach, position 3 of 3");
	CHECK(attribute_of(*widget, "staff-card-0", "data-person-index") == "2");
}

TEST_CASE("a drop inside a year reorders only that year", "[people_editor][people_drag]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-drop-alumni"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_a_crowded_year()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	drop(*widget, "people-alumni-grid-2019", 0, 2);

	CHECK(alumni_names(fixture.manifest.load().document) ==
	      std::vector<std::string>{"Grad Three", "Grad Two B", "Grad Two C", "Grad Two", "Grad One"});
	CHECK(test_support::toast_said() == "Moved Grad Two to position 3 of 3.");
	// Grad Two is now at index 3, and its card is the third of 2019's.
	CHECK(attribute_of(*widget, "alumni-card-3", "data-person-index") == "2");
}

TEST_CASE("a drop lands when someone was added to the grid since", "[people_editor][people_drag]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-drop-added"};
	fixture.sign_in_as(auth::role::admin);
	const auto seeded = with_three_staff();
	REQUIRE(fixture.seed_manifest(seeded).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	staff_entry dana;
	dana.name    = "Dana New";
	dana.role    = "Mentor";
	dana.ordinal = 4;

	SECTION("someone added before them in the array")
	{
		auto changed = seeded;
		changed.staff.insert(changed.staff.begin(), dana);
		REQUIRE(fixture.seed_manifest(changed).ok);
	}
	SECTION("someone added after them")
	{
		auto changed = seeded;
		changed.staff.push_back(dana);
		REQUIRE(fixture.seed_manifest(changed).ok);
	}

	// Alice after Carol, as drawn: Dana, drawn nowhere, stays last.
	drop(*widget, "people-staff-grid", 0, 2);
	const auto               doc = fixture.manifest.load().document;
	std::vector<std::string> order;
	for(const auto i: admin::staff_order(doc.staff))
	{
		order.push_back(doc.staff[i].name);
	}
	CHECK(order == std::vector<std::string>{"Bob Mentor", "Carol Mentor", "Alice Coach", "Dana New"});
	CHECK(test_support::toast_said() == "Moved Alice Coach to position 3 of 4.");
	CHECK(text_of(*widget, "people-editor-summary").find("Nothing was moved.") == std::string::npos);
}

TEST_CASE("a drop whose place or person changed since moves nothing", "[people_editor][people_drag]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-drop-stale"};
	fixture.sign_in_as(auth::role::admin);
	const auto seeded = with_three_staff();
	REQUIRE(fixture.seed_manifest(seeded).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);

	auto        changed = seeded;
	std::string first_card;
	SECTION("the coach drawn before the place removed")
	{
		changed.staff.erase(changed.staff.begin() + 1); // Bob
		first_card = "Alice Coach";
	}
	SECTION("the coaches drawn either side of the place swapped")
	{
		changed.staff[1].ordinal = 3;
		changed.staff[2].ordinal = 2;
		first_card               = "Alice Coach";
	}
	SECTION("the moved coach removed")
	{
		changed.staff.erase(changed.staff.begin()); // Alice
		first_card = "Bob Mentor";
	}
	REQUIRE(fixture.seed_manifest(changed).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	// Alice between Bob and Carol, as drawn.
	drop(*widget, "people-staff-grid", 0, 1);
	CHECK(fixture.manifest.load().on_disk_text == before);
	CHECK(text_of(*widget, "people-editor-summary") == "This list changed since it was shown. Nothing was moved.");
	// Redrawn as the list is now: a card per coach left, and the first one
	// the coach now at index 0.
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-card-" + std::to_string(changed.staff.size() - 1)) != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "staff-card-" + std::to_string(changed.staff.size())) == nullptr);
	CHECK(attribute_of(*widget, "staff-card-0", "aria-label").starts_with(first_card + ", "));
}

TEST_CASE("a drop naming an unknown grid or index moves nothing", "[people_editor][people_drag]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-drop-unknown"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_a_crowded_year()).ok);
	auto        doc = fixture.manifest.load().document;
	staff_entry alice;
	alice.name    = "Alice Coach";
	alice.role    = "Head coach";
	alice.ordinal = 1;
	doc.staff.push_back(alice);
	REQUIRE(fixture.seed_manifest(doc).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	drop(*widget, "people-zz", 0, 1);
	drop(*widget, "people-staff-grid", 0, 0);
	drop(*widget, "people-alumni-grid-2019", 5, 0);
	drop(*widget, "people-alumni-grid-2019", 0, 3);
	drop(*widget, "people-alumni-grid-2019", -1, 0);
	drop(*widget, "people-alumni-grid-2019", 0, -1);
	// A card of another year's grid is not this one's.
	drop(*widget, "people-alumni-grid-2018", 0, 1);
	CHECK(fixture.manifest.load().on_disk_text == before);
}

TEST_CASE("a demotion between render and a drop moves nobody", "[people_editor][people_drag]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-drop-demoted"};
	const auto     editor_id = fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	fixture.demote(editor_id, auth::role::student);
	drop(*widget, "people-staff-grid", 0, 2);
	CHECK(fixture.manifest.load().on_disk_text == before);
	CHECK(text_of(*widget, "people-editor-summary").find("access changed") != std::string::npos);
}

TEST_CASE("a drop still lands when another coach's role was edited meanwhile", "[people_editor][people_drag]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-drop-role-edit"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	auto changed          = fixture.manifest.load().document;
	changed.staff[2].role = "Retitled elsewhere";
	REQUIRE(fixture.seed_manifest(changed).ok);

	drop(*widget, "people-staff-grid", 0, 2);
	CHECK(staff_ordinals(fixture.manifest.load().document) == std::vector<int>{3, 1, 2});
	CHECK(test_support::toast_said() == "Moved Alice Coach to position 3 of 3.");
}

TEST_CASE("a drop from a grid drawn before the last move is refused", "[people_editor][people_drag]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-drop-stale-build"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_three_staff()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	// Two drags on a slow connection: the second lifted from the page as it
	// was before the first's redraw arrived.
	const auto before = drawn_build(*widget, "people-staff-grid");
	drop_in(*widget, "people-staff-grid", 0, 2, before);
	const auto after_first = staff_ordinals(fixture.manifest.load().document);
	REQUIRE(after_first == std::vector<int>{3, 1, 2});
	drop_in(*widget, "people-staff-grid", 1, 0, before);
	CHECK(staff_ordinals(fixture.manifest.load().document) == after_first);
	CHECK(text_of(*widget, "people-editor-summary").find("Nothing was moved.") != std::string::npos);
}

namespace
{
	// The unlisted tile for `relative` in the person's picker, by its text.
	std::string unlisted_tile_for(Wt::WWidget& root, const std::string& relative)
	{
		for(int i = 0; i < 20; ++i)
		{
			const auto  id   = "picker-unlisted-" + std::to_string(i);
			auto* const tile = find_by_id<Wt::WWidget>(root, id);
			if(tile == nullptr)
			{
				break;
			}
			if(render(*tile).find(">" + relative + "<") != std::string::npos)
			{
				return id;
			}
		}
		FAIL("no unlisted tile for " << relative);
		return {};
	}
} // namespace

TEST_CASE("a person's page opened afresh starts with no replaced photos, whatever another screen uploaded",
          "[people_editor][photo_questions]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-chain-fresh"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_two_spares(fixture)).ok);
	auto ctx = fixture.context();

	// The first screen: an upload into the coach's field, never saved.
	{
		auto first = admin::make_people_editor(ctx, admin::people_view::staff_person, 0);
		REQUIRE(first != nullptr);
		upload_photo(*first, "staff-asset-0", "upload.one");
	}
	REQUIRE(has_asset(fixture.manifest.load().document, "upload.one"));

	// The second, as a navigation without JavaScript makes it: its own chain.
	environment.setAjax(false);
	auto second = admin::make_people_editor(ctx, admin::people_view::staff_person, 0);
	REQUIRE(second != nullptr);
	type_into(*second, "staff-asset-0", "spare.photo");
	type_into(*second, "staff-photo-0-alt", "Words for the newer photograph");
	click(*second, "staff-save-0");
	REQUIRE(find_by_id<Wt::WWidget>(*second, "person-save-photo-action") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*second, "person-save-photo-previous") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*second, "person-save-photo-replaced") == nullptr);
	click(*second, "person-save-photo-action");
	CHECK(has_asset(fixture.manifest.load().document, "upload.one"));
}

TEST_CASE("an unlisted file added through the picker, then replaced, is never offered",
          "[people_editor][photo_questions]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-adopt"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_two_spares(fixture)).ok);
	{
		const auto    full = fixture.media_root / "img" / "loose-photo.png";
		std::ofstream out{full, std::ios::binary};
		out << upload_png();
	}

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	click(*widget, "staff-asset-0-choose");
	const auto tile = unlisted_tile_for(*widget, "img/loose-photo.png");
	find_by_id<Wt::WInteractWidget>(*widget, tile)->clicked().emit(Wt::WMouseEvent{});
	click(*widget, "picker-adopt-submit");
	const auto adopted = find_by_id<Wt::WFormWidget>(*widget, "staff-asset-0")->valueText().toUTF8();
	REQUIRE_FALSE(adopted.empty());
	REQUIRE(adopted != "coach.photo");
	REQUIRE(has_asset(fixture.manifest.load().document, adopted));
	pick_photo(*widget, "staff-asset-0", "other.photo");
	type_into(*widget, "staff-photo-0-alt", "Words for the newer photograph");
	click(*widget, "staff-save-0");

	// Asked only about the previous photo: the adopted file was on the
	// server before this edit.
	REQUIRE(question_open(*widget));
	CHECK(find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-replaced") == nullptr);
	CHECK(find_by_id<Wt::WCheckBox>(*widget, "person-save-photo-previous") != nullptr);
	click(*widget, "person-save-photo-action");
	CHECK(has_asset(fixture.manifest.load().document, adopted));
}

namespace
{
	// A photo uploaded into the coach's field, then replaced by another
	// before Save: the Save's question is open, offering to delete the
	// uploaded one. Answers the file the upload's entry names.
	std::string ask_about_a_replaced_upload(editor_fixture& fixture, Wt::WWidget& widget)
	{
		open_card(widget, "staff-card-0");
		upload_photo(widget, "staff-asset-0", "upload.one");
		const auto uploaded = asset_path(fixture.manifest.load().document, "upload.one");
		REQUIRE_FALSE(uploaded.empty());
		pick_photo(widget, "staff-asset-0", "other.photo");
		type_into(widget, "staff-photo-0-alt", "Words for the newer photograph");
		click(widget, "staff-save-0");
		REQUIRE(question_open(widget));
		REQUIRE(find_by_id<Wt::WCheckBox>(widget, "person-save-photo-replaced") != nullptr);
		return uploaded;
	}
} // namespace

TEST_CASE("a replaced photo deleted from the image list meanwhile is not said to be used elsewhere",
          "[people_editor][photo_questions]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-replaced-gone"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_two_spares(fixture)).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto uploaded = ask_about_a_replaced_upload(fixture, *widget);

	auto without = fixture.manifest.load().document;
	std::erase_if(without.assets, [](const asset_entry& a) { return a.key == "upload.one"; });
	REQUIRE(fixture.seed_manifest(without).ok);
	std::filesystem::remove(fixture.media_root / uploaded);
	click(*widget, "person-save-photo-action");
	CHECK(fixture.manifest.load().document.staff[0].asset_key == "other.photo");
	// Nothing was left to delete, and nothing else uses it: the previous
	// photo's sentence alone, as for a previous photo already gone.
	CHECK(test_support::toast_said() == "Saved. Their previous photo was deleted.");
}

TEST_CASE("a replaced photo whose file will not go is said to be left for the dashboard, not used elsewhere",
          "[people_editor][photo_questions]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-replaced-stuck"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_two_spares(fixture)).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto uploaded = ask_about_a_replaced_upload(fixture, *widget);

	// A directory with something in it stands where the file was.
	const auto stuck = fixture.media_root / uploaded;
	std::filesystem::remove(stuck);
	std::filesystem::create_directories(stuck);
	{
		std::ofstream inside{stuck / "keep"};
		inside << "x";
	}
	click(*widget, "person-save-photo-action");
	const auto reloaded = fixture.manifest.load().document;
	CHECK(reloaded.staff[0].asset_key == "other.photo");
	CHECK_FALSE(has_asset(reloaded, "upload.one"));
	CHECK(text_of(*widget, "person-summary") ==
	      "Saved, but the file of the photo you replaced before saving (upload.one) could not be deleted. It is "
	      "listed on the dashboard under image files not in the image list; delete it there to finish removing "
	      "it.");
	CHECK(test_support::toast_said().find("used elsewhere") == std::string::npos);
	std::filesystem::remove_all(stuck);
}

TEST_CASE("the Save question names the person as this Save names them", "[people_editor][photo_questions]")
{
	for(const auto& row: {staff_row, alumni_row})
	{
		DYNAMIC_SECTION(row.prefix)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-photo-ask-name"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, row.prefix + "-card-0");
			type_into(*widget, row.prefix + "-name-0", "  Samwise  ");
			put_key(*widget, row.prefix + "-asset-0", "spare.photo");
			type_into(*widget, row.prefix + "-photo-0-alt", "Words for the newer photograph");
			click(*widget, row.prefix + "-save-0");
			REQUIRE(question_open(*widget));
			CHECK(text_of(*widget, "people-confirm-title") == "Save Samwise's changes?");
		}
	}
}

// ── "On the site" as a switch (with JavaScript) ─────────────────────────────

TEST_CASE("with scripts a person has an On the site switch, not a Publish button", "[people_editor][switch]")
{
	for(const std::string kind: {"staff", "alumni"})
	{
		DYNAMIC_SECTION(kind)
		{
			Wt::Test::WTestEnvironment  environment;
			Wt::WApplication            app{environment};
			test_support::toast_capture toasts;

			editor_fixture fixture{"people-switch-shape"};
			fixture.sign_in_as(auth::role::admin);
			REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

			auto ctx    = fixture.context();
			auto widget = admin::make_people_editor(ctx);
			REQUIRE(widget != nullptr);
			open_card(*widget, kind + "-card-0");

			auto* const sw = find_by_id<ui::form_switch>(*widget, kind + "-on-site-0");
			REQUIRE(sw != nullptr);
			CHECK(sw->isChecked());
			CHECK(sw->attributeValue("role") == "switch");
			CHECK(text_of(*widget, kind + "-on-site-0").empty());
			CHECK(find_by_id<Wt::WPushButton>(*widget, kind + "-unpublish-0") == nullptr);
			CHECK(find_by_id<Wt::WPushButton>(*widget, kind + "-publish-0") == nullptr);
		}
	}
}

TEST_CASE("turning On the site off unpublishes and says so, and on publishes again", "[people_editor][switch]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-switch-flip"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");

	flip(*widget, "staff-on-site-0", false);
	CHECK_FALSE(fixture.manifest.load().document.staff[0].published);
	CHECK(test_support::toast_said().find("Unpublished.") != std::string::npos);
	auto* const sw = find_by_id<ui::form_switch>(*widget, "staff-on-site-0");
	REQUIRE(sw != nullptr);
	CHECK_FALSE(sw->isChecked());

	flip(*widget, "staff-on-site-0", true);
	CHECK(fixture.manifest.load().document.staff[0].published);
	CHECK(test_support::toast_said().find("Published.") != std::string::npos);
}

namespace
{
	// What the summary has queued for the browser: a setFocus on it is here.
	std::string summary_script(Wt::WWidget& root, const std::string& id)
	{
		auto* const summary = find_by_id<Wt::WText>(root, id);
		REQUIRE(summary != nullptr);
		std::stringstream html;
		Wt::WStringStream js;
		summary->htmlText(html, js);
		return js.str();
	}
} // namespace

TEST_CASE("a refused On the site flip puts the switch back as stored", "[people_editor][switch]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-switch-refused"};
	const auto     editor_id = fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_one_of_each()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	fixture.demote(editor_id, auth::role::student);

	flip(*widget, "staff-on-site-0", false);
	CHECK(fixture.manifest.load().document.staff[0].published);
	CHECK(text_of(*widget, "person-summary").find("access changed") != std::string::npos);
	auto* const sw = find_by_id<ui::form_switch>(*widget, "staff-on-site-0");
	REQUIRE(sw != nullptr);
	CHECK(sw->isChecked());
	// Said as an alert; the focus is the switch's, not the summary's.
	CHECK(summary_script(*widget, "person-summary").find("focus") == std::string::npos);
}

TEST_CASE("an On the site flip for a person no longer listed closes the popup and says so",
          "[people_editor][switch]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-switch-stale"};
	fixture.sign_in_as(auth::role::admin);
	auto seeded = with_three_staff();
	REQUIRE(fixture.seed_manifest(seeded).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-1");
	seeded.staff.erase(seeded.staff.begin());
	REQUIRE(fixture.seed_manifest(seeded).ok);

	flip(*widget, "staff-on-site-1", false);
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "person-dialog")->is_open());
	CHECK(text_of(*widget, "people-editor-summary").find("no longer listed") != std::string::npos);
	CHECK(fixture.manifest.load().document.staff.size() == 2);
	// The popup ended: the screen's summary takes the focus.
	CHECK(summary_script(*widget, "people-editor-summary").find("focus") != std::string::npos);
}

TEST_CASE("a Delete in the popup that keeps the photo leaves the focus on the section heading",
          "[people_editor][person_photo]")
{
	// The note is said on the screen once the popup has closed: toast.js
	// empties it and writes its words again then (ntrToast.note), heard as a
	// polite change. The focus never goes to it, where it would land on an
	// empty element for that moment, and a hidden summary takes no focus.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-late-use-focus"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	click(*widget, "staff-delete-0");
	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Tim";
	robot.slug           = "tim";
	robot.hero_asset_key = staff_row.key;
	fixture.content.add_robot(robot);
	click(*widget, "staff-delete-confirm-0-action");

	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "person-dialog")->is_open());
	CHECK(text_of(*widget, "people-editor-summary-note") ==
	      "Their photo is now also used elsewhere, so it was kept.");
	// The screen's whole script: the popup's close is written with the update.
	const auto script = script_of(*widget);
	INFO(script);
	CHECK(script.find("ntrDialog.close('person-dialog','people-staff-heading')") != std::string::npos);
	CHECK(script.find("ntrDialog.close('person-dialog','people-editor-summary-note')") == std::string::npos);
}

TEST_CASE("a Delete in the popup with nothing to note leaves the focus on the section heading",
          "[people_editor][person_photo]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-delete-focus"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos(fixture)).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	click(*widget, "staff-delete-0");
	click(*widget, "staff-delete-confirm-0-action");

	CHECK(test_support::toast_said() == "Removed A Coach and their photo.");
	CHECK(text_of(*widget, "people-editor-summary-note").empty());
	const auto script = script_of(*widget);
	INFO(script);
	// Never the summary, which the success hides.
	CHECK(script.find("ntrDialog.close('person-dialog','people-staff-heading')") != std::string::npos);
}

TEST_CASE("a Save in the popup notes a kept photo in a live region already on the page",
          "[people_editor][person_photo]")
{
	// The popup is refilled after a Save; a live region that arrives holding
	// its words is often not read, so the note's region stays where it was.
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;

	editor_fixture fixture{"people-photo-change-note-region"};
	fixture.sign_in_as(auth::role::admin);
	REQUIRE(fixture.seed_manifest(with_photos_and_a_spare(fixture)).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_people_editor(ctx);
	REQUIRE(widget != nullptr);
	open_card(*widget, "staff-card-0");
	auto* const before = find_by_id<Wt::WText>(*widget, "person-summary-note");
	REQUIRE(before != nullptr);
	before->setAttributeValue("data-test-mark", "before");
	type_into(*widget, "staff-asset-0", "spare.photo");
	type_into(*widget, "staff-photo-0-alt", "Words for the newer photograph");
	click(*widget, "staff-save-0");
	robot_entry robot;
	robot.year           = 2025;
	robot.name           = "Tim";
	robot.slug           = "tim";
	robot.hero_asset_key = staff_row.key;
	fixture.content.add_robot(robot);
	click(*widget, "person-save-photo-action");

	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "person-dialog");
	REQUIRE(dialog->is_open());
	auto* const note = find_by_id<Wt::WText>(*dialog, "person-summary-note");
	REQUIRE(note != nullptr);
	CHECK(note->text().toUTF8() == "Their previous photo is now also used elsewhere, so it was kept.");
	CHECK(note->attributeValue("data-test-mark") == "before");
}
