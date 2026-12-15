#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WJavaScript.h>
#include <Wt/WObject.h>
#include <Wt/WFormWidget.h>
#include <Wt/WText.h>

#include <Wt/Core/observing_ptr.hpp>
#include <Wt/WPushButton.h>

#include <functional>
#include <map>
#include <set>
#include <utility>
#include <optional>
#include <string>
#include <vector>

#include "admin/draft_db.hpp"
#include "admin/draft_payload.hpp"
#include "admin/placed_image_field.hpp"
#include "media/manifest_document.hpp"
#include "media/manifest_writer.hpp"
#include "widgets/render_context.hpp"

namespace ui
{
	class confirm_popup;
	class modal_dialog;
} // namespace ui

// An album edited inside the person's working copy (drafts spec §5, the
// working-copy spec, the album editor spec): its photos as the copy (else the
// draft, else live) has them, from a fresh read of the image list, as a grid
// of numbered tiles ("Added, not on the site yet" on a photo the copy adds; a
// photo it removes is listed under the grid with Undo); "Add image to this
// album" (the picker, with the tray and the photo's words in this album: alt
// text, credit and Decorative, one of them required) or, without JavaScript,
// plain fields. A tile opens the photo popup: the photo, where it sits (a
// sentence, a strip of the album, First / Move earlier / Move later / Last),
// its caption and words (stored as typed), Remove from album and Done. Every
// change stores the working copy, never the draft or the image list: Submit
// for review hands it to the draft, and only Publish changes the album on the
// site. (The struct and field names still say "draft": the album's name in
// the changes, album_names::draft, is the one the draft will carry.) A page's gallery
// section and a robot's gallery are the two callers, so the two ask the same
// questions and refuse the same things.
namespace admin
{
	// Which album: the one whose live photos are shown, and the one the
	// draft's album state names. The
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

