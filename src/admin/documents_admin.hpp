#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WJavaScript.h>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "admin/notice_carrier.hpp"
#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "documents/document.hpp"
#include "documents/document_db.hpp"
#include "widgets/form_field.hpp"
#include "widgets/status_region.hpp"

struct render_context; // widgets/render_context.hpp

namespace Wt
{
	class WButtonGroup;
	class WCheckBox;
	class WComboBox;
	class WFileUpload;
	class WPushButton;
	class WRadioButton;
} // namespace Wt

namespace ui
{
	class confirm_popup;
	class modal_dialog;
} // namespace ui

namespace admin
{
	// What the Documents tab and its pages hold: the long-lived stores and the
	// live session, never the render_context (a stack local).
	struct documents_admin_deps
	{
		documents::document_db& db;
		std::filesystem::path   media_dir;
		auth::user_db&          users;
		// By reference: refresh_actor writes the re-read through it before a
		// press is honoured.
		auth::session_data&   session;
		std::function<void()> on_signed_out;
		// How a highlight's end is printed on the list ("until Mar 6").
		display::date_format formats{};
		// render_context::carry_notice: what a page without JavaScript leaves
		// for the list it goes back to (the highlight page's save).
		std::function<void(carried_notice)> carry_notice{};
	};

	// The re-check every press on the tab runs before it acts: nullopt when
	// the sign-in has ended (the caller returns at once and does nothing
	// more), empty to go ahead, else the sentence to report.
	std::optional<std::string> documents_press_refusal(documents_admin_deps& deps,
	                                                   const std::string&    what_did_not_happen);

	// The add and edit form for one document, the popup's (#documents-dialog)
	// and the page's (/admin/documents/new, /admin/documents/<id>), id
	// "documents-form": File (#documents-file, adding only), Title
	// (#documents-title), Description (#documents-description, one line,
	// optional), Heading (#documents-heading-select, the first by default),
	// "Who can open it", a fieldset of five ui::form_switch
	// (#documents-role-<student|parent|mentor|coach|admin>), the upload note
	// (#documents-upload-note) when adding, and Save (#documents-save)
	// following the form through dirty_form.hpp.
	//
	// Upload and the first save are one press: with JavaScript Save starts
	// the upload and the file arrives through uploaded(); without, it came
	// with the post. Either way deliver() is what then runs: the sign-in and
	// administer_site re-checked, every field checked (each refusal said on
	// its field, the typing kept), the size held to
	// tasks::attachment_ceiling_mb(), then documents::accept_document and
	// documents::add_document. An edit is documents::document_db::update_document.
	//
	// A document may be a link (spec 2026-12-17-document-links-design.md).
	// Adding, the form starts with the choice #documents-source ("What to
	// add": #documents-source-file "A file", checked, or
	// #documents-source-link "A link"), then #documents-file-part (the file
	// field, its note and error) and #documents-link-part (Address,
	// #documents-url, and its note #documents-url-note). With scripts the
	// stylesheet shows only the chosen part; without, both are drawn and only
	// the chosen one is read. Editing never switches the kind: a file's edit
	// draws no address, and a link's draws its address and no file. The
	// address is documents::link_address_from's, refused on its field.
	class document_form: public Wt::WContainerWidget
	{
	public:
		struct options
		{
			// The document edited; none to add one.
			std::optional<long long> editing;
			// The heading a new document starts under; the first when unset
			// or no longer there. Ignored when editing.
			std::optional<long long> heading;
			// In a popup (Cancel a close request) or on a page ("Back to
			// documents").
			bool popup{false};
			// The summary's id: the popup's, or the page's.
			std::string summary_id;
			// After a save: the sentence to announce and the document's id.
			// Emitted last, so a receiver may close the popup holding the form.
			std::function<void(const std::string& sentence, long long id)> saved;
			// The edited document is gone: its sentence. Emitted last. Unset,
			// the form says it in its own summary.
			std::function<void(const std::string& sentence)> gone;
		};

		document_form(documents_admin_deps deps, options opts);

		// False when there is nothing to show a form for: no heading yet
		// when adding, or the document to edit is gone. sentence() says why.
		bool               ready() const { return m_ready; }
		const std::string& sentence() const { return m_sentence; }

		// The title field, for the focus when the popup opens.
		Wt::WFormWidget* title_field() const { return m_title.control; }

		// What Save does once the file is here: `client_filename` and
		// `bytes` are what the browser delivered (both empty for none, and
		// ignored when editing). Public so a test can deliver a file.
		void deliver(const std::string& client_filename, const std::string& bytes);

	private:
		// The Heading select's items and m_heading_ids from `headings`, in
		// that order, `selected` chosen when it is among them, else the first.
		void        fill_headings(Wt::WComboBox* select, const std::vector<documents::heading_entry>& headings,
		                          std::optional<long long> selected);
		void        press_save();
		bool        adding_link() const;
		void        add_link_part(Wt::WContainerWidget* parent, const std::string& url);
		void        uploaded();
		void        server_refused();
		void        clear_errors();
		void        set_roles_error(const std::string& sentence);
		void        set_file_error(const std::string& sentence);
		std::string read_spool();
		// adding_link(): adding, with "A link" chosen. add_link_part(): the
		// Address field and its note, in `parent`, holding `url`.

