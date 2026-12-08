#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WFormWidget.h>
#include <Wt/WText.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "admin/draft_db.hpp"
#include "admin/draft_payload.hpp"
#include "admin/placed_image_field.hpp"
#include "widgets/render_context.hpp"

namespace ui
{
	class modal_dialog;
}

// An album edited inside a draft (drafts spec §5): its photos as the draft
// has them, from a fresh read of the image list, with what the draft adds and
// removes marked; "Add image to this album" (the picker, with the tray and
// the photo's words in this album: alt text, credit and Decorative, one of
// them required) or, without JavaScript, plain fields; and each
// photo's "Remove from this album". Every change writes the draft, never the
// image list: only Publish changes the album on the site. A page's gallery
// section and a robot's gallery are the two callers, so the two ask the same
// questions and refuse the same things.
namespace admin
{
	// Which album: the one whose live photos are shown, and the one the
	// draft's album changes (and their "album:<name>" placements) name. The
	// same for a page's gallery; for a robot whose draft changes its slug,
	// the live album is the slug it has now and the draft's is the new one
	// (the album moves on publish, before the changes are applied). The list
	// shows the photos of both, which is what publishing leaves under the
	// draft's name (robot_album_move_refusal: at most one of them has any).
	struct album_names
	{
		std::string live;
		std::string draft;
	};

	// What a host's write did. `refusal` set: the editor's own checks, the
	// ones Save draft runs (valid()), refused what is typed; the editor has
	// said why on its screen (field errors and its summary), `refusal` is
	// that sentence for a popup to repeat, and nothing was written. Unset:
	// `saved` says how the write went.
	struct album_write
	{
		draft_save                 saved{draft_save::failed};
		std::optional<std::string> refusal{};
	};

	// What the editor holding the album supplies. Every function but
	// may_write is called at a press after the sign-in re-check, which the
	// widget runs first (and may_write runs itself).
	struct album_draft_host
	{
		// "page", "robot": "It goes on the site when the <kind> is published."
		std::string kind_noun;
		// The editor's own re-check for a draft write from a press on the
		// list (the sign-in first, then the grant and the item still there):
		// false when it has already said why, or the sign-in has ended.
		std::function<bool(const std::string& verb)> may_write;
		// The item is still there (an add refuses in the popup otherwise).
		std::function<bool()> exists;
		// The placements the editor holds now (the draft's, and any made
		// since), and the saved draft's album changes.
		std::function<const std::vector<placement>&()> placements;
		std::function<std::vector<album_change>()>     saved_changes;
		// Writes the draft with what is typed: the placements the editor
		// would write, passed through `edit`, and `changes`. What is typed is
		// checked first exactly as Save draft checks it (the editor's
		// valid(), a drafter's image keys among it), because the write saves
		// it: an album change is never a way round Save draft's refusals.
		std::function<album_write(const std::function<void(std::vector<placement>&)>& edit,
		                          std::vector<album_change>                          changes)>
		  write;
		// After a write: the editor reloaded and rebuilt, marked clean.
		std::function<void()> rebuilt;
		// A write refused as stale, from a press on the list.
		std::function<void()> report_stale;
		std::function<void(const std::string&)> report;
		std::function<void(const std::string&)> announce;
	};

	// One album block's ids and words.
	struct album_block
	{
		// Every id starts with it: <prefix>-album-photos, -album-add,
		// -album-remove-<n>, -album-new (the no-JavaScript fields),
		// -album-hidden, -album-edit-link.
		std::string                  prefix;
		std::function<album_names()> names;
		// Re-draws the list on its changed() (a page's album name field).
		Wt::WFormWidget*             follow{nullptr};
		// Add's accessible name when several albums share a screen ("Add
		// image to this album: section 2"); empty for its visible words.
		std::string                  add_label;
		// The list's heading level ("Photos in this album"); the
		// no-JavaScript form's is one lower.
		int                          heading_level{5};
	};

	class album_draft_editor
	{
	public:
		// `picker` is the screen's image picker, built in its constructor.
		album_draft_editor(const render_context& ctx, ui::modal_dialog& picker, album_draft_host host);

		// The album block, into `parent`, which the editor's build() has
		// just cleared or made.
		void build(Wt::WContainerWidget* parent, const album_block& block);

	private:
		void render_photos(Wt::WContainerWidget* list, const std::string& prefix, const album_names& names);
		void open_picker(const album_block& block);
		void build_form(Wt::WContainerWidget* host, const album_block& block, bool coach);
		void submit_form(const album_block& block, const form_field& key, const place_fields& words,
		                 const form_field& caption);
		// The add (or the undoing of a removal) and its placement, written
		// to the draft with what is typed. False, said through `refuse`,
		// when refused; through `refuse_typed`, as the editor's own
		// sentence, when what is typed is what was refused. Undoing a
		// removal asks for no words and keeps none: the live photo keeps its
		// own in the album.
		bool add_photo(const album_names& names, placement made, const std::function<void(const std::string&)>& refuse,
		               const std::function<void(const std::string&)>& refuse_typed);
		void remove_photo(const album_names& names, const std::string& key, const std::string& prefix);
		// Whether this draft removes `key` from the album: adding it back
		// undoes that.
		bool removed_in_draft(const album_names& names, const std::string& key) const;

		// A COPY: the handlers fire long after the render that built it.
		render_context    m_ctx;
		ui::modal_dialog& m_picker;
		album_draft_host  m_host;
	};
} // namespace admin
