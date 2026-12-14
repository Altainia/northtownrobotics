#pragma once

#include <functional>
#include <optional>
#include <map>
#include <string>
#include <vector>

#include "widgets/render_context.hpp"

namespace admin
{
	enum class publish_outcome
	{
		published,
		// Nothing was written: the actor may not publish, there is no draft,
		// or a page field the draft holds would make the page unreachable.
		refused,
		// Step 1 failed: nothing was published, and any photo it had listed
		// is back in the tray.
		media_failed,
		// Step 2 failed: step 1 was undone, nothing was published.
		content_failed,
		// Step 3 failed: the content is live, and the draft holds only its
		// album changes (and its placements), ready to be published again.
		albums_failed,
		// The places' words could not be written after the content went
		// live: the content and its History entry stay, the places are
		// undescribed (drawn as nothing) until the draft, which now holds
		// only its placements and any album changes, is published again.
		places_failed,
	};

	struct publish_result
	{
		publish_outcome outcome{publish_outcome::refused};
		// What the editor says: the reason for anything but `published`,
		// and what happened for that.
		std::string message;
		// For `published`: what `message` says after the confirmation that
		// the reader must still act on or remember (the gallery left behind
		// by a slug change, a draft saved again while it published), which
		// the editor keeps in place beside the toast (status_region's note).
		// `message` is the whole, this its end; empty for none.
		std::string note;
		// The History summary recorded for the content step (empty when it
		// did not run).
		std::string summary;
		// A page's publish: the id each section the draft added (a negative
		// draft id, "section:new-<n>") was given, once the content step ran.
		std::map<long long, long long> added_sections;
	};

	// Test seams, and only that: production passes none. Each runs at one
	// point of the publish; a throw from one is the failure of that step.
	struct publish_hooks
	{
		// Inside the content step's transaction, after its writes and before
		// it commits.
		std::function<void()> during_content;
		// At the start of the album step.
		std::function<void()> before_albums;
		// Before the History entry is recorded (a throw: the record failed).
		std::function<void()> before_record{};
		// In the place step, once its writes are worked out and before
		// they are saved (a throw: the words were not written).
		std::function<void()> before_places{};
		// After every step, before the published draft is deleted.
		std::function<void()> before_discard{};
	};

	// Spec §3's three steps for a page's draft — media, content, albums —
	// then the draft deleted (only the version published: one saved again
	// meanwhile stays). History is recorded first; a publish it cannot
	// record does not happen. A page not on the site with no draft is
	// published as it stands ("Published the page '<slug>'"), so an
	// Unpublish can be undone. Re-checks the sign-in and publish_refusal
	// itself, and every page field a publish could break (slug empty,
	// reserved, not a URL segment or taken by another page; title empty),
	// before any step runs.
	//
	// Sections are matched against the page's own live sections: a draft
	// section with a positive id updates that section only when it is on
	// this page (any other is skipped, never re-parented and never inserted),
	// a negative id is inserted, and a live section the draft does not name
	// is deleted.
	//
	// `expected_version`, when given, is the draft version the confirmation
	// described; a draft saved again since is refused rather than published
	// unseen. `expect_no_draft` says the confirmation described the page as
	// it stands (no draft): a draft saved since is refused the same way.
	// Nullopt checks nothing (tests, and callers with no confirmation).
	// Draft versions start at 1, so 0 can mean "there was no draft".
	inline constexpr int expect_no_draft = 0;

	publish_result publish_page_draft(const render_context& ctx, long long page_id, const publish_hooks& hooks = {},
	                                  std::optional<int> expected_version = std::nullopt);

	// Takes a live page off the site, keeping it and its draft. Records
	// "Unpublished the page '<slug>'". False when it was not live, is gone,
	// or the actor may not publish.
	bool unpublish_page(const render_context& ctx, long long page_id);

