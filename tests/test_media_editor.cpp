#include <Wt/WCheckBox.h>
#include <Wt/WFileUpload.h>
#include <Wt/WLineEdit.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>

#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "admin/media_editor.hpp"
#include "widgets/modal_dialog.hpp"
#include "admin_test_fixture.hpp"
#include <vips/vips.h>

#include "media/image_shrink.hpp"
#include "media/media_store.hpp"
#include "media/upload_guard.hpp"
#include "png_fixtures.hpp"
#include "request_limit_guard.hpp"
#include "webp_fixtures.hpp"

namespace
{
	// The dashboard's unlisted-files list (media::find_unlisted_files), as
	// paths: what a refused upload must not leave behind.
	std::vector<std::string> unlisted_paths(editor_fixture& fixture)
	{
		std::vector<std::string> paths;
		for(const auto& file: media::find_unlisted_files(fixture.manifest.load().document, fixture.media_root))
		{
			paths.push_back(file.relative_path);
		}
		return paths;
	}

	media::manifest_document with_one_asset()
	{
		media::manifest_document document;
		asset_entry              asset;
		asset.key      = "logo.site";
		asset.path     = "img/logo.png";
		asset.alt_text = "The team logo";
		asset.credit   = "A photographer";
		document.assets.push_back(asset);
		return document;
	}

	// The smallest CRC-correct PNG: a header, one byte of "compressed" image
	// data, and the terminator. Built from the shared png_builder rather than
	// a hand-written byte string, so its chunks carry CRCs strip_png's own
	// verification actually accepts.
	std::string valid_png()
	{
		return decodable_png();
	}

	// The same image, carrying an eXIf chunk with something that looks
	// exactly like what a phone puts there — this is the payload
	// strip_metadata exists to remove, and the accepted-upload test below
	// checks it is gone from the file that lands on disk.
	std::string png_with_exif()
	{
		return decodable_png(0x80, png_chunk("eXIf", "GPSLatitude 41.8781"));
	}

	media::place_words described_photo()
	{
		return media::place_words{.alt_text = "A photo described in its album", .credit = "", .decorative = false};
	}
} // namespace

TEST_CASE("the media editor lists what the manifest holds", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-list"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("logo.site") != std::string::npos);
	// The file it names, not words: an image has none of its own.
	CHECK(html.find("img/logo.png") != std::string::npos);
	CHECK(html.find("The team logo") == std::string::npos);
}

TEST_CASE("with JavaScript the media screen has the upload form and not the no-JavaScript notice",
          "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-upload-ajax"};
	auto           ctx    = fixture.context();
	auto           widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	CHECK(find_by_id<Wt::WWidget>(*widget, "upload-key") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "upload-file") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "upload-nojs") == nullptr);
}

TEST_CASE("without JavaScript the media screen has the notice and no upload control that cannot work",
          "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication app{environment};

	editor_fixture fixture{"media-upload-noajax"};
	auto           ctx    = fixture.context();
	auto           widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	CHECK(find_by_id<Wt::WWidget>(*widget, "upload-nojs") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "upload-key") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "upload-file") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "upload-submit") == nullptr);
}

TEST_CASE("an image's row on /admin/media has no alt text, credit or Save", "[media_editor]")
{
	// Alt text per use: an image carries no words of its own, so its row has
	// nothing to describe it with; each place that shows it does.
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-row-no-alt"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	CHECK(find_by_id<Wt::WWidget>(*widget, "asset-alt-logo.site") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "asset-credit-logo.site") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "asset-save-logo.site") == nullptr);
	// The row's own id spelling (form_id_part), as asset-form-<key> is:
	// '.' is "_2e", so no key's id can be another's.
	CHECK(text_of(*widget, "asset-file-logo_2esite") == "File: img/logo.png");
	CHECK(find_by_id<Wt::WWidget>(*widget, "asset-file-logo.site") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "asset-delete-logo.site") != nullptr);
}

TEST_CASE("deleting an asset removes it from the manifest and from the store", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-delete"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	// A gallery entry naming the asset that is about to be deleted, so the
	// case also pins rule 5: a media item pointing at a deleted asset is the
	// one shape validate_manifest accepts and media_db::load_album then
	// renders as a gap, so the item has to go with the asset, not be left
	// dangling.
	media_item_entry item;
	item.album     = "2025";
	item.asset_key = "logo.site";
	item.caption   = "At the regional";
	item.year      = 2025;
	item.ordinal   = 1;
	item.words.alt_text = "A described photo";
	document.media_items.push_back(item);
	REQUIRE(fixture.seed_manifest(document).ok);
	REQUIRE(fixture.media.find_asset("logo.site").has_value());

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "asset-delete-logo.site");
	click(*widget, "asset-delete-confirm-logo.site-action");

	const auto reloaded = fixture.manifest.load();
	CHECK(reloaded.document.assets.empty());
	// The deleted asset's gallery entries must be gone too, not left
	// dangling with no asset behind them.
	CHECK(reloaded.document.media_items.empty());
	// Pruned by the rescan, which is how a takedown takes effect without a
	// restart.
	CHECK_FALSE(fixture.media.find_asset("logo.site").has_value());
	CHECK(fixture.media.load_album("2025").empty());
}

TEST_CASE("a media item is edited and removed through the same file", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-items"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	media_item_entry item;
	item.album     = "2025";
	item.asset_key = "logo.site";
	item.caption   = "At the regional";
	item.year      = 2025;
	item.ordinal   = 1;
	item.words.alt_text = "A described photo";
	document.media_items.push_back(item);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "item-caption-logo-site--2025", "At the state championship");
	click(*widget, "item-save-logo-site--2025");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.media_items.size() == 1);
	CHECK(reloaded.document.media_items[0].caption == "At the state championship");
	// The words the row showed are kept.
	CHECK(reloaded.document.media_items[0].words.alt_text == "A described photo");
}

TEST_CASE("a gallery entry is described on its row, or refused", "[media_editor][gallery]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-item-words"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto             document = with_one_asset();
	media_item_entry item;
	item.album     = "2025";
	item.asset_key = "logo.site";
	item.year      = 2025;
	item.ordinal   = 1;
	document.media_items.push_back(item);
	REQUIRE(fixture.seed_manifest(document).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	// The three fields of every place, under the row's own prefix.
	CHECK(find_by_id<Wt::WWidget>(*widget, "item-logo-site--2025-alt") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "item-logo-site--2025-credit") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "item-logo-site--2025-decorative") != nullptr);

	SECTION("blank alt text and Decorative unticked is refused, on Alt text, and nothing is written")
	{
		type_into(*widget, "item-caption-logo-site--2025", "At the regional");
		click(*widget, "item-save-logo-site--2025");
		CHECK(text_of(*widget, "media-editor-summary") == "Describe this photo, or tick Decorative.");
		CHECK(text_of(*widget, "item-logo-site--2025-alt-error") == "Describe this photo, or tick Decorative.");
		CHECK(fixture.manifest.load().on_disk_text == before);
	}

	SECTION("saved with words, the album draws them on the public page")
	{
		type_into(*widget, "item-logo-site--2025-alt", "Our team at the 2025 regional");
		type_into(*widget, "item-logo-site--2025-credit", "A parent");
		click(*widget, "item-save-logo-site--2025");

		const auto saved = fixture.manifest.load().document.media_items.at(0);
		CHECK(saved.words.alt_text == "Our team at the 2025 regional");
		CHECK(saved.words.credit == "A parent");
		CHECK_FALSE(saved.words.decorative);
		// The live site's copy: what the public album reads.
		const auto album = ctx.media.load_album("2025");
		REQUIRE(album.size() == 1);
		CHECK(album[0].words.alt_text == "Our team at the 2025 regional");
	}

	SECTION("Decorative is described, and keeps no alt text")
	{
		type_into(*widget, "item-logo-site--2025-alt", "Typed before ticking");
		find_by_id<Wt::WCheckBox>(*widget, "item-logo-site--2025-decorative")->setChecked(true);
		click(*widget, "item-save-logo-site--2025");

		const auto saved = fixture.manifest.load().document.media_items.at(0);
		CHECK(saved.words.decorative);
		CHECK(saved.words.alt_text.empty());
	}
}

TEST_CASE("two gallery entries whose names slugify alike get their own ids and their own saves", "[media_editor]")
{
	// "Outreach" and "outreach" are two entries to the manifest but one
	// slug; with one id between two rows, Wt delivered the posted values to
	// one widget and the other's edit was silently not saved (review #25).
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-items-alike"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	for(const auto* album: {"Outreach", "outreach"})
	{
		media_item_entry item;
		item.album     = album;
		item.asset_key = "logo.site";
		item.caption   = std::string{"In "} + album;
		item.year      = 2025;
		item.ordinal   = 1;
		item.words.alt_text = "A described photo";
		document.media_items.push_back(item);
	}
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	const auto first  = find_by_id<Wt::WLineEdit>(*widget, "item-caption-logo-site--outreach");
	const auto second = find_by_id<Wt::WLineEdit>(*widget, "item-caption-logo-site--outreach-2");
	REQUIRE(first != nullptr);
	REQUIRE(second != nullptr);
	CHECK(first != second);

	type_into(*widget, "item-caption-logo-site--outreach-2", "Edited second");
	click(*widget, "item-save-logo-site--outreach-2");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.media_items.size() == 2);
	for(const auto& item: reloaded.document.media_items)
	{
		CHECK(item.caption == (item.album == "outreach" ? "Edited second" : "In Outreach"));
	}
}

TEST_CASE("the editor says so when the manifest on disk is already broken", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-broken"};
	{
		std::ofstream out{fixture.media_root / "manifest.json"};
		out << "{ not json at all";
	}

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	// The screen a coach opens to find out what is wrong has to render
	// something rather than an empty list that reads as "the store is empty".
	// A broken manifest means reconciliation is disabled for every category —
	// a takedown processed in this state did not apply.
	CHECK(html.find("could not be read") != std::string::npos);
	// The message alone is not the rule: rule 1 is that NO editing controls
	// render at all. A regression that kept this message but dropped the
	// early return would still pass the check above while quietly bringing
	// back a takedown-eligible screen that looks safe to use.
	CHECK(html.find("asset-delete-") == std::string::npos);
	CHECK(html.find("media-people-link") == std::string::npos);
	CHECK(html.find("media-attachments-link") == std::string::npos);
}

TEST_CASE("the media screen links onward to both tier-2 screens", "[media_editor]")
{
	// /admin/media/people and /admin/media/tasks are matched by an exact
	// string compare in admin_shell rather than being rows in admin_screens,
	// so neither appears in the sub-nav. This link is the only way to reach
	// either from inside the admin surface — a screen nothing links to is a
	// screen nobody finds.
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-onward-links"};

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	// Slashless, for the reason test_admin_shell.cpp records: Wt renders an
	// InternalPath link relative to the deployment path, so the emitted href
	// has no leading slash in any mode.
	CHECK(html.find("admin/media/people") != std::string::npos);
	CHECK(html.find("admin/media/tasks") != std::string::npos);
}