		documents_admin_deps m_deps;
		options              m_options;
		bool                 m_ready{false};
		bool                 m_editing_link{false}; // editing a link, never a file or an add
		std::string          m_sentence;
		status_region        m_status;

		// Adding: A file or A link.
		std::shared_ptr<Wt::WButtonGroup> m_source;
		Wt::WRadioButton*                 m_source_link{nullptr};
		// The Address, when adding or editing a link.
		form_field       m_url{};
		Wt::WFileUpload* m_file{nullptr};
		Wt::WText*       m_file_error{nullptr};
		bool             m_file_chosen{false};
		// Set by Save with JavaScript, until the upload it started arrives.
		bool                                               m_awaiting_upload{false};
		form_field                                         m_title;
		form_field                                         m_description;
		form_field                                         m_heading;
		std::vector<long long>                             m_heading_ids;
		Wt::WContainerWidget*                              m_roles{nullptr};
		Wt::WText*                                         m_roles_error{nullptr};
		std::vector<std::pair<auth::role, Wt::WCheckBox*>> m_role_boxes;
	};

	// Where the Documents tab's list reaches the server from the browser:
	// built once in the screen's constructor, outside the list reload()
	// replaces. The browser calls window.ntrDocumentsDrop(docId, headingId,
	// index, build) (resources/js/documents_drag.js),
	// window.ntrHeadingsDrop(headingId, index, build)
	// (resources/js/document_headings_drag.js) and
	// window.ntrHeadingToggle(foldId, open) (section_drag.js's one toggle
	// listener), which this defines in its constructor (a session already
	// running scripts) and again in enableAjax() (a page load's upgrade), then
	// flushes the toggles made before (window.ntrToggleFlush), never through a
	// JSlot. `dropped` carries the document's id, the heading's, the 0-based
	// place it takes there and the build the list was drawn in;
	// `headings_dropped` the heading's id, the 0-based place it takes among
	// the headings (counted with it taken out) and the headings as drawn
	// (data-headings-build); `heading_toggled` a fold's id
	// (documents-heading-fold-<id>) and 1 when it opened, 0 when it closed.
	class documents_drop_bridge: public Wt::WContainerWidget
	{
	public:
		documents_drop_bridge();

		Wt::JSignal<std::string, std::string, int, std::string>& dropped() { return m_drop; }
		Wt::JSignal<std::string, int, std::string>&              headings_dropped() { return m_headings_drop; }
		Wt::JSignal<std::string, int>&                           heading_toggled() { return m_toggle; }

	protected:
		void enableAjax() override;

	private:
		void define_drop_function();

		Wt::JSignal<std::string, std::string, int, std::string> m_drop{this, "documentsDrop"};
		Wt::JSignal<std::string, int, std::string>              m_headings_drop{this, "headingsDrop"};
		Wt::JSignal<std::string, int>                           m_toggle{this, "headingToggle"};
	};

	// /admin/documents (spec 2026-12-07-team-documents-design.md, "The Site
	// admin tab"), administer_site's alone: a section per heading
	// (#documents-heading-<id>: with scripts a grip, #documents-heading-grip-<id>,
	// "Move <title>"; Rename…, Delete…, Move up, Move down, ids
	// documents-heading-up-/-down-/-rename-/-delete-<id>; then the fold,
	// below), each with a
	// captioned table of its documents (#documents-row-<id>: with scripts a
	// grip, #documents-grip-<id>, "Move <title>"; the title; a Highlight
	// cell under a visually hidden header (on a document highlighted now the
	// "Highlighted" pill #documents-highlighted-<id> and when it ends,
	// #documents-highlight-end-<id>; never in the row header); type and size;
	// the roles as labels; Highlight… (Highlighted… on one highlighted now),
	// Edit…, Delete…, then Move up and Move down stacked as
	// icon buttons, "Move <title> up" / "down", ids
	// documents-highlight-/-edit-/-delete-/-up-/-down-<id>; a heading's Move up and Move
	// down the same), then "+ Add heading"
	// (#documents-add-heading) and, under each heading, "+ Add document" (#documents-add-<heading id>).
	//
	// Add and Rename heading are the popup #documents-heading-dialog (field
	// #documents-heading-title), or /admin/documents/headings/new and
	// /admin/documents/headings/<id> without JavaScript; a delete is asked in
	// #documents-confirm, or on /admin/documents/<id>/delete and
	// /admin/documents/headings/<id>/delete. Every press re-reads the actor
	// (admin::refresh_actor), returns at once on a sign-out, refuses without
	// administer_site, and says a document_error's sentence in the status
	// region, then reloads.
	//
	// A document's Move up from the top of its heading goes to the end of the
	// heading above, and Move down from the bottom to the start of the one
	// below: each is disabled only at the very top and bottom. A drag's drop
	// (documents_drop_bridge) takes it to any place under any heading, refused
	// with "This list changed since it was shown. Nothing was moved." unless
	// the lists it touches (the document's own heading and the target, each
	// section's data-documents-build, a documents::list_stamp) are still as
	// drawn; other headings may change freely. The check is made under the
	// move's own write lock (document_db::move_document).
	//
	// Each heading folds (spec 2026-12-15-sponsors-drag-document-headings-
	// design.md, Part 2): its documents, the empty line and "+ Add document"
	// are in a ui::add_disclosure, #documents-heading-fold-<id>, whose summary
	// is the heading's h2 (#documents-heading-name-<id>) and a hidden ", 3
	// documents"; the grip and the controls come before it, beside the
	// summary and never in it. All start open; a fold or an opening in the
	// browser is reported (documents_drop_bridge::heading_toggled) and kept
	// for the screen's life, so every rebuild draws it the same, except that
	// a heading added, moved by its buttons or receiving a document is drawn
	// open. The headings drag by their grips (document_headings_drag.js,
	// documents_drop_bridge::headings_dropped), each heading taking its
	// documents, refused with the stale sentence only when the place drawn is
	// gone (document_db::move_heading_to). reload() draws the whole list in a
	// new container, because Wt cannot create a <details> in an Ajax update.
	class documents_admin: public Wt::WContainerWidget
	{
	public:
		explicit documents_admin(documents_admin_deps deps);

