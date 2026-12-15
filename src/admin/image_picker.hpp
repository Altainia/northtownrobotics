#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WFileUpload.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "admin/draft_payload.hpp"
#include "admin/key_chooser.hpp"
#include "admin/upload_form.hpp"
#include "media/asset.hpp"
#include "widgets/form_field.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/render_context.hpp"
#include "widgets/status_region.hpp"

namespace admin
{
	// The image picker: a popup with two tabs, "Choose an existing image" (a
	// search box and a grid of the image list) and "Add a new image" (the
	// /admin/media upload form, upload_form.hpp, and its rules). Filled into
	// a shared ui::modal_dialog, from scratch on every open, so nothing a
	// previous use left — a refusal, a half-typed key, a search — is still
	// there the next time.
	//
	// The tabs are the WAI-ARIA tab pattern: a role="tablist" of role="tab"
	// buttons, each aria-selected and aria-controls its role="tabpanel",
	// only the selected one in the Tab order, and the arrow keys, Home and End
	// moving between them (resources/js/dialog.js). Each tile is a button,
	// aria-pressed when picked, holding the picture (alt="": an image has no
	// words of its own) and the key and file name as text. The search
	// matches the key, the file name and the words of any place that shows
	// the image (for a drafter, only published places'); choosing never
	// fills a place's words in from another's. An entry still naming pending/ is an upload
	// that has not finished and has no public address yet, so its tile says
	// so in words instead of drawing a broken image.
	//
	// Choosing does nothing to any content: `chosen(key)` fires, and the
	// caller decides what that means. A successful upload on the Add tab
	// HAS written the image list — that is what an upload is — and then
	// fires chosen() with the new key exactly as Use would.
	//
	// Below the grid, for a session that may edit content, a second group,
	// "Files not in the image list yet": every file media::find_unlisted_files
	// finds under img/ and pending/ that sniffs as an image, its thumbnail
	// from the admin-only preview. Picking one swaps the panels for a short
	// form — the picture and the key chooser (key_chooser.hpp), the question
	// the dashboard's adopt form asks — whose Add and
	// use adopts it through adopt_unlisted_file and then chooses it, exactly
	// as an upload does (or calls on_adopted instead, when set).
	enum class picker_tab
	{
		choose,
		add
	};

	// A step between Use <key> on the Choose tab and chosen(key), for a
	// caller whose choice changes more than a form field and so has to be
	// confirmed first (the dashboard's missing keys). The tabs and panels
	// give way to `host`, which the caller fills, inside the same popup.
	struct picker_review
	{
		// Empty, shown in place of the tabs. Its DOM id is "picker-review".
		Wt::WContainerWidget* host{nullptr};
		// Back to the Choose tab as it was left, the tile still picked, and
		// focus on its Use button.
		std::function<void()> back;
		// Closes the popup; chosen(key) fires inside that close.
		std::function<void()> confirm;
		// A refusal, said in the popup's own status region.
		std::function<void(const std::string& message)> report;
		// For a finish step: true when an upload or an adopt has just put
		// the key in the image list, false after Use (nothing was written).
		bool key_is_new{false};
		// For a finish step after an upload or an adopt: notes_sentence's
		// "Removed from the SVG: …." when its cleaner removed something a
		// person would see is missing, else empty — and always empty after
		// Use. Shown in the step, so a Close from there has already said it.
		std::string removed;
	};

	// Who the picker is for. A drafter (drafts spec §4) sees only the listed
	// images drafter_visible_keys names, and the tray, each tray photo marked
	// "Not yet on the site"; in place of the Add tab, "Upload to the tray"
	// (media::accept_tray_upload: no key asked for); and no
	// unlisted files, which are a coach's to adopt. A session without
	// administer_site always gets this, whatever the caller passes.
	struct picker_scope
	{
		bool drafter_only{false};
	};