// ── Added beyond the brief's list ───────────────────────────────────────
//
// THE CONTRACT THAT MATTERS MOST: a screen that renders only assets and
// media items must still send the WHOLE manifest document back to save().
// manifest_writer::save() has no merge step — reconciliation prunes
// anything absent from the document handed to it — so a save built from
// this screen's own fields alone would silently delete every staff member
// and every alumnus. Verified as vacuous during review: see the report for
// the mutation that makes this fail.
TEST_CASE("editing an asset does not touch staff or alumni entries", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-preserves-people"};
	// Signed in: every admin write re-checks the sign-in, and without it the
	// save below never ran, so the checks after it held trivially.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");

	auto document = with_one_asset();

	staff_entry coach;
	coach.name      = "A Coach";
	coach.role      = "Lead mentor";
	coach.email     = "coach@example.org";
	coach.ordinal   = 1;
	coach.published = true;
	document.staff.push_back(coach);

	alumni_entry grad;
	grad.name      = "A Graduate";
	grad.grad_year = 2020;
	grad.team_role = "Captain";
	grad.published = true;
	document.alumni.push_back(grad);
	{
		media_item_entry item;
		item.album          = "2025";
		item.asset_key      = "logo.site";
		item.year           = 2025;
		item.ordinal        = 1;
		item.words.alt_text = "A described photo";
		document.media_items.push_back(item);
	}

	REQUIRE(fixture.seed_manifest(document).ok);
	REQUIRE(fixture.media.load_staff(false).size() == 1);
	REQUIRE(fixture.media.load_alumni(false).size() == 1);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "item-caption-logo-site--2025", "A gallery edit that touches no one");
	click(*widget, "item-save-logo-site--2025");
	REQUIRE(fixture.manifest.load().document.media_items.at(0).caption == "A gallery edit that touches no one");

	// Through the file: both entries must still be there, not merely absent
	// from an error somewhere.
	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.staff.size() == 1);
	REQUIRE(reloaded.document.alumni.size() == 1);
	CHECK(reloaded.document.staff[0].name == "A Coach");
	CHECK(reloaded.document.alumni[0].name == "A Graduate");
	// And derived back into the database by the same rescan that would have
	// pruned them had the document sent to save() been assets-only.
	CHECK(fixture.media.load_staff(false).size() == 1);
	CHECK(fixture.media.load_alumni(false).size() == 1);
}

// ── Review findings (post-approval) ─────────────────────────────────────
//
// Two coaches editing the media store during the same meeting is the
// documented usage pattern (known-issues.md calls last-write-wins a real
// risk, not a hypothetical), so these drive the "someone else changed
// something between this screen's render and this click" shape directly —
// by writing straight through fixture.manifest, no threads needed, since
// the point here is staleness of a display snapshot, not a genuine write
// race (that shape is what the test below this block covers).

TEST_CASE("deleting an asset announces the gallery count actually on disk, not the stale render", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-delete-count"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");

	auto document = with_one_asset();
	media_item_entry item_a;
	item_a.album     = "2025";
	item_a.asset_key = "logo.site";
	item_a.caption   = "At the regional";
	item_a.year      = 2025;
	item_a.ordinal   = 1;
	media_item_entry item_b = item_a;
	item_b.album             = "2024";
	item_b.caption           = "At the state championship";
	item_b.ordinal           = 2;
	document.media_items.push_back(item_a);
	document.media_items.push_back(item_b);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	// Someone else removes one of the two gallery entries after this screen
	// rendered (with both), before the coach clicks Delete.
	auto reduced = document;
	reduced.media_items.pop_back();
	REQUIRE(fixture.manifest.save(reduced, fixture.manifest.load().on_disk_text).ok);

	click(*widget, "asset-delete-logo.site");
	click(*widget, "asset-delete-confirm-logo.site-action");

	// The confirmation has to name what the fresh reload actually found
	// (one entry) at the moment of deletion, not what this screen was
	// showing when it rendered (two).
	const auto confirmation = text_of(*widget, "media-editor-live");
	CHECK(confirmation.find("1 gallery entry") != std::string::npos);
	CHECK(confirmation.find("2 gallery entries") == std::string::npos);

	const auto reloaded = fixture.manifest.load();
	CHECK(reloaded.document.assets.empty());
	CHECK(reloaded.document.media_items.empty());
}

TEST_CASE("a malformed gallery number falls back to what is on disk now, not what this screen last rendered",
          "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-item-fallback"};
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	media_item_entry item;
	item.album     = "2025";
	item.asset_key = "logo.site";
	item.caption   = "At the regional";
	item.year      = 2025;
	item.ordinal   = 1;
	item.words.alt_text = "A described photo";
	document.media_items.push_back(item);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	// Someone else changes the ordinal after this screen rendered (with 1).
	auto updated                   = document;
	updated.media_items[0].ordinal = 5;
	REQUIRE(fixture.manifest.save(updated, fixture.manifest.load().on_disk_text).ok);

	// A malformed value: parse_int must fall back rather than zero it, and
	// the fallback has to be the value actually on disk (5) at save time,
	// not the one this screen was showing when it rendered (1).
	type_into(*widget, "item-ordinal-logo-site--2025", "not a number");
	click(*widget, "item-save-logo-site--2025");

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.media_items.size() == 1);
	CHECK(reloaded.document.media_items[0].ordinal == 5);
}

TEST_CASE("saving a gallery entry that was deleted by someone else is reported honestly, not announced as saved",
          "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-item-vanished"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	media_item_entry item;
	item.album     = "2025";
	item.asset_key = "logo.site";
	item.caption   = "At the regional";
	item.year      = 2025;
	item.ordinal   = 1;
	item.words.alt_text = "A described photo";
	document.media_items.push_back(item);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "item-caption-logo-site--2025", "An edit aimed at something about to vanish");

	// Someone else deletes the gallery entry (but not the asset) between
	// render and this click.
	auto without_item = with_one_asset();
	REQUIRE(fixture.manifest.save(without_item, fixture.manifest.load().on_disk_text).ok);

	click(*widget, "item-save-logo-site--2025");

	const auto summary = text_of(*widget, "media-editor-summary");
	CHECK_FALSE(summary.empty());
	CHECK(summary.find("no longer") != std::string::npos);

	const auto reloaded = fixture.manifest.load();
	CHECK(reloaded.document.media_items.empty());
}

TEST_CASE("a manifest broken mid-session gets the same hand-repair guidance as one broken on save",
          "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-breaks-midsession"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto document = with_one_asset();
	{
		media_item_entry item;
		item.album          = "2025";
		item.asset_key      = "logo.site";
		item.year           = 2025;
		item.ordinal        = 1;
		item.words.alt_text = "A described photo";
		document.media_items.push_back(item);
	}
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "item-caption-logo-site--2025", "An edit typed before the file broke");

	// The manifest becomes unreadable after this screen already rendered it
	// cleanly — a hand edit gone wrong, not a conflict with a valid
	// concurrent save. apply()'s OWN reload hits this before save() is ever
	// called, and it has to say the same "hand repair" thing save()'s own
	// unreadable_on_disk refusal says, not a bare, unguided error dump.
	{
		std::ofstream out{fixture.media_root / "manifest.json"};
		out << "{ not json at all";
	}

	click(*widget, "item-save-logo-site--2025");

	const auto summary = text_of(*widget, "media-editor-summary");
	CHECK_FALSE(summary.empty());
	CHECK(summary.find("hand repair") != std::string::npos);
	CHECK(summary.find("reload will not help") != std::string::npos);
}

// A save that loses the race against a hand-edit (or another coach's tab)
// must be refused, not treated as though it landed. apply() reloads the
// manifest immediately before saving specifically so a screen holding a
// stale document is never the reason a save is refused — which means the
// only way to make manifest_writer::save() actually return a conflict is a
// real race between that reload and the write, which this drives with a
// background thread that never stops rewriting the file while the save is
// in flight.
TEST_CASE("a save that loses the race against a concurrent edit is not treated as a success", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-race"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	const auto with_item = []
	{
		auto document = with_one_asset();
		{
			media_item_entry item;
			item.album          = "2025";
			item.asset_key      = "logo.site";
			item.year           = 2025;
			item.ordinal        = 1;
			item.words.alt_text = "A described photo";
			document.media_items.push_back(item);
		}
		return document;
	};
	REQUIRE(fixture.seed_manifest(with_item()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	// Two different but both-valid manifest bodies to alternate between.
	// Swapped in with a rename rather than a truncating overwrite: a
	// concurrent load() reading a half-written truncate would see a torn,
	// unparseable file and be caught by apply()'s FIRST guard clause
	// (loaded.errors) — a real bug worth having a test for, but a different
	// code path from the one this test exists to pin. rename() is atomic on
	// the same filesystem, so every read sees one complete variant or the
	// other, and the only way a refusal can happen is manifest_writer::save()
	// noticing its own fresh re-read no longer matches what apply() read a
	// moment before.
	auto variant_b                   = with_item();
	variant_b.media_items[0].caption = "Changed by someone else";
	const auto text_a                = media::serialise_manifest(with_item());
	const auto text_b          = media::serialise_manifest(variant_b);
	const auto manifest_path   = fixture.media_root / "manifest.json";

	std::atomic<bool> stop{false};
	std::thread        hammer{[&]
	{
		bool        toggle  = false;
		long long   counter = 0;
		while(!stop.load())
		{
			const auto temp = fixture.media_root / ("manifest.json.hammer-" + std::to_string(counter++));
			{
				std::ofstream out{temp, std::ios::binary | std::ios::trunc};
				out << (toggle ? text_b : text_a);
			}
			std::error_code ec;
			std::filesystem::rename(temp, manifest_path, ec);
			toggle = !toggle;
		}
	}};

	// The window apply() opens between its own reload and its save() call is
	// a handful of file reads wide, so a single click is not guaranteed to
	// land inside it — the hammer thread above wins the great majority of
	// individual attempts, but not all. Retrying up to this many times
	// against a hammer that never stops makes the odds of never once
	// catching the race astronomically small without pinning the test to a
	// fixed sleep, which is exactly the kind of timing assumption that goes
	// stale on a slower machine.
	bool refused = false;
	for(int attempt = 0; attempt < 100 && !refused; ++attempt)
	{
		type_into(*widget, "item-caption-logo-site--2025", "Attempted through a race");
		click(*widget, "item-save-logo-site--2025");
		refused = !text_of(*widget, "media-editor-summary").empty();
	}

	stop.store(true);
	hammer.join();

	REQUIRE(refused);

	// Whichever refusal fired, the attempted edit did not land on THAT
	// click: what is on disk is either the racer's content or the original,
	// never the value typed through this screen.
	const auto reloaded = fixture.manifest.load();
	if(reloaded.errors.empty())
	{
		REQUIRE(reloaded.document.media_items.size() == 1);
		CHECK(reloaded.document.media_items[0].caption != "Attempted through a race");
	}
}

// ── Task 13: upload, and the orphan report ──────────────────────────────

TEST_CASE("an upload refuses a file whose contents are not an image", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-type"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	// A .png that is not a PNG. The extension does not decide this.
	const auto refused = admin::accept_upload(ctx, "logo.new", "<?php echo 1; ?>");
	CHECK_FALSE(refused.empty());
	CHECK(fixture.manifest.load().document.assets.empty());
	// No file written, so a refusal cannot leave an orphan either.
	CHECK(unlisted_paths(fixture).empty());
}

TEST_CASE("one press of an image's Delete asks first, and Cancel keeps it", "[media_editor]")
{
	// Delete takes the entry, its gallery entries and the file, with no
	// undo; a slip of the mouse beside Save must not do it (review #24).
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"delete-asks"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "asset-delete-logo.site");
	CHECK(fixture.manifest.load().document.assets.size() == 1);
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
	// In the screen's popup, the question its heading, Cancel first.
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "media-confirm");
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(dialog->title() ==
	      "Delete \"logo.site\" from the image list, with its gallery entries and its image file?");
	CHECK(render(*dialog).find("There is no undo.") != std::string::npos);
	auto* const action = find_by_id<Wt::WPushButton>(*widget, "asset-delete-confirm-logo.site-action");
	REQUIRE(action != nullptr);
	CHECK(action->text().toUTF8() == "Delete permanently");
	CHECK(action->hasStyleClass("button-destructive"));
	CHECK(find_by_id<Wt::WPushButton>(*widget, "asset-delete-confirm-logo.site-safe")->text().toUTF8() == "Cancel");

	click(*widget, "asset-delete-confirm-logo.site-safe");
	CHECK_FALSE(dialog->is_open());
	CHECK(fixture.manifest.load().document.assets.size() == 1);

	click(*widget, "asset-delete-logo.site");
	click(*widget, "asset-delete-confirm-logo.site-action");
	CHECK(fixture.manifest.load().document.assets.empty());
}

