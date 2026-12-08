#pragma once

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "admin/draft_checks.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_payload.hpp"
#include "admin/draft_publish.hpp"
#include "admin/entity_snapshot.hpp"
#include "media/manifest_document.hpp"
#include "media/tray_db.hpp"
#include "widgets/render_context.hpp"

// The publish sequence every kind of draft goes through (drafts spec §3, Part
// B's "one sequence, never a second copy"): the media step, History, the
// kind's own content step, the album step, then the draft deleted. A kind
// supplies only what is its own — reading its row and draft, its field
// refusals, the image keys its content shows, its History entry, its content
// write and its words — through publish_kind_ops, and run_publish does the
// rest in the one order.
namespace admin
{
	// True when the image list holds `key`.
	bool image_list_holds(const media::manifest_document& doc, const std::string& key);

	// A tray photo the media step lists, with the words the draft wrote for
	// the place it is used (the confirmation prints them beside it; the
	// image itself is listed with none).
	struct tray_listing
	{
		media::tray_photo  photo;
		media::place_words words;
	};

	// Step 1's work, worked out before anything is written.
	struct media_plan
	{
		std::vector<tray_listing> tray;
		// Non-empty: nothing may be published.
		std::string refusal;
	};

	// The media step's plan for a draft. `used_keys` is every image key the
	// kind's content shows once live (a page its sections' images, a robot its
	// hero, a sponsor its logo, an event nothing); the photos the payload's
	// album changes add are counted here, and the placements are read from the
	// payload. A placement whose key is in neither puts nothing on the site.
	media_plan plan_media(const render_context&           ctx,
	                      const draft_payload&            payload,
	                      const std::set<std::string>&    used_keys,
	                      const media::manifest_document& doc);

	// One content place's words as a publish writes them: `words` for the
	// image `image_key` at `key`. An empty `image_key` removes the place (a
	// section the publish deleted, an item whose image was cleared).
	struct place_write
	{
		media::place_key   key;
		std::string        image_key;
		media::place_words words;

		bool operator==(const place_write&) const = default;
	};

	// Every write in one manifest save, and nothing else: no other place's
	// words, and no image's, change. Writes that change nothing save nothing
	// and succeed even over an image list with an error elsewhere. `previous` receives what each place held
	// before (an empty image_key where it had no entry), for an undo. A write
	// that changes nothing saves nothing. "" on success, else the sentence to
	// show: the manifest unreadable, or not yet migrated to per-place words
	// (media::unmigrated_sentence), or the save refused.
	// `writes` applied to `places` in memory; true when anything changed.
	// `previous`, when given, receives what each place held before.
	bool apply_place_writes(std::vector<media::place_entry>& places, const std::vector<place_write>& writes,
	                        std::vector<place_write>* previous);

	std::string write_place_words(const render_context&           ctx,
	                              const std::vector<place_write>& writes,
	                              std::vector<place_write>*       previous);

	// A deleted page's sections', robot's or sponsor's places, words and all,
	// out of the image list (alt text per use: deleting a place deletes its
	// description): write_place_words with an empty image key for each, so
	// the one place-removing write publish uses for a section it drops. Run
	// after the content delete has committed, and never instead of it: a
	// stale place is harmless (its words draw only for the image they were
	// written for, and a section id is never reused), so a removal that fails
	// is logged and reported, never undone or blocking. "" when every place
	// is gone or none was held (an image list not yet migrated holds none),
	// else places_left_sentence.
	std::string remove_places(const render_context& ctx, const std::vector<media::place_key>& keys);

	inline constexpr std::string_view places_left_sentence =
	  "Its image descriptions could not be removed from the image list, but nothing shows them now.";