	// The keys a drafter may see in the picker, a key preview, a draft's
	// preview or an album's list: those published content already shows
	// (collect_published_image_references: their alt text is already in
	// public HTML), every tray photo, and every key a draft placed from the
	// tray. Never a staff or alumni photo, an image nothing published uses,
	// one only an unpublished page shows, or a listed image only a draft
	// places (a coach's draft may place a staff photo).
	std::set<std::string> drafter_visible_keys(const render_context& ctx);
	// The same, over `tray` as the caller read it (ctx.tray.list()), never a
	// read of its own: Submit's checks read the tray once and judge both
	// what is visible and which keys are tray photos from that one list, so
	// a Delete between two reads cannot make a key visible yet not a tray
	// photo to re-check at the save.
	std::set<std::string> drafter_visible_keys(const render_context&                 ctx,
	                                           const std::vector<media::tray_photo>& tray);

	struct picker_options
	{
		std::string title; // "Hero image for Unnamed Robot (2025)"
		// The key the caller's field names now: the Add tab's key field and
		// the adopt form's key, each only when the image list has no image
		// under it (a listed key would only be refused). Otherwise the Add
		// tab's field starts empty and the adopt form suggests a key from
		// the file's name.
		std::string prefill_key;
		picker_tab  initial_tab{picker_tab::choose};
		bool        show_choose_tab{true};
		// When set, Use <key> opens this step instead of choosing straight
		// away. An upload on the Add tab is not reviewed: it adds an image
		// under the key typed, and changes no content.
		std::function<void(const picker_review& step, const std::string& key)> review{};
		// When set, and an upload on the Add tab had something removed that
		// a person would see is missing (an SVG's embedded picture, say),
		// this runs inside the close, just before chosen(), with
		// notes_sentence's "Removed from the SVG: …." The picker closes on a
		// successful upload, so whoever opened it is who says so.
		std::function<void(const std::string& removed)> removed{};
		// When set, a successful adopt calls this instead of chosen(key) (the dashboard's re-point
		// picker: adopting under the missing key IS the resolution, so no review). Called inside
		// the close, like chosen().
		std::function<void(const std::string& key)> on_adopted{};
		// When set, and the key came from an upload (the Add tab, or the
		// tray's), this runs inside the close just before chosen(key): a
		// file that did not exist before this use of the picker, which the
		// people screen may offer to delete again (a library pick or an
		// adopt never is).
		std::function<void(const std::string& key)> on_uploaded{};
		// When set, runs after ANY route produces a key (Use, upload, adopt), in place of closing,
		// drawn in the picker_review host — for the album flow (Task 7). `review` still runs first
		// for Use when both are set. After an upload or adopt the dialog is mark_clean()ed first.
		std::function<void(const picker_review& step, const std::string& key)> finish_step{};
		picker_scope                                                           scope{};
		// Whether the Choose tab offers the tray too (always, for a drafter).
		// Only where the choice carries its alt text in a placement — the page
		// editor — since a tray photo has none of its own.
		bool show_tray{false};
	};

	// Opens the picker in `dialog`. `chosen(key)` fires on Use <key> or after
	// a successful upload, inside the dialog's close, so it may call
	// modal_dialog::return_focus_to for that close. It does not fire for a
	// Close, an Escape, or a refused upload.
	void open_image_picker(ui::modal_dialog& dialog, const render_context& ctx, const picker_options& options,
	                       std::function<void(const std::string& key)> chosen);

	// A confirmation and its note (status_region::announce).
	using announce_hook = std::function<void(const std::string& message, const std::string& note)>;