TEST_CASE("without JavaScript an image's Delete asks in its row, with the same ids", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication app{environment};

	editor_fixture fixture{"delete-asks-plain"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "asset-delete-logo.site");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "media-confirm")->is_open());
	auto* const row = find_by_id<Wt::WWidget>(*widget, "asset-form-logo_2esite");
	REQUIRE(row != nullptr);
	CHECK(text_of(*row, "asset-delete-confirm-logo.site-question") ==
	      "Delete \"logo.site\" from the image list, with its gallery entries and its image file?");
	CHECK(find_by_id<Wt::WPushButton>(*row, "asset-delete-logo.site") == nullptr);

	click(*widget, "asset-delete-confirm-logo.site-safe");
	CHECK(find_by_id<Wt::WPushButton>(*widget, "asset-delete-logo.site") != nullptr);
	CHECK(fixture.manifest.load().document.assets.size() == 1);

	click(*widget, "asset-delete-logo.site");
	click(*widget, "asset-delete-confirm-logo.site-action");
	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
}

TEST_CASE("an upload asks for no alt text, and lists the image with none", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-alt"};
	auto ctx = fixture.context();
	// Alt text per use: an image carries none; each place that shows it is
	// described there.
	CHECK(admin::accept_upload(ctx, "logo.new", valid_png()).empty());
	const auto doc   = fixture.manifest.load().document;
	const auto entry = std::ranges::find(doc.assets, "logo.new", &asset_entry::key);
	REQUIRE(entry != doc.assets.end());
	CHECK(entry->alt_text.empty());
	CHECK(entry->credit.empty());
}

TEST_CASE("an upload refuses a file over the size cap", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-size"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto        ctx  = fixture.context();
	std::string huge = valid_png();
	huge.resize(media::max_received_bytes + 1, 'x');
	const auto refused = admin::accept_upload(ctx, "logo.new", huge);
	CHECK_FALSE(refused.empty());
	CHECK(fixture.manifest.load().document.assets.empty());
}

TEST_CASE("an upload still over 8 MB after resizing is refused", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-size-after-resize"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	// Noise does not compress: 2400x1800 of it is far over 8 MB as a PNG.
	media::init_vips();
	VipsImage* bands[3] = {};
	for(auto& band: bands)
	{
		REQUIRE(vips_gaussnoise(&band, 2400, 1800, "mean", 128.0, "sigma", 60.0, nullptr) == 0);
	}
	VipsImage* pair = nullptr;
	REQUIRE(vips_bandjoin2(bands[0], bands[1], &pair, nullptr) == 0);
	VipsImage* noise = nullptr;
	REQUIRE(vips_bandjoin2(pair, bands[2], &noise, nullptr) == 0);
	for(auto* band: {bands[0], bands[1], bands[2], pair})
	{
		g_object_unref(band);
	}
	VipsImage* bytes8 = nullptr;
	REQUIRE(vips_cast(noise, &bytes8, VIPS_FORMAT_UCHAR, nullptr) == 0);
	void*       encoded = nullptr;
	std::size_t size    = 0;
	REQUIRE(vips_pngsave_buffer(bytes8, &encoded, &size, nullptr) == 0);
	g_object_unref(noise);
	g_object_unref(bytes8);
	const std::string png(static_cast<const char*>(encoded), size);
	g_free(encoded);
	REQUIRE(png.size() > media::max_upload_bytes);
	REQUIRE(png.size() < media::max_received_bytes);

	auto       ctx     = fixture.context();
	const auto refused = admin::accept_upload(ctx, "logo.new", png);
	CHECK(refused.find("still over 8 MB after resizing") != std::string::npos);
	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK(unlisted_paths(fixture).empty());
}

TEST_CASE("an accepted upload writes a stripped file and then the manifest entry", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-accept"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto       ctx      = fixture.context();
	const auto rejected = admin::accept_upload(ctx, "robot.tim.hero", png_with_exif());
	CHECK(rejected.empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "robot.tim.hero");
	// The filename is generated from the asset key, never taken from the client.
	CHECK(reloaded.document.assets[0].path == "img/robot-tim-hero.png");
	// No words: an image carries none of its own.
	CHECK(reloaded.document.assets[0].alt_text.empty());

	// The file is on disk and no longer carries what the camera put there.
	const auto written = fixture.media_root / reloaded.document.assets[0].path;
	REQUIRE(std::filesystem::exists(written));
	std::ifstream     in{written, std::ios::binary};
	std::stringstream buffer;
	buffer << in.rdbuf();
	CHECK(buffer.str().find("GPSLatitude") == std::string::npos);

	// And the scan the writer performs put it in the database, so the image
	// renders without a restart.
	CHECK(fixture.media.find_asset("robot.tim.hero").has_value());
}

TEST_CASE("a file with no manifest entry is reported as an orphan", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-orphan"};
	fixture.write_media_file("img/stray.png");
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	// Not harmless: img/ is served from disk whether or not anything names
	// the file, so a coach who uploaded something and then hit a refusal
	// needs to know it is still there and still public.
	CHECK(unlisted_paths(fixture) == std::vector<std::string>{"img/stray.png"});
}

// Beyond the brief's own list: pins contract 2 (filename_for cannot see the
// manifest, so accept_upload must check the generated path is not already
// claimed by a DIFFERENT asset key before writing). Without this check the
// second upload here would silently overwrite the first's file on disk, and
// the first manifest entry would then render someone else's photograph.
TEST_CASE("an upload refuses a filename collision with a different asset's key", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-collision"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx = fixture.context();

	const auto first = admin::accept_upload(ctx, "robot.tim.hero", valid_png());
	CHECK(first.empty());

	// A different key that slugifies to the identical filename — the exact
	// collision upload_guard.hpp documents filename_for cannot itself detect.
	const auto second = admin::accept_upload(ctx, "robot!tim@hero", png_with_exif());
	CHECK_FALSE(second.empty());
	// Names both keys, so a coach reading the refusal knows which existing
	// entry is in the way and which key they just typed.
	CHECK(second.find("robot.tim.hero") != std::string::npos);
	CHECK(second.find("robot!tim@hero") != std::string::npos);

	// The original entry, and the file it names, are untouched.
	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "robot.tim.hero");
	// No words: an image carries none of its own.
	CHECK(reloaded.document.assets[0].alt_text.empty());
	std::ifstream     in{fixture.media_root / "img/robot-tim-hero.png", std::ios::binary};
	std::stringstream buffer;
	buffer << in.rdbuf();
	CHECK(buffer.str().find("GPSLatitude") == std::string::npos);
}

// Step 8's third mutation: reordering the file write and the manifest save
// does not fail either of the two cases above, because every accepted
// upload in them succeeds at both writes.
//
// It also does not fail on ITS OWN if the failure is "the directory could
// not be created" the way this case constructs it: under a save-before-
// write mutant, validate_manifest's own "does the file referenced by this
// entry exist on disk" check would refuse the candidate anyway, since
// nothing has created img/logo-new.png yet either way — so this case alone
// cannot tell correct code from a reordered mutant apart. It is still worth
// keeping: create_directories failing is a real failure mode.
TEST_CASE("a failed file write leaves no manifest entry behind", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-write-fails"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	// pending/ is where the file is first written, so a regular FILE at that
	// path makes create_directories and the write fail while everything else
	// is fine.
	{
		std::ofstream blocker{fixture.media_root / "pending"};
		blocker << "not a directory";
	}

	auto       ctx      = fixture.context();
	const auto refused  = admin::accept_upload(ctx, "logo.new", valid_png());
	CHECK_FALSE(refused.empty());
	// The file is written BEFORE the manifest entry precisely so this holds: an
	// entry naming a file that does not exist fails validation for the whole
	// document, and one invalid entry disables reconciliation for every
	// category — a broken manifest is a silently disabled takedown.
	CHECK(fixture.manifest.load().document.assets.empty());
}

// The case above cannot distinguish correct ordering from a save-before-
// write mutant, because validate_manifest's own existence check refuses the
// candidate either way when the target path is empty. This closes that gap:
// a STALE file already occupies the exact path filename_for would generate
// — so validate_manifest's existence check has something to find and
// cannot save the day — and the write is made to fail by permissions
// (read-only) rather than a missing directory, so a mutant that ran
// manifest.save() first would find the path already "exists", validate
// cleanly against the stale bytes, and leave a manifest entry behind even
// though accept_upload's own write never actually ran.
TEST_CASE("a failed file write leaves no manifest entry behind, even with a stale file already at the path",
          "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-write-fails-stale"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	// The exact path filename_for("logo.new", image_kind::png) generates, in
	// pending/, where an upload is first written.
	std::filesystem::create_directories(fixture.media_root / "pending");
	const auto target = fixture.media_root / "pending" / "logo-new.png";
	{
		std::ofstream stale{target, std::ios::binary};
		stale << "stale content from an unrelated earlier file";
	}
	// Step 1 writes a temporary in pending/ and renames it over the target,
	// so a read-only target alone no longer stops it. A read-only pending/
	// DIRECTORY does: the temporary cannot be created.
	const auto pending_dir = fixture.media_root / "pending";
	std::filesystem::permissions(pending_dir, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec,
	                             std::filesystem::perm_options::replace);

	auto       ctx      = fixture.context();
	const auto refused  = admin::accept_upload(ctx, "logo.new", valid_png());
	std::filesystem::permissions(pending_dir, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace);
	CHECK_FALSE(refused.empty());
	CHECK(fixture.manifest.load().document.assets.empty());

	// The stale file itself is untouched: accept_upload never got far enough
	// to overwrite it.
	std::ifstream     in{target, std::ios::binary};
	std::stringstream buffer;
	buffer << in.rdbuf();
	CHECK(buffer.str() == "stale content from an unrelated earlier file");
}