	// A page's History revert gives every section a new id (revert_to), so
	// the sections' places are left behind. What becomes of them: every
	// removed section's place goes, and a restored image section whose image
	// is the image of exactly one removed place (and is the only restored
	// section showing it) takes that place's words under its new id. Two
	// removed places, or two restored sections, on one image are ambiguous
	// and give nothing. `undescribed` counts the restored image sections the
	// image list holds that are left with no words. Pure.
	struct revert_places
	{
		std::vector<place_write> writes;
		int                      undescribed{0};
	};
	revert_places places_after_revert(const media::manifest_document&  doc,
	                                  const std::vector<long long>&    removed_section_ids,
	                                  const std::vector<section_entry>& restored_sections);

	// places_after_revert over a fresh read of the image list, written in one
	// save through write_place_words, under the writer's lock. "" on success
	// (or nothing to write), else places_moved_sentence, logged with the place
	// keys. `undescribed` receives the count either way: a failed write moves
	// no words, so every restored image section the list holds is counted.
	std::string move_places_after_revert(const render_context&             ctx,
	                                     const std::vector<long long>&     removed_section_ids,
	                                     const std::vector<section_entry>& restored_sections,
	                                     int&                              undescribed);

	inline constexpr std::string_view places_moved_sentence =
	  "Its image descriptions could not be moved to the restored sections in the image list.";

	// Step 3: every album change in one save, each photo added with the words
	// its "album:<name>" placement holds. "" on success, else a clause ("the
	// image list refused the change") for the caller's sentence.
	std::string apply_album_changes(const render_context& ctx, const draft_payload& payload);

	// Step 1 applied: the plan's tray photos listed. undo() puts each photo
	// back in the tray, last listed first; commit() removes the listed
	// photos' tray rows, once the content naming them is live.
	class media_step
	{
	public:
		// nullopt with `why` set when a listing failed; whatever it had done
		// by then is already undone.
		static std::optional<media_step> apply(const render_context& ctx, const media_plan& plan, std::string& why);

		void undo() const;
		void commit() const;

	private:
		explicit media_step(const render_context& ctx): m_ctx{&ctx} {}

		const render_context*          m_ctx;
		std::vector<media::tray_photo> m_listed;
	};

	// What a kind's place step writes, worked out once its content is live
	// (a new section's id is the one the content write gave it).
	struct place_step
	{
		// The places to write, and to remove.
		std::vector<place_write> writes;
		// The draft's placements, each naming its place as the live item
		// now does ("section:new-1" become "section:<id>"): what a draft
		// left behind by a failed step holds, so publishing it again
		// describes the same places.
		std::vector<placement>   placements;
	};

	// What a kind's read step found to publish.
	struct publish_source
	{
		// The draft; empty (version 0, no payload) when `from_live`.
		draft_entry draft;
		// No draft: an item not on the site, published as it stands (how an
		// Unpublish is undone).
		bool        from_live{false};
	};

	// The History entry recorded before the content step.
	struct publish_history
	{
		// The item as it is live now, in to_json's format.
		std::string before_json;
		std::string summary;
	};

	// The sentences only a kind can word ("page", "robot", …). Everything
	// else run_publish says is the same for every kind.
	struct publish_words
	{
		// expect_no_draft was asked and a draft exists now.
		std::string draft_saved_since;
		// The content step (or History) failed, from a draft / from_live.
		std::string content_failed;
		std::string content_failed_from_live;
		// Leads an albums_failed message, before the album step's clause.
		std::string albums_failed_lead;
		// The published message when no newer draft was left behind.
		std::string published;
		// Added to the message when after_content throws (the content is
		// live by then, so it is said, never thrown past).
		// (The place step's failure is said in the same words for every kind.)
		std::string after_content_failed{"Something went wrong after the content went live; look it over."};
	};