	// Adds a "Choose image…" button to `parent`, after the child of `parent`
	// that holds `field.control` (pass the container the field was added
	// to), that opens the picker titled `title`, prefilled with the field's
	// current key (picker_options::prefill_key), and, on chosen(), only sets
	// the field's value — marked changed as a typed edit would be — and
	// returns focus to it. Nothing is saved: the editor's own Save does that.
	//
	// Beside the button, built now and without JavaScript, is a preview of the
	// image the field's key names (DOM id "<field-id>-preview", a polite live
	// region): a thumbnail (with this place's alt text when it has words of
	// its own for the image, else alt=""), "No image has this key yet." or
	// "This image's upload hasn't finished yet." (an entry still naming
	// pending/); nothing for an empty field. It is read from the image list
	// itself, as the picker's tiles are, and redrawn on the field's changed()
	// and so after a pick. The field must already hold its value when this
	// is called.
	//
	// Without JavaScript the button is a sentence saying to type the key
	// instead (ui::scripted_slot). Returns the button when it was built now,
	// null when it is built on the page's upgrade to Ajax or never.
	//
	// `announce` is the editor's own status announcement: an upload or an
	// adopt whose SVG had something visible removed says so there, after the
	// picker closes: "Added <key> to the image list." (or "to the tray.") as
	// the confirmation, and "Removed from the SVG: …" (picker_options::removed)
	// as its note, which stays once the confirmation has faded.
	//
	// With `placements` (the page editor's image sections), a choice records
	// where its image is used (drafts spec §4): the Choose tab offers the tray,
	// and choosing, uploading or adopting goes on to the placement step
	// (placement_form.hpp) — alt text as used here, credit, and where else a
	// listed image is shown — whose Done calls `placed` before the field is
	// set. The preview then shows the placement's alt text. For a drafter the
	// preview names only drafter_visible_keys; any other key, listed or not,
	// is "This key is not one you can preview."
	struct placement_hook
	{
		// "section:<id>", "section:new-<n>" or "album:<name>".
		std::string where;
		// The placement recorded for `where` now, if any.
		std::function<std::optional<placement>()> current;
		// A placement made in the step. True closes the picker; false keeps
		// it open, the hook having said why through `step.report` (or the
		// sign-in having ended).
		std::function<bool(const placement& made, const picker_review& step)> placed;
	};

	// The placement step itself, drawn in `step.host` for `key`: the picture,
	// a lead line when an upload or adopt has just listed the key
	// ("placement-lead"), what an SVG's cleaner removed, and
	// add_placement_form, asking for a caption when `album`. Done calls
	// `hook.placed`, then `step.confirm()` when that answers true. The page
	// editor's album step is its second caller.
	void build_placement_step(const picker_review& step, const render_context& ctx, const placement_hook& hook,
	                          const std::string& key, bool album = false);

	// "Choose image…" beside `field` (scripts only), and the key's preview
	// under it. A pick writes the key into the field and emits its changed(),
	// then calls `on_picked`, where the host marks its form dirty
	// (ui::mark_changed): a pick is a change the server marks, never judged
	// by the field's value alone.
	Wt::WPushButton* add_choose_image_button(Wt::WContainerWidget* parent, ui::modal_dialog& dialog,
	                                         const render_context& ctx, const form_field& field, std::string title,
	                                         announce_hook                           announce,
	                                         std::optional<placement_hook>           placements  = std::nullopt,
	                                         std::function<void()>                   on_picked   = {},
	                                         std::function<void(const std::string&)> on_uploaded = {});

	// The picker's content, with DOM id "image-picker". Declared here rather
	// than hidden in the .cpp for one reason: receive_upload(), which is what
	// the Add tab's file control calls once the browser has delivered the
	// file, and which a test calls directly — WFileUpload spools to a temp
	// file and cannot be driven under Wt::Test (media_editor.hpp says the
	// same of accept_upload). Everything else is private.
	class image_picker: public Wt::WContainerWidget
	{
	public:
		image_picker(ui::modal_dialog& dialog, const render_context& ctx, const picker_options& options,
		             std::function<void(const std::string& key)> chosen);

		// The Add tab's upload, given the bytes the browser delivered
		// (nullopt: no file). A refusal stays in the popup; a success closes
		// it and fires chosen() with the new key.
		void receive_upload(const std::optional<std::string>& bytes);

		// A drafter's "Upload to the tray": the same, for the bytes and the
		// name the browser gave. A success puts the photo in the tray under a
		// neutral key and chooses it, as an upload on the Add tab does.
		void receive_tray_upload(const std::optional<std::string>& bytes, const std::string& original_name);

	private:
		struct tile
		{
			Wt::WContainerWidget* button{nullptr};
			std::string           key;
			std::string           file_name;
			// The words of every place that shows it, for the search.
			std::vector<std::string> words;
		};

		// A file in the unlisted group.
		struct unlisted_tile
		{
			Wt::WContainerWidget* button{nullptr};
			std::string           relative_path; // "img/<file>" or "pending/<file>"
		};

		// How a key was produced: Use writes nothing, an upload or an adopt
		// has written the image list by the time it is known.
		enum class route
		{
			use,
			upload,
			adopt
		};