// The publish step (pending/ to img/) failing is not a refusal: the entry
// already exists and names the staged file, which is a valid manifest. It is
// an unfinished upload, finished at the next start.
TEST_CASE("an upload whose publish step fails stays listed as unfinished, and the manifest stays valid",
          "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-publish-fails"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	std::filesystem::remove_all(fixture.media_root / "img");
	{
		std::ofstream blocker{fixture.media_root / "img"};
		blocker << "not a directory";
	}

	auto       ctx    = fixture.context();
	const auto result = admin::accept_upload(ctx, "logo.new", valid_png());
	CHECK_FALSE(result.empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.errors.empty());
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].path == "pending/logo-new.png");
	media::manifest_document accepted;
	CHECK(media::validate_manifest(reloaded.document, fixture.media_root, accepted).empty());
}

// ── Review findings (round 2) ───────────────────────────────────────────

// Closes two mutants the collision-check test above cannot: changing
// `asset.key != key` to always compare true (refusing every re-upload, not
// only a genuine collision), and deleting the add-or-replace branch
// entirely so a same-key upload always push_back's a duplicate — the exact
// state the code's own comment says validate_manifest accepts and
// media_db::upsert_asset then resolves arbitrarily.
TEST_CASE("re-uploading under the same key replaces the entry rather than duplicating it, and keeps its credit",
          "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-reupload"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx = fixture.context();

	const auto first = admin::accept_upload(ctx, "robot.tim.hero", valid_png());
	CHECK(first.empty());

	// Words an unmigrated manifest still holds on the image (the only copy
	// the per-place migration copies onto each place).
	auto with_credit = fixture.manifest.load();
	REQUIRE(with_credit.errors.empty());
	REQUIRE(with_credit.document.assets.size() == 1);
	REQUIRE_FALSE(with_credit.document.has_places_section);
	with_credit.document.assets[0].alt_text = "Tim on the field";
	with_credit.document.assets[0].credit   = "A parent photographer";
	REQUIRE(fixture.manifest.save(with_credit.document, with_credit.on_disk_text).ok);

	// Re-uploading under the SAME key is not a collision — it is the same
	// asset being replaced — so this must be accepted, leave exactly one
	// entry, and not silently blank the credit this form never touches.
	const auto second = admin::accept_upload(ctx, "robot.tim.hero", png_with_exif());
	CHECK(second.empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "robot.tim.hero");
	CHECK(reloaded.document.assets[0].alt_text == "Tim on the field");
	CHECK(reloaded.document.assets[0].credit == "A parent photographer");
}

// Every other [upload] case seeds an empty document, so none of them can
// tell a correct load-mutate-save from accept_upload quietly building a
// document out of only what it itself knows about — the screen's own path
// has an equivalent test ("editing an asset does not touch staff or alumni
// entries"); this one is the same contract for accept_upload.
TEST_CASE("an upload sends back the whole manifest document, not just the asset it adds", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-preserves-people"};
	fixture.write_media_file("img/logo.png");

	media::manifest_document seeded;

	asset_entry existing_asset;
	existing_asset.key      = "logo.site";
	existing_asset.path     = "img/logo.png";
	existing_asset.alt_text = "The team logo";
	seeded.assets.push_back(existing_asset);

	staff_entry coach;
	coach.name      = "A Coach";
	coach.role      = "Lead mentor";
	coach.email     = "coach@example.org";
	coach.ordinal   = 1;
	coach.published = true;
	seeded.staff.push_back(coach);

	alumni_entry grad;
	grad.name      = "A Graduate";
	grad.grad_year = 2020;
	grad.team_role = "Captain";
	grad.published = true;
	seeded.alumni.push_back(grad);

	media_item_entry item;
	item.album     = "2025";
	item.asset_key = "logo.site";
	item.caption   = "At the regional";
	item.year      = 2025;
	item.ordinal   = 1;
	item.words.alt_text = "A described photo";
	seeded.media_items.push_back(item);

	REQUIRE(fixture.seed_manifest(seeded).ok);
	REQUIRE(fixture.media.load_staff(false).size() == 1);
	REQUIRE(fixture.media.load_alumni(false).size() == 1);

	auto       ctx      = fixture.context();
	const auto rejected = admin::accept_upload(ctx, "robot.tim.hero", valid_png());
	CHECK(rejected.empty());

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.staff.size() == 1);
	REQUIRE(reloaded.document.alumni.size() == 1);
	REQUIRE(reloaded.document.media_items.size() == 1);
	CHECK(reloaded.document.staff[0].name == "A Coach");
	CHECK(reloaded.document.alumni[0].name == "A Graduate");
	CHECK(reloaded.document.media_items[0].asset_key == "logo.site");
	// The pre-existing asset survives alongside the one this upload added.
	CHECK(reloaded.document.assets.size() == 2);

	// And derived back into the database by the same rescan that would have
	// pruned them had the document sent to save() been built from only
	// what accept_upload itself knows about.
	CHECK(fixture.media.load_staff(false).size() == 1);
	CHECK(fixture.media.load_alumni(false).size() == 1);
}

// Finding 1: WFileUpload renders a <form> wrapping the real <input
// type=file> under Ajax, and that <form>'s own id is the widget's id — a
// for="upload-file" pointing at it resolves to a non-labelable element, so
// the input would have no accessible name at all in the one mode uploading
// actually works. This pins the fix: the label WRAPS the control, so the
// association is implicit and holds regardless of what WFileUpload renders
// its <input> inside of.
TEST_CASE("the upload file control is nested inside its own label, not pointed at by a for=",
          "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-label"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	// Every <label>...</label> block on the screen — there are several,
	// from add_form_field's setBuddy() wiring on the other fields — so the
	// one that matters is found by content, not by position.
	std::vector<std::string> label_blocks;
	std::size_t              pos = 0;
	while(true)
	{
		const auto start = html.find("<label", pos);
		if(start == std::string::npos)
		{
			break;
		}
		const auto end = html.find("</label>", start);
		REQUIRE(end != std::string::npos);
		label_blocks.push_back(html.substr(start, end - start));
		pos = end + 8;
	}

	const auto file_label =
	  std::find_if(label_blocks.begin(), label_blocks.end(),
	               [](const std::string& block) { return block.find("upload-file") != std::string::npos; });
	REQUIRE(file_label != label_blocks.end());

	CHECK(file_label->find("Image file") != std::string::npos);
	CHECK(file_label->find("type=\"file\"") != std::string::npos);
	// No for= on this label: the association is by nesting, not by id.
	CHECK(file_label->find(" for=") == std::string::npos);
}

TEST_CASE("a failure clears the confirmation from the press before it", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-live-cleared"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	fixture.write_media_file("img/banner.png");

	auto        document = with_one_asset();
	asset_entry second;
	second.key      = "banner.site";
	second.path     = "img/banner.png";
	document.assets.push_back(second);
	media_item_entry banner_item;
	banner_item.album          = "2025";
	banner_item.asset_key      = "banner.site";
	banner_item.year           = 2025;
	banner_item.ordinal        = 1;
	banner_item.words.alt_text = "The team banner at the regional";
	document.media_items.push_back(banner_item);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	// A success first, so the live region has something in it.
	click(*widget, "asset-delete-logo.site");
	click(*widget, "asset-delete-confirm-logo.site-action");
	REQUIRE_FALSE(text_of(*widget, "media-editor-live").empty());

	// Then a failure, on the other asset. Someone else empties the manifest
	// between the two presses, so the save has nothing to write to.
	media::manifest_document emptied;
	REQUIRE(fixture.manifest.save(emptied, fixture.manifest.load().on_disk_text).ok);

	type_into(*widget, "item-caption-banner-site--2025", "An edit aimed at something about to vanish");
	click(*widget, "item-save-banner-site--2025");

	// The failure is reported...
	const auto summary = text_of(*widget, "media-editor-summary");
	CHECK_FALSE(summary.empty());

	// ...and the confirmation from the previous press is GONE. It used to
	// survive: add_live_region never hides its element, and only
	// attachment_review.cpp's report() cleared it, so on this screen and ten
	// others a failure rendered directly beside "Deleted the image …" from a
	// moment earlier. The pair reads as though the action both worked and did
	// not. status_region::report() is what now makes the two exclusive.
	CHECK(text_of(*widget, "media-editor-live").empty());
}

// ── Project C, task 1: deleting an entry deletes its file ───────────────

TEST_CASE("deleting an asset deletes its file", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-delete-file"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "asset-delete-logo.site");
	click(*widget, "asset-delete-confirm-logo.site-action");

	CHECK(fixture.manifest.load().document.assets.empty());
	// img/ is served straight from disk, so a file left behind would still be
	// reachable by anyone who knew its address.
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img/logo.png"));

	const auto confirmation = text_of(*widget, "media-editor-live");
	CHECK(confirmation.find("image file was deleted") != std::string::npos);
	CHECK(confirmation.find("still in the media store") == std::string::npos);
	CHECK(text_of(*widget, "media-editor-summary").empty());
}

TEST_CASE("deleting an image removes every place whose words were written for it, in the same save",
          "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-delete-places"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	fixture.write_media_file("img/other.png");
	auto        document = with_one_asset();
	asset_entry other    = document.assets[0];
	other.key            = "other.image";
	other.path           = "img/other.png";
	document.assets.push_back(other);
	document.has_places_section = true;
	// A stale place: a robot that shows another image now, whose words were
	// written for the logo.
	document.places.push_back({.key = {media::place_kind::robot, 41}, .image_key = "logo.site",
	                           .words = {.alt_text = "Old words for the logo", .credit = {}, .decorative = false}});
	document.places.push_back({.key = {media::place_kind::sponsor, 7}, .image_key = "other.image",
	                           .words = {.alt_text = "Kept words", .credit = {}, .decorative = false}});
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);
	click(*widget, "asset-delete-logo.site");
	click(*widget, "asset-delete-confirm-logo.site-action");

	const auto loaded = fixture.manifest.load();
	CHECK(loaded.errors.empty());
	REQUIRE(loaded.document.places.size() == 1);
	CHECK(loaded.document.places[0].image_key == "other.image");
	CHECK(loaded.on_disk_text.find("Old words for the logo") == std::string::npos);
	CHECK_FALSE(fixture.media.find_place({media::place_kind::robot, 41}).has_value());
}