	// What a host's write did. `refusal` set: the store did not happen (it
	// failed, another tab holds the copy, or the sign-in or grant is gone);
	// the editor has said why, `refusal` is that sentence for a popup to
	// repeat, and nothing was written. Unset: `saved` says how it went.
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
		// What the editor's summary says now: a refusal may_write gave, which
		// the photo popup repeats (the summary sits behind the modal).
		std::function<std::string()> said;
		// "page", "robot": "It goes on the site when the <kind> is published."
		std::string kind_noun;
		// The editor's own re-check for a store from a press on the
		// list (the sign-in first, then the grant and the item still there):
		// false when it has already said why, or the sign-in has ended.
		std::function<bool(const std::string& verb)> may_write;
		// The item is still there (an add refuses in the popup otherwise).
		std::function<bool()> exists;
		// The placements the editor holds now (the copy's or the draft's,
		// and any made since). An album photo's words are never a placement:
		// they are its entry in the album's state.
		std::function<const std::vector<placement>&()> placements;
		// The album states the form holds: the copy's, else the draft's.
		std::function<std::vector<album_state>()> states;
		// Stores the working copy with what is typed and `states`. A store
		// like any other: no Submit checks, which Submit and Publish ask.
		std::function<album_write(std::vector<album_state> states)> write;
		// After a store: the editor reloaded and rebuilt from the copy.
		std::function<void()> rebuilt;
		// A store refused because another tab holds the copy, from a press
		// on the list.
		std::function<void()>                   report_stale;
		std::function<void(const std::string&)> report;
		// A confirmation, and `note`: what stays once it has faded
		// (status_region::announce), empty for none.
		std::function<void(const std::string& message, const std::string& note)> announce;
	};

	// Where a drag's drop reaches the server (resources/js/album_drag.js, the
	// album editor spec): built with the screen's popups, one per screen.
	// The browser calls window.ntrAlbumDrop(editorId, key, newIndex), which
	// this defines in its constructor (a session already running scripts)
	// and again in enableAjax() (a page load's upgrade), never through a
	// JSlot; `dropped` carries the grid's prefix, the photo's key and the
	// 0-based index it takes, and each album_draft_editor on the screen
	// answers the prefixes it drew.
	class album_drop_bridge: public Wt::WContainerWidget
	{
	public:
		album_drop_bridge();

		Wt::JSignal<std::string, std::string, int>& dropped() { return m_drop; }

	protected:
		void enableAjax() override;

	private:
		void define_drop_function();

		Wt::JSignal<std::string, std::string, int> m_drop{this, "albumDrop"};
	};

	// The popups an album editor uses, built once in its screen's constructor
	// (Wt cannot create a <dialog> in an Ajax update): the photo popup
	// (#album-photo-dialog), the Remove question (#album-confirm) and the
	// drop bridge.
	struct album_popups
	{
		ui::modal_dialog&  photo;
		ui::confirm_popup& confirm;
		album_drop_bridge& drop;
	};

	album_popups add_album_popups(Wt::WContainerWidget* body);

	// One album block's ids and words.
	struct album_block
	{
		// Every id starts with it: <prefix>-album-photos (the grid),
		// -album-photo-<n> (a tile, 1-based), -album-add, -album-removed (the
		// removed photos, with -album-undo-<n>) and -album-new (the
		// no-JavaScript fields).
		std::string                  prefix;
		std::function<album_names()> names;
		// Re-draws the list on its changed() (a page's album name field).
		Wt::WFormWidget* follow{nullptr};
		// Add's accessible name when several albums share a screen ("Add
		// image to this album: section 2"); empty for its visible words.
		std::string add_label;
		// The list's heading level ("Photos in this album"); the
		// no-JavaScript form's is one lower.
		int heading_level{5};
		// Said when Add is pressed with no album name, where the name is
		// typed (a page's Album field); empty: said in the screen's summary.
		std::function<void(const std::string&)> name_missing;
		// Without JavaScript each tile is a link to its photo's own page:
		// the address of photo n (1-based) as the copy orders the album.
		// Empty: the tiles link nowhere.
		std::function<std::string(std::size_t n)> photo_path;
	};

	// A photo's own page without JavaScript (the album editor spec): the
	// photo popup's content as a form, in its editor screen's place.
	struct photo_page
	{
		album_block block;
		// Photo n (1-based) of the album as the copy (else the draft, else
		// live) orders it.
		std::size_t n{0};
		// "Back to the editor" (an address that draws the gallery's section
		// open), and the id it scrolls to there (empty for none).
		std::string back_path;
		std::string back_anchor;
		// Leaves for an address and a fragment of it (the screen's
		// draft_editor_frame::leave_for: a redirect without JavaScript): a
		// move goes to the photo's new place, a removal back to the editor.
		std::function<void(const std::string& path, const std::string& fragment)> go;
	};

	// A WObject so the popup's closed() can name it as the connection's
	// target, which disconnects when the editor goes first.
	class album_draft_editor: public Wt::WObject
	{
	public:
		// `picker` is the screen's image picker and `popups` its album popups,
		// all built in its constructor.
		album_draft_editor(const render_context& ctx, ui::modal_dialog& picker, album_popups popups,
		                   album_draft_host host);

		// The album block, into `parent`, which the editor's build() has
		// just cleared or made.
		void build(Wt::WContainerWidget* parent, const album_block& block);

		// The photo's own page, into `parent`: its picture, key and file
		// name, where it sits (the sentence, the strip and the four moves,
		// each a post that leaves for the photo's new place), its caption
		// and words with Save, Remove from album (asked in place) and "Back
		// to the editor". False, with nothing drawn, when the album has no
		// such photo or the viewer may not see it: the screen's 404.
		bool build_photo_page(Wt::WContainerWidget* parent, const photo_page& page);

		// The id the last move asked the browser to focus (ui::focus_in_place),
		// for a test.
		const std::string& last_focus() const { return m_last_focus; }

	private:
		// A photo's tile as the grid draws it.
		struct album_tile
		{
			std::string key;
			std::string caption;
			bool        added{false};
			// A drafter may not see it: no picture, key or caption.
			bool withheld{false};
		};
		enum class move_to
		{
			first,
			earlier,
			later,
			last
		};
		// The photo the popup shows: which album block, and which photo (by
		// key, which a move keeps).
		struct open_photo
		{
			std::string prefix;
			album_names names;
			std::string key;
		};

		void render_photos(Wt::WContainerWidget* list, const std::string& prefix, const album_names& names);
		// The album as the copy has it (else live), rebased on the live album
		// now: every photo in order. A manifest that did not parse rebases
		// nothing (its album would read as empty).
		std::vector<album_photo> current_photos(const media::loaded_manifest& loaded, const album_names& names) const;
		// The keys a drafter may see; empty for a coach, who sees all.
		std::set<std::string> visible_keys() const;
		bool                  withheld(const std::set<std::string>& visible, const std::string& key) const;
		// A thumbnail's address: the image's smaller copy when there is one,
		// a tray photo's /unlisted/tray/ address, empty when nothing draws.
		std::string thumb_url(const media::manifest_document& doc, const std::string& key) const;
		void        open_popup(const std::string& prefix, const album_names& names, const std::string& key);
		void        fill_popup();
		// The photo's pieces, shared by the popup and the page: the figure,
		// the position block, the caption and words, and the actions (Remove
		// and Done in the popup; Save, Remove and the place an inline
		// question goes on the page).
		void draw_photo(Wt::WContainerWidget* body, const album_photo& photo, const media::manifest_document& doc,
		                bool page);
		// The page's Save: the caption and words stored.
		void save_page_fields();
		// The page's Remove from album: the question in place.
		void ask_remove_in_place();
		void refresh_position(const std::vector<album_photo>& photos);
		void move(move_to where);
		void store_from_popup(int seq);
		void ask_remove();
		void remove_open_photo();
		void undo_removal(const std::string& prefix, const album_names& names, const std::string& key);
		// A drag's drop (album_drop_bridge): the photo `key` of the grid
		// `prefix` to the 0-based `index`, clamped. An unknown grid or key,
		// a photo the viewer may not see and a drop where it already is are
		// ignored.
		void on_drop(const std::string& prefix, const std::string& key, int index);
		// The press's re-checks for the popup: false when signed out (the
		// tab already retired) or refused, said in the popup.
		bool popup_may_write(const std::string& verb);
		void popup_says(const std::string& words, bool problem = true);
		// What a write's refusal says, when it was refused; nullopt when it
		// was stored.
		std::optional<std::string> refusal_of(const album_write& written, const std::string& failed) const;
		// After a rebuild: the popup's close returns to the open photo's tile.
		void return_to_tile();
		void open_picker(const album_block& block);
		void say_name_missing(const album_block& block);
		void build_form(Wt::WContainerWidget* host, const album_block& block, bool coach);
		void submit_form(const album_block& block, const form_field& key, const place_fields& words,
		                 const form_field& caption);
		// The add (or the undoing of a removal), stored in the working copy
		// with what is typed: `made` carries the photo's key, caption and
		// words in this album. False, said through `refuse`, when refused;
		// through `refuse_typed`, as the editor's own sentence, when what is
		// typed is what was refused. Undoing a removal asks for no words: the
		// photo comes back as it was in the album, at its place.
		bool add_photo(const album_names& names, const placement& made,
		               const std::function<void(const std::string&)>& refuse,
		               const std::function<void(const std::string&)>& refuse_typed);
		// The album as the editor shows it live: the live name's photos, then
		// the draft name's when it differs (a robot whose draft changes its
		// slug), each in album order.
		std::vector<album_photo> live_now(const media::manifest_document& doc, const album_names& names) const;
		// Takes `key` out of the copy's album and stores it: the refusal, or
		// nullopt with `message` what to announce.
		std::optional<std::string> take_out(const album_names& names, const std::string& key, std::string& message);
		// Whether this draft removes `key` from the album: adding it back
		// undoes that.
		bool removed_in_draft(const album_names& names, const std::string& key) const;
		// Whether the image list or the tray still holds `key`: a removed
		// photo is put back only then, so a deleted image's old words never
		// return (nor reach a new photo later given its neutral key).
		bool still_an_image(const media::loaded_manifest& loaded, const std::string& key) const;
		// Whether the live album shows `key` now (Remove's question says
		// whether it stays on the site until published).
		bool photo_on_site(const media::loaded_manifest& loaded, const album_names& names,
		                   const std::string& key) const;

		// A COPY: the handlers fire long after the render that built it.
		render_context    m_ctx;
		ui::modal_dialog& m_picker;
		album_popups      m_popups;
		album_draft_host  m_host;

		std::optional<open_photo> m_open;
		// The photo page this editor draws (without JavaScript), if any.
		std::optional<photo_page> m_page;
		// The page's inline Remove question goes here.
		Wt::WContainerWidget* m_question{nullptr};
		// Each block's photo_path, by prefix.
		std::map<std::string, std::function<std::string(std::size_t)>> m_photo_paths;
		// The tiles drawn, by prefix and key: where the popup's close returns.
		std::map<std::pair<std::string, std::string>, Wt::Core::observing_ptr<Wt::WWidget>> m_tiles;
		// Each block's grid and Add button: where focus goes after a removal.
		std::map<std::string, Wt::Core::observing_ptr<Wt::WWidget>> m_grids;
		std::map<std::string, Wt::Core::observing_ptr<Wt::WWidget>> m_adds;
		// The album each block's grid was last drawn for (a drop names its
		// grid by prefix).
		std::map<std::string, album_names> m_names;
		// The popup's pieces, refilled per photo.
		Wt::WText*            m_position{nullptr};
		Wt::WContainerWidget* m_strip{nullptr};
		Wt::WPushButton*      m_first{nullptr};
		Wt::WPushButton*      m_earlier{nullptr};
		Wt::WPushButton*      m_later{nullptr};
		Wt::WPushButton*      m_last{nullptr};
		Wt::WText*            m_status{nullptr};
		Wt::WFormWidget*      m_caption{nullptr};
		place_fields          m_words;
		Wt::WPushButton*      m_remove{nullptr};
		std::string           m_last_focus;
	};
} // namespace admin