	// What the publish confirmation shows.
	struct publish_preview
	{
		// What History will record.
		std::string summary;
		// Where a page not on the site will appear in the main navigation once
		// published: "It will appear in the menu after <label>." or "It will
		// appear first in the menu."; empty for a page already live, one the
		// menu leaves out, and every other kind.
		std::string menu_position;
		// Each field still holding a NEEDS-INPUT marker, with what a visitor
		// sees instead: "Section 2 body: hidden from visitors", "Title: the
		// page will not be found".
		std::vector<std::string> needs_input;
		// Every other live page with a gallery showing an album the draft
		// changes, by title.
		std::vector<std::string> other_pages_with_album;
		// Every live page, by title, whose link list ("Our robots") links to
		// the robot's address this publish retires (a slug change): a
		// visitor's page drops that line until it names the new address.
		std::vector<std::string> pages_linking_old_address;
		// The tray photos the publish lists: the file under media/tray/ (the
		// confirmation draws each through /unlisted/tray/<file>) and the
		// words the draft wrote for the place it is used, which the
		// confirmation prints beside it.
		struct new_photo
		{
			std::string file;
			std::string alt_text;
			std::string credit;
			bool        decorative{false};

			bool operator==(const new_photo&) const = default;
		};
		std::vector<new_photo> tray_photos;
		// Image keys the draft's sections bring in that the image list does
		// not hold (and the tray does not either), each as the sentence the
		// confirmation shows.
		std::vector<std::string> not_listed;
	};

	// `pending`, when given, is a working copy the confirm submits before it
	// publishes: the question describes the draft as it will be then (this
	// person's, holding `pending`), never the one it replaces. The same for
	// each describe_* below.
	publish_preview describe_publish(const render_context& ctx, long long page_id,
	                                 const draft_payload* pending = nullptr);

	// A robot's draft through the same sequence (draft_publish_steps.hpp):
	// its fields re-checked (name, slug: not empty, a URL segment, no other
	// robot's), and a slug change refused when the new slug's album already
	// holds photos (robot_album_move_refusal) — the draft kept, nothing
	// written. Once the robot is live under its new slug its album moves
	// there (move_robot_album), BEFORE the draft's album changes, which name
	// the draft's slug, are applied. A robot not on the site with no draft is
	// published as it stands. `expected_version` as for a page.
	publish_result publish_robot_draft(const render_context& ctx, long long robot_id,
	                                   const publish_hooks& hooks            = {},
	                                   std::optional<int>   expected_version = std::nullopt);

	// Takes a live robot off the site (its page is the ordinary 404), keeping
	// it and its draft. Records "Unpublished the robot '<name>'". False when
	// it was not live, is gone, or the actor may not publish.
	bool unpublish_robot(const render_context& ctx, long long robot_id);

	// What the robot's publish confirmation shows (other_pages_with_album:
	// live pages whose gallery shows the robot's album).
	publish_preview describe_robot_publish(const render_context& ctx, long long robot_id,
	                                       const draft_payload* pending = nullptr);

	// A sponsor's draft through the same sequence: its name re-checked (not
	// blank), and a website the draft changed checked to be a web address
	// (links::website_from; one the live sponsor already had is kept as it
	// is). Tier and order are the draft's. Its logo is placed as
	// "sponsor-logo". No album, nothing after the content step. A sponsor
	// not on the site with no draft is published as it stands.
	// `expected_version` as for a page.
	publish_result publish_sponsor_draft(const render_context& ctx, long long sponsor_id,
	                                     const publish_hooks& hooks            = {},
	                                     std::optional<int>   expected_version = std::nullopt);

	// Takes a live sponsor off the sponsors page, keeping it and its draft.
	// Records "Unpublished the sponsor '<name>'". False when it was not live,
	// is gone, or the actor may not publish.
	bool unpublish_sponsor(const render_context& ctx, long long sponsor_id);

	// What the sponsor's publish confirmation shows.
	publish_preview describe_sponsor_publish(const render_context& ctx, long long sponsor_id,
	                                         const draft_payload* pending = nullptr);

	// An event's draft through the same sequence: its title re-checked (not
	// blank), a start time, and an end not before the start. No image, no
	// album, nothing after the content step. An event not on the site with
	// no draft is published as it stands. `expected_version` as for a page.
	publish_result publish_event_draft(const render_context& ctx, long long event_id,
	                                   const publish_hooks& hooks            = {},
	                                   std::optional<int>   expected_version = std::nullopt);

	// Takes a live event off the schedule and Upcoming Events, keeping it
	// and its draft. Records "Unpublished the event '<title>'". False when it
	// was not live, is gone, or the actor may not publish.
	bool unpublish_event(const render_context& ctx, long long event_id);

	// What the event's publish confirmation shows (no media lists: an event
	// has no image).
	publish_preview describe_event_publish(const render_context& ctx, long long event_id,
	                                       const draft_payload* pending = nullptr);
} // namespace admin