TEST_CASE("a file another entry names is kept", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-delete-shared"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	auto        document = with_one_asset();
	asset_entry twin     = document.assets[0];
	twin.key             = "logo.footer";
	document.assets.push_back(twin);
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx = fixture.context();
	CHECK(admin::delete_asset_and_file(ctx, "logo.footer").empty());

	// The remaining entry still names the file, so deleting it would leave
	// an entry pointing at nothing — a manifest error, which disables every
	// takedown.
	CHECK(std::filesystem::exists(fixture.media_root / "img/logo.png"));
	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.errors.empty());
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].key == "logo.site");

	// And the screen says so: put the twin back and delete it through Delete.
	auto again = reloaded.document;
	again.assets.push_back(twin);
	REQUIRE(fixture.manifest.save(again, reloaded.on_disk_text).ok);
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);
	click(*widget, "asset-delete-logo.footer");
	click(*widget, "asset-delete-confirm-logo.footer-action");
	CHECK(std::filesystem::exists(fixture.media_root / "img/logo.png"));
	CHECK(text_of(*widget, "media-editor-live").find("kept") != std::string::npos);
}

TEST_CASE("re-uploading an existing key replaces its image", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-replaces-image"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);

	const std::string second_image = decodable_png(0x10);

	auto ctx = fixture.context();
	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", valid_png()).empty());
	REQUIRE(admin::accept_upload(ctx, "robot.tim.hero", second_image).empty());

	std::ifstream     in{fixture.media_root / "img/robot-tim-hero.png", std::ios::binary};
	std::stringstream buffer;
	buffer << in.rdbuf();
	CHECK(buffer.str() == media::shrink_image(second_image).bytes);
	CHECK(buffer.str() != media::shrink_image(valid_png()).bytes);

	const auto reloaded = fixture.manifest.load();
	REQUIRE(reloaded.document.assets.size() == 1);
	CHECK(reloaded.document.assets[0].path == "img/robot-tim-hero.png");
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "pending/robot-tim-hero.png"));
}

// An unfinished upload interrupted after step 3 has a copy in img/ too, which
// is served; deleting its entry must not leave that copy reachable.
TEST_CASE("deleting an unfinished upload deletes its published copy too", "[media_editor]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-delete-unfinished"};
	std::filesystem::create_directories(fixture.media_root / "pending");
	fixture.write_media_file("pending/logo.png");
	fixture.write_media_file("img/logo.png");
	auto document              = with_one_asset();
	document.assets[0].path    = "pending/logo.png";
	REQUIRE(fixture.seed_manifest(document).ok);

	auto ctx = fixture.context();
	CHECK(admin::delete_asset_and_file(ctx, "logo.site").empty());

	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "pending/logo.png"));
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img/logo.png"));
}

// ── The dashboard's review actions ───────────────────────────────────────
// delete_unlisted_file, adopt_unlisted_file and remove_unused_image each
// re-read the manifest when they are pressed, so a row someone else resolved
// meanwhile is refused rather than acted on.

namespace
{
	void write_bytes_to(const std::filesystem::path& path, const std::string& bytes)
	{
		std::filesystem::create_directories(path.parent_path());
		std::ofstream out{path, std::ios::binary | std::ios::trunc};
		out << bytes;
	}

	std::string bytes_of(const std::filesystem::path& path)
	{
		std::ifstream     in{path, std::ios::binary};
		std::stringstream buffer;
		buffer << in.rdbuf();
		return buffer.str();
	}

	const asset_entry* find_asset(const media::manifest_document& doc, const std::string& key)
	{
		for(const auto& asset: doc.assets)
		{
			if(asset.key == key)
			{
				return &asset;
			}
		}
		return nullptr;
	}
} // namespace

TEST_CASE("deleting an unlisted file removes it", "[media_editor][review]")
{
	editor_fixture fixture{"review-delete"};
	write_bytes_to(fixture.media_root / "img" / "stray.png", valid_png());
	write_bytes_to(fixture.media_root / "pending" / "half.png.uploading", "partial");
	auto ctx = fixture.context();

	CHECK(admin::delete_unlisted_file(ctx, "img/stray.png").empty());
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / "stray.png"));

	CHECK(admin::delete_unlisted_file(ctx, "pending/half.png.uploading").empty());
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "pending" / "half.png.uploading"));
	CHECK(unlisted_paths(fixture).empty());
}

TEST_CASE("deleting a file that became listed meanwhile is refused and deletes nothing", "[media_editor][review]")
{
	editor_fixture fixture{"review-delete-listed"};
	fixture.write_media_file("img/logo.png");
	write_bytes_to(fixture.media_root / "img" / "other.png", "other");
	auto ctx = fixture.context();

	// Listed by someone else between the dashboard's render and this press.
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);

	const auto refusal = admin::delete_unlisted_file(ctx, "img/logo.png");
	CHECK_FALSE(refusal.empty());
	CHECK(refusal.find("logo.site") != std::string::npos);
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "other.png"));

	SECTION("a symlink to a listed file is the listed file")
	{
		std::filesystem::create_symlink(fixture.media_root / "img" / "logo.png", fixture.media_root / "img" / "alias.png");
		CHECK_FALSE(admin::delete_unlisted_file(ctx, "img/alias.png").empty());
		CHECK(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
	}

	SECTION("a file already gone is refused, saying so")
	{
		const auto gone = admin::delete_unlisted_file(ctx, "img/never-there.png");
		CHECK(gone.find("no longer") != std::string::npos);
		CHECK_FALSE(admin::is_still_unlisted(ctx, "img/never-there.png"));
	}

	SECTION("a path out of img/ and pending/ is refused")
	{
		CHECK_FALSE(admin::delete_unlisted_file(ctx, "manifest.json").empty());
		CHECK_FALSE(admin::delete_unlisted_file(ctx, "img/../manifest.json").empty());
		CHECK(std::filesystem::exists(fixture.media_root / "manifest.json"));
	}
}

TEST_CASE("adopting strips metadata and lists the file under its key", "[media_editor][review]")
{
	editor_fixture fixture{"review-adopt"};
	auto           ctx = fixture.context();

	SECTION("a file in img/ keeps its name")
	{
		write_bytes_to(fixture.media_root / "img" / "Found Photo.png", png_with_exif());
		CHECK(admin::adopt_unlisted_file(ctx, "img/Found Photo.png", " found.photo ")
		        .empty());

		const auto  doc   = fixture.manifest.load().document;
		const auto* entry = find_asset(doc, "found.photo");
		REQUIRE(entry != nullptr);
		CHECK(entry->path == "img/Found Photo.png");
		// An adopted image is given no words: each place describes it.
		CHECK(entry->alt_text.empty());
		CHECK(entry->credit.empty());
		const auto bytes = bytes_of(fixture.media_root / "img" / "Found Photo.png");
		CHECK(bytes.find("eXIf") == std::string::npos);
		CHECK(bytes.find("GPSLatitude") == std::string::npos);
		CHECK(media::sniff(bytes).has_value());
		CHECK(unlisted_paths(fixture).empty());
		CHECK_FALSE(admin::is_still_unlisted(ctx, "img/Found Photo.png"));
	}

	SECTION("a file in pending/ is finished into img/")
	{
		write_bytes_to(fixture.media_root / "pending" / "left.png", png_with_exif());
		CHECK(admin::adopt_unlisted_file(ctx, "pending/left.png", "left.over").empty());

		const auto  doc   = fixture.manifest.load().document;
		const auto* entry = find_asset(doc, "left.over");
		REQUIRE(entry != nullptr);
		CHECK(entry->path == "img/left.png");
		CHECK_FALSE(std::filesystem::exists(fixture.media_root / "pending" / "left.png"));
		CHECK(bytes_of(fixture.media_root / "img" / "left.png").find("GPSLatitude") == std::string::npos);
		CHECK(unlisted_paths(fixture).empty());
	}

	SECTION("a pending/ file whose img/ name is taken is refused and nothing changes")
	{
		write_bytes_to(fixture.media_root / "pending" / "logo.png", valid_png());
		fixture.write_media_file("img/logo.png");
		REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
		CHECK_FALSE(admin::adopt_unlisted_file(ctx, "pending/logo.png", "new.key").empty());
		CHECK(bytes_of(fixture.media_root / "img" / "logo.png") == "a real file");
		CHECK(find_asset(fixture.manifest.load().document, "new.key") == nullptr);
	}

	SECTION("a file that became listed meanwhile is refused")
	{
		fixture.write_media_file("img/logo.png");
		REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
		CHECK_FALSE(admin::adopt_unlisted_file(ctx, "img/logo.png", "second.key").empty());
		CHECK(find_asset(fixture.manifest.load().document, "second.key") == nullptr);
		CHECK(bytes_of(fixture.media_root / "img" / "logo.png") == "a real file");
	}
}

