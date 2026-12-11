#pragma once

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "admin/draft_db.hpp"
#include "admin/draft_item.hpp"
#include "admin/draft_payload.hpp"
#include "admin/entity_snapshot.hpp"
#include "content/content_db.hpp"
#include "media/place.hpp"
#include "widgets/render_context.hpp"

// Submit for review's checks, one per kind of item, with no form: what a
// draft of that kind may hold. The page editor and the item editors call
// them (and only mark their fields around the answer) for Submit and for
// Publish's submit first, so every kind refuses the same things in the same
// words. Each editor builds the base from what it loaded.
namespace admin
{
	// Which control a refusal is about, for an editor to mark.
	enum class draft_field
	{
		slug,
		title,
		name,
		url,
		// An event's date (its starts_at), its end time and its end date.
		starts_at,
		ends_at,
		end_date,
		// The item's image key, or (for a page) section `section_id`'s.
		image,
	};

	struct draft_field_mark
	{
		draft_field field{draft_field::name};
		// A page's image key: the section it is in.
		long long section_id{0};
		// The words under the field.
		std::string message;
		// What the refusal says when this is the field it reports: a page
		// marks every image key at fault and reports the first, which is the
		// first in the form's order, not necessarily in the draft's.
		std::string sentence;
		// An image with no description (neither alt text nor Decorative):
		// the message belongs on the placement's Alt text, whose fields are
		// shown for it.
		bool needs_alt_text{false};
		// The sentence is one of its own (draft_refusal::stands_alone).
		bool stands_alone{false};
	};

	// Nothing refused (`sentence` empty), or why not and the fields at fault.
	struct draft_refusal
	{
		// Without the caller's lead: "the robot needs a name."
		std::string sentence;
		// True when the sentence is one of its own ("<lead>. <sentence>"),
		// a robot gallery's refusal to move; otherwise "<lead>: <sentence>".
		bool                          stands_alone{false};
		std::vector<draft_field_mark> marks;
		// Passed only: the tray photos a drafter's image keys were accepted
		// for (keys they may see because they are in the tray). The editor
		// hands them to draft_db::save, which refuses the write when one has
		// left the tray since (a coach's Delete between this check and the
		// save) with photo_left_tray on the field holding it.
		std::set<std::string> tray_keys;

		explicit operator bool() const { return !sentence.empty(); }
		// The sentence after `lead` ("The draft was not saved", "Nothing was
		// published"), punctuated as the editors have always said it.
		std::string led(const std::string& lead) const { return lead + (stands_alone ? ". " : ": ") + sentence; }
	};

	// A page section's placement `where`: "section:<id>", or
	// "section:new-<n>" for one a draft added (id -n).
	inline std::string placement_where(long long section_id)
	{
		return section_id < 0 ? "section:new-" + std::to_string(-section_id) : "section:" + std::to_string(section_id);
	}

	// One place a draft's content shows an image: where its placement is
	// written, the image shown there, and the place its words are kept under
	// once published (a new section's id is -n until the publish gives it
	// one).
	struct image_place
	{
		std::string      where;
		std::string      key;
		media::place_key place;
		// What a sentence calls the place ("Section 2"), or empty for an
		// item's one image.
		std::string label{};
	};

	// A Submit whose tray photo left the tray between its checks and its save
	// (draft_save::photo_gone: deleted, or published by another draft): on
	// the image field, standing alone.
	inline constexpr std::string_view photo_left_tray = "That photo is no longer in the tray. Choose it again.";
	// The tray keys of `checked` (a passed check's draft_refusal::tray_keys)
	// no longer in the tray: what a photo_gone save names.
	std::set<std::string> tray_keys_gone(const render_context& ctx, const std::set<std::string>& checked);

	// The refusal for a place in a draft or an editor with no description.
	inline constexpr std::string_view undescribed_image = "Describe this image, or tick Decorative.";
	// The same for an album photo.
	inline constexpr std::string_view undescribed_photo = "Describe this photo, or tick Decorative.";

	// Every image section of `snap`, in its order (a gallery's key names an
	// album, not an image).
	std::vector<image_place> page_image_places(const page_snapshot& snap);
	// An item's one image (a robot's hero, a sponsor's logo), or none.
	template<typename Entry>
	std::vector<image_place> item_image_places(const Entry& entry);

	// Every place in `places` needs a placement for the image it shows whose
	// words are described() (alt text, or Decorative). Each one without is
	// marked (draft_field::image, its section for a section, needs_alt_text)
	// with undescribed_image, which is also the sentence, standing alone.
	// Save draft asks it through page_draft_refusal and item_draft_refusal,
	// and Publish asks it again before any step, so a draft saved before
	// this rule (or a working copy) cannot publish an undescribed place.
	draft_refusal places_refusal(const std::vector<placement>& placements, const std::vector<image_place>& places);