		// Reads the headings and documents again and redraws the list.
		void reload();

		// What a page without JavaScript carried back (render_context's
		// carried_notice, carried_focus and carried_note): announced, and the
		// control named focused as the page loads.
		void say_carried(const std::string& notice, const std::string& focus_id, const std::string& note);

	private:
		// The press's re-check. False when the caller must return at once:
		// signed out (nothing more is done here), or no longer holding
		// administer_site (the list reloaded and the refusal reported).
		bool may_act(const std::string& what_did_not_happen);

		void move_heading(long long id, documents::move m);
		void drop_heading(const std::string& heading, int index, const std::string& build);
		void heading_toggled(const std::string& fold_id, int open);
		void move_document(long long id, documents::move m);
		void drop_document(const std::string& doc, const std::string& heading, int index, const std::string& build);
		void open_heading_form(std::optional<long long> id);
		void save_heading();
		void ask_delete_heading(long long id);
		void delete_heading(long long id, const std::string& title);
		void ask_delete_document(long long id);
		void delete_document(long long id, const std::string& title);
		// Highlight… / Highlighted… (#documents-highlight-<id>): the form in
		// #documents-highlight-dialog (document_highlight_form.hpp).
		void open_highlight_form(long long id);

		// The add and edit form for a document in #documents-dialog: `id` is
		// the document being edited, none for a new one, which starts under
		// `heading` (its own "+ Add document", #documents-add-<heading id>).
		void open_document_form(std::optional<long long> id, std::optional<long long> heading = std::nullopt);

		void add_heading_section(const documents::heading_entry&               heading,
		                         const std::vector<documents::document_entry>& docs, std::size_t index,
		                         std::size_t count);
		// `first` and `last`: the very first and very last document of the
		// whole list, where Move up or Move down has nowhere to go.
		void add_document_row(Wt::WContainerWidget* rows, const documents::document_entry& d, bool first, bool last);
		// After a move: focus the same button, or at an end the other one, or
		// with nothing to move past the row's next control.
		void refocus_after_move(const std::string& prefix_up, const std::string& prefix_down,
		                        const std::string& fallback, long long id, documents::move m,
		                        const std::vector<long long>& order);

		documents_admin_deps  m_deps;
		status_region         m_status;
		Wt::WContainerWidget* m_list{nullptr};
		Wt::WWidget*          m_add_heading{nullptr};

		// The order reload() drew, for refocusing after a move.
		std::vector<long long> m_heading_order;
		// Every document, the headings' in turn.
		std::vector<long long> m_document_order;
		// Rename… buttons by heading id, for the popup's return focus.
		std::map<long long, Wt::WWidget*> m_rename_buttons;
		// The headings folded in the browser, as last reported; every other
		// heading is drawn open.
		std::set<long long> m_folded;

		// Built once in the constructor: a <dialog> cannot be made in an Ajax
		// update. Refilled for each use.
		ui::modal_dialog*  m_dialog{nullptr};
		ui::confirm_popup* m_confirm{nullptr};
		ui::modal_dialog*  m_document_dialog{nullptr};
		ui::modal_dialog*  m_highlight_dialog{nullptr};
		status_region      m_dialog_status;
		form_field         m_heading_title;
		// The heading the popup renames, none when it adds.
		std::optional<long long> m_editing;
	};

	// /admin/documents and the paths under it, each in the admin frame with
	// the Documents tab current: the list, /new, /<id>, /headings/new,
	// /headings/<id>, /headings/<id>/delete, /<id>/delete and /<id>/highlight. nullptr for anything else, and
	// with no document store (the site's 404). Callers must already have
	// checked administer_site.
	std::unique_ptr<Wt::WWidget> make_documents_screen(const std::string& path, const render_context& ctx);
} // namespace admin