TEST_CASE("adopting under an existing key is refused, naming it", "[media_editor][review]")
{
	editor_fixture fixture{"review-adopt-key"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
	write_bytes_to(fixture.media_root / "img" / "stray.png", png_with_exif());
	auto ctx = fixture.context();

	const auto refusal = admin::adopt_unlisted_file(ctx, "img/stray.png", "logo.site");
	CHECK(refusal.find("\"logo.site\"") != std::string::npos);

	// Nothing changed: the entry still names its own file, and the stray is
	// still stray, unrewritten.
	const auto* entry = find_asset(fixture.manifest.load().document, "logo.site");
	REQUIRE(entry != nullptr);
	CHECK(entry->path == "img/logo.png");
	CHECK(bytes_of(fixture.media_root / "img" / "stray.png") == png_with_exif());
}

TEST_CASE("adopting a file of no image type, or one over 8 MB, is refused with the rule it broke",
          "[media_editor][review]")
{
	editor_fixture fixture{"review-adopt-rules"};
	auto           ctx = fixture.context();

	write_bytes_to(fixture.media_root / "img" / "drawing.gif", "GIF89a not one of the four");
	const auto gif = admin::adopt_unlisted_file(ctx, "img/drawing.gif", "drawing");
	CHECK(gif == "That file is not a JPEG, PNG, WebP or SVG. The name it was given does not decide this — the "
	             "contents do.");
	CHECK(admin::check_adoption(ctx, "img/drawing.gif").refusal == gif);

	std::string big = valid_png();
	big.resize(media::max_upload_bytes + 1, '\0');
	write_bytes_to(fixture.media_root / "img" / "huge.png", big);
	const auto huge = admin::adopt_unlisted_file(ctx, "img/huge.png", "huge");
	CHECK(huge.find("larger than 8 MB") != std::string::npos);
	CHECK(admin::check_adoption(ctx, "img/huge.png").refusal.find("larger than 8 MB") != std::string::npos);

	write_bytes_to(fixture.media_root / "img" / "fine.png", valid_png());
	CHECK(admin::check_adoption(ctx, "img/fine.png").refusal.empty());

	// Nothing was listed, and nothing was deleted.
	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK(unlisted_paths(fixture).size() == 3);

	// No alt text is asked: a file within the rules is adopted with none.
	CHECK(admin::adopt_unlisted_file(ctx, "img/fine.png", "fine").empty());
}

TEST_CASE("uploading an SVG with an embedded image reports the note", "[media_editor][upload][svg]")
{
	editor_fixture fixture{"upload-svg-note"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	auto ctx = fixture.context();

	const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\"><image href=\"#x\" width=\"1\" height=\"1\"/>"
	                        "<rect width=\"2\" height=\"2\"/><image/></svg>";
	std::vector<std::string> notes;
	REQUIRE(admin::accept_upload(ctx, "sponsor.acme.logo", svg, admin::existing_key::replace, &notes)
	          .empty());
	CHECK(notes == std::vector<std::string>{"an embedded picture"});
	CHECK(admin::notes_sentence(notes) == "Removed from the SVG: an embedded picture.");

	const auto  document = fixture.manifest.load().document;
	const auto* entry    = find_asset(document, "sponsor.acme.logo");
	REQUIRE(entry != nullptr);
	CHECK(entry->path == "img/sponsor-acme-logo.svg");
	const auto stored = bytes_of(fixture.media_root / entry->path);
	CHECK(stored.find("<image") == std::string::npos);
	CHECK(stored.find("<rect") != std::string::npos);

	// A refusal hands back no notes, even when the cleaner had some.
	std::vector<std::string> refused_notes{"left alone"};
	CHECK_FALSE(admin::accept_upload(ctx, "   ", svg, admin::existing_key::replace, &refused_notes).empty());
	CHECK(refused_notes == std::vector<std::string>{"left alone"});
}

TEST_CASE("notes_sentence joins the notes, and says nothing for none", "[media_editor][svg]")
{
	CHECK(admin::notes_sentence({}).empty());
	CHECK(admin::notes_sentence({"an embedded picture", "a font"}) == "Removed from the SVG: an embedded picture; a font.");
}

TEST_CASE("adopting an unlisted SVG with script is refused with the script sentence", "[media_editor][review][svg]")
{
	editor_fixture fixture{"review-adopt-svg-script"};
	auto           ctx = fixture.context();

	const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\"><script>alert(1)</script>"
	                        "<rect width=\"1\" height=\"1\"/></svg>";
	write_bytes_to(fixture.media_root / "img" / "logo.svg", svg);
	// It is an SVG by its bytes, so the popup offers adoption; the cleaner is
	// what refuses it.
	CHECK(admin::check_adoption(ctx, "img/logo.svg").refusal.empty());
	std::vector<std::string> notes;
	CHECK(admin::adopt_unlisted_file(ctx, "img/logo.svg", "logo", &notes) ==
	      "This SVG contains script, which the site does not accept.");
	CHECK(notes.empty());
	// Nothing listed, and the file is as it was.
	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK(bytes_of(fixture.media_root / "img" / "logo.svg") == svg);
}

TEST_CASE("adopting an unlisted SVG cleans it and hands back the notes, wherever <svg> starts in its first 4 KB",
          "[media_editor][review][svg]")
{
	editor_fixture fixture{"review-adopt-svg"};
	auto           ctx = fixture.context();

	// "<svg" three thousand bytes in, behind an editor's comment: the
	// first-bytes read that decides whether this can be adopted must read
	// media::sniff_prefix_bytes, not a handful.
	const auto svg = "<!--" + std::string(3000, 'x') +
	                 "--><svg xmlns=\"http://www.w3.org/2000/svg\"><metadata>/home/coach/logo.svg</metadata>"
	                 "<a href=\"https://example.org/\"><rect width=\"1\" height=\"1\"/></a></svg>";
	write_bytes_to(fixture.media_root / "img" / "logo.svg", svg);
	CHECK(admin::check_adoption(ctx, "img/logo.svg").refusal.empty());

	std::vector<std::string> notes;
	REQUIRE(admin::adopt_unlisted_file(ctx, "img/logo.svg", "logo", &notes).empty());
	CHECK(notes == std::vector<std::string>{"a link"});
	const auto cleaned = bytes_of(fixture.media_root / "img" / "logo.svg");
	CHECK(cleaned.find("/home/coach") == std::string::npos);
	CHECK(cleaned.find("xxxx") == std::string::npos);
	CHECK(cleaned.find("<rect") != std::string::npos);
	CHECK(find_asset(fixture.manifest.load().document, "logo") != nullptr);
}

TEST_CASE("adopting an unlisted WebP strips its EXIF", "[media_editor][review][webp]")
{
	editor_fixture fixture{"review-adopt-webp"};
	auto           ctx = fixture.context();

	// A real WebP carrying EXIF (an orientation tag), made by libvips: the
	// adoption now decodes and re-encodes the picture.
	media::init_vips();
	VipsImage* picture = nullptr;
	REQUIRE(vips_black(&picture, 64, 48, "bands", 3, nullptr) == 0);
	vips_image_set_int(picture, VIPS_META_ORIENTATION, 1);
	vips_image_set_string(picture, "exif-ifd0-Make", "GPSLatitude 41.8781");
	void*       encoded = nullptr;
	std::size_t encoded_size = 0;
	REQUIRE(vips_webpsave_buffer(picture, &encoded, &encoded_size, nullptr) == 0);
	g_object_unref(picture);
	const std::string webp(static_cast<const char*>(encoded), encoded_size);
	g_free(encoded);
	REQUIRE(webp.find("EXIF") != std::string::npos);
	write_bytes_to(fixture.media_root / "img" / "field.webp", webp);
	std::vector<std::string> notes{"stale"};
	REQUIRE(admin::adopt_unlisted_file(ctx, "img/field.webp", "field.photo", &notes).empty());
	CHECK(notes.empty());

	const auto stripped = bytes_of(fixture.media_root / "img" / "field.webp");
	CHECK(media::sniff(stripped) == media::image_kind::webp);
	CHECK(stripped.find("EXIF") == std::string::npos);
	CHECK(stripped.find("GPSLatitude") == std::string::npos);
}

TEST_CASE("removing an unused image deletes entry and file", "[media_editor][review]")
{
	editor_fixture fixture{"review-remove"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
	auto ctx = fixture.context();

	REQUIRE(admin::is_still_unused(ctx, "logo.site"));
	CHECK(admin::remove_unused_image(ctx, "logo.site").empty());
	CHECK(find_asset(fixture.manifest.load().document, "logo.site") == nullptr);
	CHECK_FALSE(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
	CHECK_FALSE(admin::is_still_unused(ctx, "logo.site"));

	// Gone already: refused, saying so.
	CHECK(admin::remove_unused_image(ctx, "logo.site").find("no longer") != std::string::npos);
}

// Two coaches acting at the same moment, through the CMS, on different
// entries. Each action loads the manifest fresh and saves straight away, so
// neither is working from a stale screen and neither may be refused: a
// "changed on disk" refusal is for a hand edit, not for another CMS write.
// It used to be possible, because nothing stopped another save from landing
// between an action's load() and its save(); the e2e suite hit it as a flaky
// dashboard removal (admin.spec.ts against a11y-states.spec.ts, each removing
// its own unused image). The other coach here is a thread that keeps saving
// an unrelated edit through the same writer, the way a second session does.
TEST_CASE("deleting an unlisted file waits for a CMS save in progress, and refuses if it listed the file",
          "[media_editor][review]")
{
	editor_fixture fixture{"review-delete-concurrent"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	auto ctx = fixture.context();
	REQUIRE(admin::is_still_unlisted(ctx, "img/logo.png"));

	std::string       refusal;
	std::atomic<bool> finished{false};
	std::thread       remover;
	{
		// Another coach's adopt, from its load to its save.
		const auto held = fixture.manifest.hold_writes();
		remover         = std::thread{[&]
		{
			refusal = admin::delete_unlisted_file(ctx, "img/logo.png");
			finished.store(true);
		}};
		// Long enough for an unguarded delete to check and remove.
		std::this_thread::sleep_for(std::chrono::milliseconds{200});
		CHECK_FALSE(finished.load());
		CHECK(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));

		auto loaded = fixture.manifest.load();
		loaded.document.assets.push_back(
		  asset_entry{.key = "logo.site", .path = "img/logo.png", .alt_text = "The team logo"});
		// CHECK, not REQUIRE: a throw here would leave the thread unjoined.
		CHECK(fixture.manifest.save(loaded.document, loaded.on_disk_text).ok);
	}
	remover.join();

	CHECK(refusal.find("logo.site") != std::string::npos);
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
}

TEST_CASE("an upload stages its file only once it holds the manifest's writes", "[media_editor][upload][review]")
{
	// Two uploads under different keys that slugify alike both stage
	// pending/<same file>. Staged before the lock, the second rename replaced
	// the first's bytes, and the first then published the other's photo under
	// its own key (review #15). Staged under it, the second finds the first's
	// entry and is refused before it writes.
	editor_fixture fixture{"upload-stage-locked"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	auto ctx = fixture.context();

	std::string       refusal{"not run"};
	std::atomic<bool> finished{false};
	std::thread       uploader;
	{
		const auto held = fixture.manifest.hold_writes();
		uploader        = std::thread{[&]
		{
			refusal = admin::accept_upload(ctx, "robot.tim.hero", valid_png());
			finished.store(true);
		}};
		std::this_thread::sleep_for(std::chrono::milliseconds{200});
		CHECK_FALSE(finished.load());
		CHECK_FALSE(std::filesystem::exists(fixture.media_root / "pending"));
	}
	uploader.join();
	CHECK(refusal.empty());
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "robot-tim-hero.png"));
}

TEST_CASE("removing an unused image is never refused because another CMS save landed meanwhile",
          "[media_editor][review]")
{
	editor_fixture fixture{"review-remove-concurrent"};
	constexpr int  images = 60;
	auto           document = with_one_asset();
	for(int i = 0; i < images; ++i)
	{
		const auto file = "img/unused-" + std::to_string(i) + ".png";
		fixture.write_media_file(file);
		document.assets.push_back(
		  asset_entry{.key = "unused." + std::to_string(i), .path = file, .alt_text = "An unused image"});
	}
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(document).ok);
	auto ctx = fixture.context();

	std::atomic<bool> stop{false};
	std::atomic<int>  other_saves{0};
	std::atomic<int>  other_refusals{0};
	std::thread       other_coach{[&]
	{
		bool toggle = false;
		while(!stop.load())
		{
			{
				// As every CMS change does (media_editor_screen::apply and the
				// rest), so this coach is not refused either.
				const auto held   = fixture.manifest.hold_writes();
				auto       loaded = fixture.manifest.load();
				for(auto& asset: loaded.document.assets)
				{
					if(asset.key == "logo.site")
					{
						asset.credit = toggle ? "One photographer" : "Another photographer";
					}
				}
				toggle = !toggle;
				if(fixture.manifest.save(loaded.document, loaded.on_disk_text).ok)
				{
					++other_saves;
				}
				else
				{
					++other_refusals;
				}
			}
			// A breath between changes, as a person's clicks have: a thread
			// that re-takes the lock the instant it lets go can starve the
			// remover's wait for it outright.
			std::this_thread::sleep_for(std::chrono::microseconds{200});
		}
	}};

	std::vector<std::string> refusals;
	for(int i = 0; i < images; ++i)
	{
		if(auto error = admin::remove_unused_image(ctx, "unused." + std::to_string(i)); !error.empty())
		{
			refusals.push_back(std::move(error));
		}
	}
	stop.store(true);
	other_coach.join();

	// The other coach really was writing meanwhile, or this proves nothing.
	CHECK(other_saves.load() > 0);
	CHECK(other_refusals.load() == 0);
	CHECK(refusals.empty());
	if(!refusals.empty())
	{
		UNSCOPED_INFO(refusals.size() << " refused, the first: " << refusals.front());
	}
	const auto after = fixture.manifest.load().document;
	CHECK(after.assets.size() == 1);
}

TEST_CASE("removing an image that became used meanwhile is refused and removes nothing", "[media_editor][review]")
{
	editor_fixture fixture{"review-remove-used"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
	auto ctx = fixture.context();

	// Someone else points a page at it between the render and this press.
	section_entry section;
	section.page_id   = fixture.add_page("uses-logo", true);
	section.ordinal   = 1;
	section.type      = "hero";
	section.asset_key = "logo.site";
	fixture.content.add_section(section);

	CHECK_FALSE(admin::is_still_unused(ctx, "logo.site"));
	const auto refusal = admin::remove_unused_image(ctx, "logo.site");
	CHECK(refusal.find("now used") != std::string::npos);
	CHECK(find_asset(fixture.manifest.load().document, "logo.site") != nullptr);
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
}

TEST_CASE("a refusal that is not a resolution keeps the row on its list", "[media_editor][review]")
{
	editor_fixture fixture{"review-still"};
	auto           ctx = fixture.context();

	SECTION("a symlink in img/ leading outside it")
	{
		write_bytes_to(fixture.media_root / "outside.png", valid_png());
		std::filesystem::create_symlink(fixture.media_root / "outside.png", fixture.media_root / "img" / "link.png");
		CHECK_FALSE(admin::delete_unlisted_file(ctx, "img/link.png").empty());
		CHECK(admin::is_still_unlisted(ctx, "img/link.png"));
		CHECK(std::filesystem::exists(fixture.media_root / "outside.png"));
	}

	SECTION("a manifest that does not parse")
	{
		write_bytes_to(fixture.media_root / "img" / "stray.png", valid_png());
		fixture.write_media_file("img/logo.png");
		REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
		write_bytes_to(fixture.media_root / "manifest.json", "{ not json");

		CHECK_FALSE(admin::delete_unlisted_file(ctx, "img/stray.png").empty());
		CHECK(admin::is_still_unlisted(ctx, "img/stray.png"));
		CHECK_FALSE(admin::remove_unused_image(ctx, "logo.site").empty());
		CHECK(admin::is_still_unused(ctx, "logo.site"));
	}
}

TEST_CASE("adopting a file with a short name in img/ works", "[media_editor][review]")
{
	editor_fixture fixture{"review-adopt-short"};
	write_bytes_to(fixture.media_root / "img" / "ab", valid_png());
	auto ctx = fixture.context();

	CHECK(admin::adopt_unlisted_file(ctx, "img/ab", "short.name").empty());
	const auto* entry = find_asset(fixture.manifest.load().document, "short.name");
	REQUIRE(entry != nullptr);
	CHECK(entry->path == "img/ab");
}

// F5: a crashed adoption's temporary is no image to list: adopted, it would
// publish as img/<file>.adopting.
TEST_CASE("an adoption's leftover temporary can only be deleted", "[media_editor][review]")
{
	editor_fixture fixture{"review-adopting-temporary"};
	write_bytes_to(fixture.media_root / "pending" / "stray.png.adopting", valid_png());
	auto ctx = fixture.context();

	const auto check = admin::check_adoption(ctx, "pending/stray.png.adopting");
	CHECK(check.only_delete);
	CHECK_FALSE(check.gone);
	CHECK(check.refusal.find("temporary file") != std::string::npos);
	CHECK_FALSE(admin::adopt_unlisted_file(ctx, "pending/stray.png.adopting", "stray").empty());
	CHECK(fixture.manifest.load().document.assets.empty());
}

// F6: "can only be deleted" is for a file that is there and breaks the upload
// rules — never for one that is gone or listed now.
TEST_CASE("check_adoption tells a file that breaks the rules from one that is gone", "[media_editor][review]")
{
	editor_fixture fixture{"review-adoption-check"};
	write_bytes_to(fixture.media_root / "img" / "drawing.gif", "GIF89a not one of the four");
	write_bytes_to(fixture.media_root / "img" / "fine.png", valid_png());
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(with_one_asset()).ok);
	auto ctx = fixture.context();

	const auto gif = admin::check_adoption(ctx, "img/drawing.gif");
	CHECK(gif.only_delete);
	CHECK_FALSE(gif.gone);

	const auto missing = admin::check_adoption(ctx, "img/never-there.png");
	CHECK_FALSE(missing.only_delete);
	CHECK(missing.gone);
	CHECK(missing.refusal.find("no longer there") != std::string::npos);

	const auto listed = admin::check_adoption(ctx, "img/logo.png");
	CHECK_FALSE(listed.only_delete);
	CHECK(listed.gone);

	const auto fine = admin::check_adoption(ctx, "img/fine.png");
	CHECK(fine.refusal.empty());
	CHECK_FALSE(fine.only_delete);
	CHECK_FALSE(fine.gone);
}

namespace
{
	media::manifest_document one_photo_in_two_albums()
	{
		auto document = with_one_asset();
		for(const auto& [album, caption, year]: {std::tuple{"2025", "Caption A", 2025}, {"2024", "Caption B", 2024}})
		{
			media_item_entry item;
			item.album     = album;
			item.asset_key = "logo.site";
			item.caption   = caption;
			item.year      = year;
			item.ordinal   = 1;
			item.words.alt_text = "A described photo";
			document.media_items.push_back(item);
		}
		return document;
	}

	void collect_ids(Wt::WWidget& root, std::vector<std::string>& ids)
	{
		if(!root.id().empty())
		{
			ids.push_back(root.id());
		}
		for(auto* const child: root.children())
		{
			if(child != nullptr)
			{
				collect_ids(*child, ids);
			}
		}
	}

	std::string caption_for(editor_fixture& fixture, const std::string& album)
	{
		for(const auto& item: fixture.manifest.load().document.media_items)
		{
			if(item.asset_key == "logo.site" && item.album == album)
			{
				return item.caption;
			}
		}
		return "<absent>";
	}
} // namespace

TEST_CASE("a photo in two albums renders two rows with distinct ids", "[media_editor][gallery]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-two-albums-ids"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(one_photo_in_two_albums()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	CHECK(find_by_id<Wt::WWidget>(*widget, "item-save-logo-site--2025") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "item-save-logo-site--2024") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "item-delete-logo-site--2025") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "item-delete-logo-site--2024") != nullptr);

	std::vector<std::string> ids;
	collect_ids(*widget, ids);
	std::ranges::sort(ids);
	CHECK(std::ranges::adjacent_find(ids) == ids.end());
}

