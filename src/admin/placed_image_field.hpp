#pragma once

#include <Wt/WContainerWidget.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "admin/draft_payload.hpp"
#include "media/place.hpp"
#include "widgets/form_field.hpp"
#include "widgets/render_context.hpp"

namespace ui
{
	class modal_dialog;
	class form_switch;
}

namespace admin
{
	struct draft_field_mark;

	// The circled "?" words for a place's Alt text and Credit: one copy for
	// add_place_fields and the picker's placement step.
	inline constexpr std::string_view alt_text_help =
	  "What a blind visitor's screen reader says in place of the image. Write what a sighted visitor gets from "
	  "seeing it: who or what is in it and why it's here, in a sentence or two. Don't start with \"Image of\".";
	inline constexpr std::string_view credit_help =
	  "Who took or made the image, shown with it on the page. Optional.";

	// The three fields a place's image is described with (alt text per use),
	// in a box <box_id> (by default <prefix>-placement), in this order:
	// "Decorative only" (<prefix>-decorative, a ui::form_switch with a
	// <label for> beside it) and its hint "Screen readers skip this image
	// here." (<prefix>-decorative-hint, its aria-describedby); "Alt text"
	// (<prefix>-alt) with its hint "Describe what this image shows here."
	// (<prefix>-alt-hint); then "Credit" (<prefix>-credit), outside the group
	// the box hides. Ticking Decorative hides and clears Alt text with JavaScript
	// (part_toggle.js's data-part-clears, and _admin.scss), and Alt text is
	// aria-required while it is unticked (data-part-requires); without
	// JavaScript every field shows and get() ignores the alt text under a
	// ticked box. The page editor's section images, an item's placed image
	// and an album add use it; a fourth place's fields do too.
	struct place_fields
	{
		Wt::WContainerWidget* box{nullptr};
		form_field            alt;
		form_field            credit;
		ui::form_switch*      decorative{nullptr};

		// Fills the fields from `words`.
		void set(const media::place_words& words) const;
		// What they hold, trimmed; Decorative ticked holds no alt text.
		media::place_words get() const;
		// Nothing typed and nothing ticked.
		bool blank() const;
	};

	place_fields add_place_fields(Wt::WContainerWidget* parent, const std::string& prefix,
	                              const std::string& box_id = {});

	// The Decorative only box alone, with its label and hint (<id>-hint), for
	// a form that lays out its own alt text field (the picker's placement
	// step), which puts it first as add_place_fields does: its row clears
	// `alt_id` when ticked and marks it aria-required while unticked.
	ui::form_switch* add_decorative_box(Wt::WContainerWidget* parent, const std::string& id,
	                                    const std::string& alt_id);

	// What one item's image field is called (drafts Part B): a robot's hero,
	// a sponsor's logo.
	struct placed_image_words
	{
		// The placement's `where` ("robot-hero", "sponsor-logo",
		// item_traits::image_where), and the id prefix of its fields:
		// <prefix>-placement, <prefix>-alt and <prefix>-credit.
		std::string where;
	};

	// An item's single image, placed (drafts spec §4): the image-key field's
	// Choose image… (the picker with the tray) and, under it, the place's
	// fields (place_fields), shown for every image the field names that the
	// viewer may see (a drafter only what drafter_visible_keys names) and
	// filled from this place's own placement for that image, which the editor
	// starts from the place's live words (with_live_words), never another
	// place's. They are read for the key they were shown for only.
	//
	// Holds the editor's placements by reference: the picker's placement
	// replaces this field's entry there. The robot hero and the sponsor logo
	// use it; the event editor has no image.
	class placed_image_field
	{
	public:
		// `ctx` and `placements` are the editor's own (a copy of the
		// render_context it keeps), and outlive this field.
		placed_image_field(placed_image_words words, const render_context& ctx, std::vector<placement>& placements);
		placed_image_field(const placed_image_field&)            = delete;
		placed_image_field& operator=(const placed_image_field&) = delete;

		// Under `key` (already holding the key): the Choose image… button and
		// the placement fields. `on_key_changed` runs when the server hears the
		// key changed (typed and left, or picked), for the editor to judge its
		// form by its fields again; `on_picked` runs after a pick, for the
		// editor to mark its form dirty whatever the field then holds.
		void build(Wt::WContainerWidget* form, ui::modal_dialog& picker, const form_field& key, std::string title,
		           std::function<void(const std::string& message, const std::string& note)> announce,
		           std::function<void()> on_key_changed, std::function<void()> on_picked);
		// Forgets the widgets, before the editor clears what build() made.
		void reset();

		// The editor's placements with this field's entry as the form says
		// it now, for an item whose key is `key`: its entry kept only while
		// it names that key, with the typed words, or made from them.
		std::vector<placement> placements_for(const std::string& key) const;

		// Whether a key may be saved is item_draft_refusal's question
		// (draft_checks.hpp); these show its answer. clear_error() before
		// each check reaches the image; mark() with its image mark: a key's
		// on the key field, a missing description's on Alt text, whose
		// fields it shows for `key` if they were not.
		void clear_error();
		void mark(const std::string& key, const draft_field_mark& mark);

	private:
		void show(const std::string& key, const placement* with);
		void hide();
		void key_changed();
		bool may_see(const std::string& key) const;

		placed_image_words      m_words;
		const render_context&   m_ctx;
		std::vector<placement>& m_placements;

		form_field   m_key;
		place_fields m_fields;
		std::string  m_shown_key;
	};
} // namespace admin