	// `places` less those whose image key names nothing: neither an image-list
	// entry nor a tray photo. A missing image has nothing to describe, so its
	// place is not asked for words (and none are written for it); the
	// Missing-descriptions worklist names it once the image arrives. Every
	// caller of places_refusal hands it this. An unreadable image list keeps
	// every place: whether an image exists cannot then be told.
	std::vector<image_place> places_with_images(const render_context& ctx, std::vector<image_place> places);

	// Every photo of every album state whose words the copy added or changed
	// (photo_needs_words) is described: else "“<name>” has no description.
	// Describe this photo, or tick Decorative.", naming the photo by its
	// caption or key, marking nothing. A photo whose key names nothing (left
	// out at Publish) is not asked, nor, for a drafter, one they may not see.
	// Submit, Publish and run_publish ask it.
	draft_refusal album_states_refusal(const render_context& ctx, const std::vector<album_state>& states);

	// The placements an editor starts from: `placements`, then, for each of
	// `places` with no placement for the image it shows, one holding the
	// place's live words (image_source::words_for over the image list), when
	// it has any for that image. A new section has none. Never another
	// place's words.
	std::vector<placement> with_live_words(const render_context& ctx, std::vector<placement> placements,
	                                       const std::vector<image_place>& places);

	// What a page draft's checks compare against.
	struct page_draft_base
	{
		// The page's row id: no other page may hold the slug.
		long long page_id{0};
		// The live page's sections, and the readable saved draft's (none
		// without one, or when it cannot be read): a drafter keeps a key
		// either already holds in that section, even one they may not see.
		std::vector<section_entry>                live_sections;
		std::optional<std::vector<section_entry>> draft_sections;
	};

	// Save draft's check of a page: its slug (present, not reserved, slug
	// shaped, nobody else's), its title, then every image section's key (a
	// drafter only what they may see, or what is kept) and its description
	// (places_refusal; a drafter is not asked to describe a kept image they
	// may not see: Publish asks the coach).
	draft_refusal page_draft_refusal(const render_context& ctx, const page_snapshot& state,
	                                 const std::vector<placement>& placements, const page_draft_base& base);

	// What an item draft's checks compare against.
	template<typename Entry>
	struct item_draft_base
	{
		// The live row: its id (no other robot may hold the slug), its slug
		// (the gallery moves from there), its website (kept as it is) and
		// its image key (kept for a drafter).
		Entry live;
		// The readable saved draft's image key: kept for a drafter too.
		std::optional<std::string> draft_image_key;
	};

	// Save draft's check of a robot, a sponsor or an event (item_traits):
	// its name or title and the kind's own fields, then its image key as a
	// page's.
	template<typename Entry>
	draft_refusal item_draft_refusal(const render_context& ctx, const Entry& state,
	                                 const std::vector<placement>& placements, const item_draft_base<Entry>& base);

	// What a write of `state` saves, once item_draft_refusal has passed it:
	// a sponsor's bare domain completed to https://, as people write it.
	// Nothing for the other kinds.
	template<typename Entry>
	void complete_item_draft(Entry& state, const item_draft_base<Entry>& base);

	// Submit's and Publish's check of a working copy (working-copy spec, "The
	// item revision"): the item has moved on since the copy was begun (a
	// draft saved or discarded, a publish, an unpublish, a History revert, a
	// re-point) when its revision is not the copy's base_item_revision, and
	// the copy is then refused in the spec's words, "This <kind_noun> changed
	// since you started editing. Discard your changes to start again from the
	// current version." Nullopt while it has not. `kind_noun` is the item's
	// own ("page", or item_traits<Entry>::noun). Throws what the database
	// throws.
	std::optional<std::string> stale_copy_refusal(draft_db& drafts, const unsaved_copy& copy,
	                                              std::string_view kind_noun);
	// That sentence alone, for a check that finds the copy stale another way
	// (draft_editor_frame::stale_sentence: begun after this editor loaded).
	std::string stale_copy_sentence(std::string_view kind_noun);

	extern template std::vector<image_place> item_image_places(const robot_entry&);
	extern template std::vector<image_place> item_image_places(const sponsor_entry&);
	extern template std::vector<image_place> item_image_places(const event_entry&);
	extern template draft_refusal            item_draft_refusal(const render_context&, const robot_entry&,
	                                                            const std::vector<placement>&,
	                                                            const item_draft_base<robot_entry>&);
	extern template draft_refusal            item_draft_refusal(const render_context&, const sponsor_entry&,
	                                                            const std::vector<placement>&,
	                                                            const item_draft_base<sponsor_entry>&);
	extern template draft_refusal            item_draft_refusal(const render_context&, const event_entry&,
	                                                            const std::vector<placement>&,
	                                                            const item_draft_base<event_entry>&);
	extern template void                     complete_item_draft(robot_entry&, const item_draft_base<robot_entry>&);
	extern template void complete_item_draft(sponsor_entry&, const item_draft_base<sponsor_entry>&);
	extern template void complete_item_draft(event_entry&, const item_draft_base<event_entry>&);
} // namespace admin