TEST_CASE("Save on one album's row edits only that entry", "[media_editor][gallery]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-two-albums-save"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(one_photo_in_two_albums()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "item-caption-logo-site--2024", "Edited B");
	click(*widget, "item-save-logo-site--2024");

	CHECK(caption_for(fixture, "2024") == "Edited B");
	CHECK(caption_for(fixture, "2025") == "Caption A");
}

TEST_CASE("Delete on one album's row removes only that entry", "[media_editor][gallery]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-two-albums-delete"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(one_photo_in_two_albums()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "item-delete-logo-site--2024");
	click(*widget, "item-delete-confirm-logo-site--2024-action");

	CHECK(caption_for(fixture, "2024") == "<absent>");
	CHECK(caption_for(fixture, "2025") == "Caption A");
}

TEST_CASE("a gallery entry's Delete asks in the screen's popup, and only its action removes the entry",
          "[media_editor][gallery]")
{
	// The entry's caption, year and order go with it, so one press never
	// does it (the partner's ruling, 2026-12-03); the image stays listed.
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-two-albums-delete-asks"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(one_photo_in_two_albums()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "item-delete-logo-site--2024");
	CHECK(caption_for(fixture, "2024") == "Caption B");
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "media-confirm");
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "Remove \"logo.site\" from the album \"2024\"?");
	const auto words = render(*dialog);
	CHECK(words.find("Its caption, year and order in that album are removed with it.") != std::string::npos);
	CHECK(words.find("The image itself stays on the site") != std::string::npos);
	auto* const safe = find_by_id<Wt::WPushButton>(*widget, "item-delete-confirm-logo-site--2024-safe");
	REQUIRE(safe != nullptr);
	CHECK(safe->text().toUTF8() == "Cancel");
	auto* const action = find_by_id<Wt::WPushButton>(*widget, "item-delete-confirm-logo-site--2024-action");
	REQUIRE(action != nullptr);
	CHECK(action->text().toUTF8() == "Remove from album");
	CHECK(action->hasStyleClass("button-destructive"));

	click(*widget, "item-delete-confirm-logo-site--2024-safe");
	CHECK_FALSE(dialog->is_open());
	CHECK(caption_for(fixture, "2024") == "Caption B");

	click(*widget, "item-delete-logo-site--2024");
	click(*widget, "item-delete-confirm-logo-site--2024-action");
	CHECK(caption_for(fixture, "2024") == "<absent>");
	CHECK(caption_for(fixture, "2025") == "Caption A");
	// The image itself stays listed, and its file stays.
	CHECK(fixture.manifest.load().document.assets.size() == 1);
	CHECK(std::filesystem::exists(fixture.media_root / "img" / "logo.png"));
}

