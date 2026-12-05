#pragma once

#include <Wt/WContainerWidget.h>

#include <functional>
#include <string>
#include <vector>

#include "admin/draft_payload.hpp"
#include "widgets/form_field.hpp"
#include "widgets/render_context.hpp"

namespace ui
{
	class modal_dialog;
}

namespace admin
{
	struct draft_field_mark;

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
	// Choose image… (the picker with the tray, asking alt text as used here),
	// and plain placement fields under it, Alt text and Credit, so a photo
	// from the tray can be described without JavaScript. The fields show
	// while the key is a tray photo or has a placement (for a drafter, only
	// a key drafter_visible_keys names), and are read for the key they were
	// shown for only.
	//
	// Holds the editor's placements by reference: the picker's placement
	// replaces this field's entry there. The robot hero and the sponsor logo
	// use it; Task 7's event editor has no image.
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
		void build(Wt::WContainerWidget*                   form,
		           ui::modal_dialog&                       picker,
		           const form_field&                       key,
		           std::string                             title,
		           std::function<void(const std::string&)> announce,
		           std::function<void()>                   on_key_changed,
		           std::function<void()>                   on_picked);
		// Forgets the widgets, before the editor clears what build() made.
		void reset();

		// The editor's placements with this field's entry as the form says
		// it now, for an item whose key is `key`: its entry kept only while
		// it names that key, with the typed words, or made from them.
		std::vector<placement> placements_for(const std::string& key) const;

		// Whether a key may be saved is item_draft_refusal's question
		// (draft_checks.hpp); these show its answer. clear_error() before
		// each check reaches the image; mark() with its image mark, which
		// for a tray photo with no alt text also shows the fields to write
		// it in, for `key`.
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

		form_field            m_key;
		Wt::WContainerWidget* m_box{nullptr};
		form_field            m_alt;
		form_field            m_credit;
		std::string           m_shown_key;
	};
} // namespace admin