	// A kind's part of the sequence. Every function is called at most once,
	// in the order listed, and only after the ones before it succeeded; they
	// share whatever state the caller captures (the typed snapshot `read`
	// parsed, the `before` row `history` loaded).
	struct publish_kind_ops
	{
		// The live row and its draft, or nullopt with `why` set.
		std::function<std::optional<publish_source>(std::string& why)> read;
		// Every field the draft holds that would break the live item, as the
		// sentence to show; "" when usable.
		std::function<std::string()> field_refusal;
		// The image keys the content shows once live (see plan_media).
		std::function<std::set<std::string>()> used_keys;
		// What History records, read after the media step, inside the
		// History step: a throw is a History failure (media undone).
		std::function<publish_history()> history;
		// The content step: writes the item in one transaction, calling
		// `hooks.during_content` inside it before it commits. Throws on any
		// failure, having rolled back.
		std::function<void(const publish_hooks& hooks)> write_content;
		// The item as it is live now, in to_json's format, for the draft an
		// album failure leaves holding only the album changes.
		std::function<std::string()> live_json;
		// The places the draft's content shows an image (page_image_places,
		// item_image_places): each must be described by a placement
		// (places_refusal) before any step runs. Optional: none.
		std::function<std::vector<image_place>()> image_places{};
		// Optional. Called once the content is live and after after_content:
		// the places the publish writes, and the placements as the live item
		// names their places.
		std::function<place_step()> places{};
		// Optional. The writes `places` would make to places that exist
		// before the content step (a new section's are not among them),
		// asked before any step when the image list has errors: a change
		// there refuses the publish, since it could not be saved later.
		std::function<std::vector<place_write>()> planned_places{};
		// Optional. Runs once the content is live, BEFORE the album step:
		// what the content's change obliges elsewhere (a robot's slug change
		// moves its album, and the draft's album changes already name the
		// new slug). A non-empty sentence is added to the message; a throw
		// adds words.after_content_failed instead and is never passed on.
		std::function<std::string()> after_content{};
		publish_words                words;
	};

	// The one publish sequence:
	//   1. re-check the sign-in, then publish_refusal;
	//   2. ops.read, then `expected_version` (expect_no_draft, or the draft
	//      version the confirmation described), then ops.field_refusal, then
	//      (from a draft) places_refusal over ops.image_places;
	//   3. the media step: plan_media over ops.used_keys, then media_step
	//      (a draft with image places over an image list not yet migrated to
	//      per-place words is refused first: media::unmigrated_sentence);
	//   4. History recorded (a failure undoes the media step: content_failed);
	//   5. ops.write_content (a failure undoes the media step and keeps the
	//      History entry, a truthful no-op: content_failed);
	//   6. the listed photos' tray rows removed;
	//   7. ops.after_content (never throws past: a failure is a sentence);
	//   8. the draft's places' words written (write_place_words over
	//      ops.places; a failure: places_failed, content and History kept);
	//   9. album changes (a failure: albums_failed);
	//  10. the draft deleted at the version published (a newer one stays).
	// After a failure at 8 or 9 the draft is rewritten over ops.live_json to
	// hold what is left: the placements as the live item names their places,
	// and the album changes when those failed.
	publish_result run_publish(const render_context&   ctx,
	                           entity_kind             kind,
	                           long long               id,
	                           std::optional<int>      expected_version,
	                           const publish_hooks&    hooks,
	                           const publish_kind_ops& ops);
	// What a kind's unpublish reads first: whether the item is on the site,
	// and, for the History entry, the item as it is now and the summary
	// ("Unpublished the robot 'Rex'").
	struct unpublish_target
	{
		bool        live{false};
		std::string before_json;
		std::string summary;
	};

	// A kind's part of Unpublish.
	struct unpublish_kind_ops
	{
		// The item now, or nullopt when it is gone.
		std::function<std::optional<unpublish_target>()> read;
		// Takes it off the site (its published flag false). False when the
		// row was not updated; may throw.
		std::function<bool()> take_off;
		// Whether the item is off the site now (after a failure, what is
		// true is what the row says).
		std::function<bool()> is_off_now;
	};

	// The one Unpublish: re-check the sign-in and publish_refusal, then take a
	// live item off the site keeping it and its draft, and record History.
	// False when it was not live, is gone, or the actor may not publish; on a
	// failure of the write or of History, whether the item is off now.
	bool run_unpublish(const render_context& ctx, entity_kind kind, long long id, const unpublish_kind_ops& ops);
} // namespace admin