TEST_CASE("without JavaScript a gallery entry's Delete asks in its row, with the same ids", "[media_editor][gallery]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication app{environment};

	editor_fixture fixture{"media-two-albums-delete-plain"};
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(one_photo_in_two_albums()).ok);

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	click(*widget, "item-delete-logo-site--2024");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "media-confirm")->is_open());
	CHECK(caption_for(fixture, "2024") == "Caption B");
	auto* const row = find_by_id<Wt::WWidget>(*widget, "item-form-logo-site--2024");
	REQUIRE(row != nullptr);
	CHECK(text_of(*row, "item-delete-confirm-logo-site--2024-question") ==
	      "Remove \"logo.site\" from the album \"2024\"?");
	CHECK(find_by_id<Wt::WPushButton>(*row, "item-delete-logo-site--2024") == nullptr);
	// The other album's row is untouched.
	CHECK(find_by_id<Wt::WPushButton>(*widget, "item-delete-logo-site--2025") != nullptr);

	click(*widget, "item-delete-confirm-logo-site--2024-safe");
	CHECK(find_by_id<Wt::WPushButton>(*widget, "item-delete-logo-site--2024") != nullptr);
	CHECK(caption_for(fixture, "2024") == "Caption B");

	click(*widget, "item-delete-logo-site--2024");
	click(*widget, "item-delete-confirm-logo-site--2024-action");
	CHECK(caption_for(fixture, "2024") == "<absent>");
	CHECK(caption_for(fixture, "2025") == "Caption A");
}

TEST_CASE("moving an entry into an album that already holds the key is refused", "[media_editor][gallery]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"media-two-albums-move"};
	// Signed in: every admin write re-checks the sign-in.
	fixture.sign_in_as(auth::role::admin);
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(one_photo_in_two_albums()).ok);
	const auto before = fixture.manifest.load().on_disk_text;

	auto ctx    = fixture.context();
	auto widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	type_into(*widget, "item-album-logo-site--2024", "2025");
	click(*widget, "item-save-logo-site--2024");

	CHECK(text_of(*widget, "media-editor-summary") == "That image is already in 2025.");
	CHECK(fixture.manifest.load().on_disk_text == before);
}

// ── add_gallery_entry (the page editor's Add to album) ─────────────────────

namespace
{
	const media_item_entry* find_item(const media::manifest_document& doc, const std::string& key,
	                                  const std::string& album)
	{
		for(const auto& item: doc.media_items)
		{
			if(item.asset_key == key && item.album == album)
			{
				return &item;
			}
		}
		return nullptr;
	}

	// logo.site in 2025 at ordinal 1, plus a second image to add.
	media::manifest_document album_with_room(editor_fixture& fixture)
	{
		fixture.write_media_file("img/second.png");
		auto        document = one_photo_in_two_albums();
		asset_entry second;
		second.key      = "second.photo";
		second.path     = "img/second.png";
		second.alt_text = "A second photo";
		document.assets.push_back(second);
		// A gap and a high ordinal: max + 1, not count + 1.
		document.media_items.front().ordinal = 7;
		return document;
	}
} // namespace

TEST_CASE("add_gallery_entry appends with ordinal max+1 and the given year", "[media_editor][gallery][album]")
{
	editor_fixture fixture{"album-add-append"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(album_with_room(fixture)).ok);
	auto ctx = fixture.context();

	CHECK(admin::add_gallery_entry(ctx, "second.photo", "  2025 ", "On the field", 2031, described_photo()).empty());

	const auto  doc   = fixture.manifest.load().document;
	const auto* added = find_item(doc, "second.photo", "2025");
	REQUIRE(added != nullptr);
	CHECK(added->ordinal == 8);
	CHECK(added->year == 2031);
	CHECK(added->caption == "On the field");
	// The other album's ordinals are not this album's.
	CHECK(find_item(doc, "logo.site", "2024")->ordinal == 1);
	// And the live site reads it now: the rescan ran.
	const auto album = ctx.media.load_album("2025");
	CHECK(std::ranges::any_of(album, [](const media_item_entry& e) { return e.asset_key == "second.photo"; }));
}

TEST_CASE("add_gallery_entry gives the first photo in a new album ordinal 1", "[media_editor][gallery][album]")
{
	editor_fixture fixture{"album-add-first"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(album_with_room(fixture)).ok);
	auto ctx = fixture.context();

	CHECK(admin::add_gallery_entry(ctx, "logo.site", "Robot reveal", "", 2026, described_photo()).empty());
	const auto* added = find_item(fixture.manifest.load().document, "logo.site", "Robot reveal");
	REQUIRE(added != nullptr);
	CHECK(added->ordinal == 1);
	CHECK(added->caption.empty());
}

TEST_CASE("add_gallery_entry refuses a duplicate, a blank album and an unknown key", "[media_editor][gallery][album]")
{
	editor_fixture fixture{"album-add-refusals"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(album_with_room(fixture)).ok);
	auto       ctx    = fixture.context();
	const auto before = fixture.manifest.load().on_disk_text;

	SECTION("a duplicate (key, album) is refused with the exact sentence")
	{
		CHECK(admin::add_gallery_entry(ctx, "logo.site", " 2025", "Again", 2026, described_photo()) ==
		      "That image is already in this album.");
	}
	SECTION("a blank album is refused")
	{
		CHECK(admin::add_gallery_entry(ctx, "logo.site", "   ", "", 2026, described_photo()) == "Name the album first");
	}
	SECTION("an unknown key is refused")
	{
		// Said before the save, not left to validate_manifest's wording.
		CHECK(admin::add_gallery_entry(ctx, "no.such.image", "2025", "", 2026, described_photo()) ==
		      "The image list has no image called \"no.such.image\" — someone else may have removed it since this "
		      "popup opened — so nothing was added to the album.");
	}
	SECTION("a photo neither described nor Decorative is refused")
	{
		CHECK(admin::add_gallery_entry(ctx, "second.photo", "2025", "", 2026, media::place_words{}) ==
		      "Describe this photo, or tick Decorative.");
	}
	CHECK(fixture.manifest.load().on_disk_text == before);
}

TEST_CASE("add_gallery_entry stores the photo's words in that album", "[media_editor][gallery][album]")
{
	editor_fixture fixture{"album-add-words"};
	fixture.write_media_file("img/logo.png");
	REQUIRE(fixture.seed_manifest(album_with_room(fixture)).ok);
	auto ctx = fixture.context();

	CHECK(admin::add_gallery_entry(ctx, "second.photo", "Robot reveal", "", 2026,
	                               media::place_words{.alt_text = "  Tim on the field ", .credit = " A parent ",
	                                                  .decorative = false})
	        .empty());
	CHECK(admin::add_gallery_entry(ctx, "logo.site", "Robot reveal", "", 2026,
	                               media::place_words{.alt_text = "ignored", .credit = "", .decorative = true})
	        .empty());
	const auto  doc       = fixture.manifest.load().document;
	const auto* described = find_item(doc, "second.photo", "Robot reveal");
	const auto* plain     = find_item(doc, "logo.site", "Robot reveal");
	REQUIRE(described != nullptr);
	REQUIRE(plain != nullptr);
	CHECK(described->words == media::place_words{.alt_text = "Tim on the field", .credit = "A parent", .decorative = false});
	CHECK(plain->words == media::place_words{.alt_text = "", .credit = "", .decorative = true});
}

TEST_CASE("detach_asset removes the entry and its gallery entries in memory and returns its path",
          "[media_editor][person_photo]")
{
	media::manifest_document doc;
	asset_entry              photo;
	photo.key      = "person.photo";
	photo.path     = "img/person.jpg";
	photo.alt_text = "A person";
	doc.assets.push_back(photo);
	asset_entry other = photo;
	other.key         = "other.key";
	other.path        = "img/other.jpg";
	doc.assets.push_back(other);
	media_item_entry item;
	item.asset_key = "person.photo";
	item.album     = "Album";
	doc.media_items.push_back(item);
	item.asset_key = "other.key";
	doc.media_items.push_back(item);

	const auto path = admin::detach_asset(doc, "person.photo");
	REQUIRE(path.has_value());
	CHECK(*path == "img/person.jpg");
	REQUIRE(doc.assets.size() == 1);
	CHECK(doc.assets[0].key == "other.key");
	REQUIRE(doc.media_items.size() == 1);
	CHECK(doc.media_items[0].asset_key == "other.key");

	CHECK_FALSE(admin::detach_asset(doc, "person.photo").has_value());
	CHECK(doc.assets.size() == 1);
}

TEST_CASE("detach_asset drops every place whose image is the detached key", "[media_editor][person_photo]")
{
	media::manifest_document doc;
	doc.assets.push_back(asset_entry{.id = 0, .key = "person.photo", .path = "img/person.jpg", .alt_text = {},
	                                 .credit = {}, .width = 0, .height = 0});
	doc.has_places_section = true;
	doc.places.push_back({.key = {media::place_kind::section, 3}, .image_key = "person.photo",
	                      .words = {.alt_text = "Coach Smith with the team", .credit = {}, .decorative = false}});
	doc.places.push_back({.key = {media::place_kind::section, 4}, .image_key = "other.key",
	                      .words = {.alt_text = "Other", .credit = {}, .decorative = false}});

	REQUIRE(admin::detach_asset(doc, "person.photo").has_value());
	REQUIRE(doc.places.size() == 1);
	CHECK(doc.places[0].image_key == "other.key");
}

TEST_CASE("an upload or an adoption refuses a key that belongs to a photo in the tray", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	editor_fixture fixture{"upload-tray-key"};
	REQUIRE(fixture.seed_manifest(media::manifest_document{}).ok);
	media::tray_photo photo;
	photo.key         = "photo.2026-12-01-1";
	photo.file        = "2026-12-01-1.jpg";
	photo.uploaded_by = 1;
	REQUIRE(fixture.tray.add(photo) != 0);
	auto ctx = fixture.context();

	const std::string sentence = "That key belongs to a photo in the tray. Choose another key.";
	CHECK(admin::accept_upload(ctx, " photo.2026-12-01-1 ", valid_png()) == sentence);
	CHECK(admin::accept_upload(ctx, "photo.2026-12-01-1", valid_png(),
	                           admin::existing_key::refuse) == sentence);

	write_bytes_to(fixture.media_root / "img" / "found.png", valid_png());
	CHECK(admin::adopt_unlisted_file(ctx, "img/found.png", "photo.2026-12-01-1") == sentence);

	// Nothing was listed under it, and the file is still unlisted.
	CHECK(fixture.manifest.load().document.assets.empty());
	CHECK(admin::is_still_unlisted(ctx, "img/found.png"));
	// Any other key is fine.
	CHECK(admin::accept_upload(ctx, "logo.new", valid_png()).empty());
}

TEST_CASE("a file the server refused on the media screen names the server's limit", "[media_editor][upload]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(20LL * 1024 * 1024);

	editor_fixture fixture{"media-upload-too-large"};
	auto           ctx    = fixture.context();
	auto           widget = admin::make_media_editor(ctx);
	REQUIRE(widget != nullptr);

	auto* const upload = find_by_id<Wt::WFileUpload>(*widget, "upload-file");
	REQUIRE(upload != nullptr);
	upload->fileTooLarge().emit(21LL * 1024 * 1024);
	CHECK(render(*widget).find("That file is larger than the server accepts (20 MB). Nothing was uploaded.") !=
	      std::string::npos);
}