		void build_tabs(const picker_options& options);
		void build_tablist(const picker_options& options, const std::string& add_key);
		void build_choose(Wt::WContainerWidget* panel);
		void build_unlisted(Wt::WContainerWidget* panel, const media::manifest_document& doc);
		void build_add(Wt::WContainerWidget* panel, const std::string& prefill_key);
		void build_tray_upload(Wt::WContainerWidget* panel);
		void add_tile(Wt::WContainerWidget* grid, const std::string& key, const std::string& picture_url,
		              const std::string& file_name, std::vector<std::string> words, bool from_tray);
		void select_tab(picker_tab tab, bool clear_status);
		void filter();
		void pick(std::size_t index);
		void use();
		void open_review(const std::string& key);
		// Back from the review step or the finish step.
		void close_review(route how);
		// The tabs and panels give way to `host` (the review host or the
		// adopt form); restore_tabs() brings them back on `tab`.
		void hide_tabs();
		void restore_tabs(picker_tab tab);
		void open_adopt(std::size_t index);
		void close_adopt();
		void submit_adopt();
		// A key is known: finish_step, when set, or finish().
		// `inside_step`: called from a review step's own Confirm, which is
		// still running, so that step is hidden rather than cleared.
		void complete(const std::string& key, route how, bool inside_step = false);
		void open_finish_step(const std::string& key, route how, bool inside_step);
		// Closes, and has chosen(key) — or on_adopted(key) — fire inside
		// that close.
		void finish(const std::string& key);

		ui::modal_dialog& m_dialog;
		// picker_scope, or a session without administer_site.
		bool             m_drafter{false};
		bool             m_show_tray{false};
		Wt::WFileUpload* m_tray_file{nullptr};
		// A COPY of the context, for media_editor_screen's m_ctx reason: the
		// handlers here fire long after the render that built the editor has
		// returned, and every member is a reference to a session-scoped
		// store or a plain value.
		render_context                              m_ctx;
		std::function<void(const std::string& key)> m_chosen;
		status_region                               m_status;

		// The caller's review step (picker_options::review), if any, and
		// where it is drawn.
		std::function<void(const picker_review&, const std::string&)> m_review_step;
		// picker_options::finish_step, and on_adopted.
		std::function<void(const picker_review&, const std::string&)> m_finish_step;
		std::function<void(const std::string& key)>                   m_on_adopted;
		// Where the review and finish steps are drawn: each step in a child
		// of its own, so a step replaced from inside its own button's click
		// is hidden there rather than deleted under that click.
		Wt::WContainerWidget* m_review{nullptr};

		Wt::WContainerWidget* m_tab_list{nullptr};
		Wt::WPushButton*      m_choose_tab{nullptr};
		Wt::WPushButton*      m_add_tab{nullptr};
		Wt::WContainerWidget* m_choose_panel{nullptr};
		Wt::WContainerWidget* m_add_panel{nullptr};

		Wt::WLineEdit*             m_search{nullptr};
		Wt::WText*                 m_matches{nullptr};
		Wt::WContainerWidget*      m_use_row{nullptr};
		Wt::WPushButton*           m_use{nullptr};
		std::vector<tile>          m_tiles;
		std::optional<std::size_t> m_picked;

		// The unlisted group, and the adopt form drawn in m_adopt.
		std::string                  m_prefill_key;
		std::vector<unlisted_tile>   m_unlisted;
		std::optional<std::size_t>   m_adopting;
		Wt::WContainerWidget*        m_adopt{nullptr};
		std::unique_ptr<key_chooser> m_chooser;
		// Whether an upload or adopt has changed the image list since the
		// Choose tab was built, so a Back from the finish step rebuilds it.
		bool m_list_changed{false};
		// Set by finish(): what chosen() is given when the close it starts runs.
		std::optional<std::string> m_finished_key;
		// Whether that key came from an adopt, which on_adopted, when set,
		// is told of instead of chosen().
		bool m_finished_adopted{false};
		// Whether it came from an upload, which on_uploaded is told of.
		bool                                        m_finished_uploaded{false};
		std::function<void(const std::string& key)> m_on_uploaded;
		// notes_sentence of the upload or adopt that finished, "" for a Use:
		// complete() clears it on a Use, so a Back from an upload's finish
		// step and a Use of another image does not carry the upload's notes.
		std::string                                     m_finished_removed;
		std::function<void(const std::string& removed)> m_removed;

		upload_form m_upload;
	};
} // namespace admin
