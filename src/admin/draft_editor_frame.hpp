#pragma once

#include <Wt/WObject.h>
#include <Wt/Core/observing_ptr.hpp>
#include <Wt/WContainerWidget.h>
#include <Wt/WDateTime.h>
#include <Wt/WPushButton.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "admin/draft_db.hpp"
#include "admin/draft_publish.hpp"
#include "widgets/button.hpp"

struct render_context; // widgets/render_context.hpp

namespace auth
{
	class user_db;
	struct session_data;
}

namespace display
{
	struct date_format;
}

namespace ui
{
	class modal_dialog;
}

namespace admin
{
	// Words, never a colour (WCAG 1.4.1): a pill is its text on a fill, and
	// the fill only repeats what the text says.
	void add_pill(Wt::WContainerWidget* parent, std::string_view words, std::string_view modifier);
	// The Live / Not on site pill.
	void add_state_pill(Wt::WContainerWidget* parent, bool live);

	// The preview of a person's unsaved copy of an item (preview-unsaved
	// spec): /admin/<robots|sponsors|events>/<id>/preview/unsaved, and for a
	// page /admin/pages/<live slug>/preview/unsaved. The editor's Preview
	// goes there after storing the copy; draft_preview serves it. `kind` is
	// robot, sponsor or event (a page is named by its slug, the overload
	// below), and anything else throws std::invalid_argument.
	std::string unsaved_preview_path(entity_kind kind, long long id);
	std::string unsaved_preview_path(const std::string& page_slug);

	// A version-checked draft write refused as stale: someone saved the
	// draft again (`draft_still_there`) or discarded it since this editor
	// loaded it, or, `from_copy`, since the person's unsaved changes were
	// made. Reload does not help a copy (it loads the copy again), so that
	// sentence says to discard them instead. A copy made with no draft to
	// base it on (`copy_had_draft` false) is stale when a draft has been
	// saved since, or when the live item was published, unpublished or
	// reverted since (draft_db::save's expected_revision).
	std::string stale_draft_sentence(bool draft_still_there, bool from_copy, bool copy_had_draft = true);

	// What "Discard them" says when the copy it discarded had been replaced
	// since the editor loaded it, by the same person's Preview in another
	// tab: that newer copy is kept, and the rebuilt form shows it.
	inline constexpr std::string_view newer_unsaved_words = "Your newer unsaved changes from another tab are shown.";

	// The Publish confirmation's details (confirmation::details): what
	// History will record, then each list publish_preview holds, under its
	// own lead sentence (#publish-details, #publish-summary,
	// #publish-needs-input, #publish-other-pages, #publish-not-listed,
	// #publish-photos, #publish-alt-changes).
	void add_publish_details(Wt::WContainerWidget* host, const publish_preview& preview);

	// A question asked before a destructive press acts: in the screen's popup
	// with JavaScript, in a box at the top of the form without (the same ids
	// either way).
	struct confirmation
	{
		std::string           title;
		std::string           question;
		std::string           confirm_label;
		std::string           confirm_id;
		std::function<void()> action;
		// Destructive for a delete, discard or unpublish; primary for
		// Publish, the one action the screen is for.
		ui::button_kind       confirm_kind{ui::button_kind::destructive};
		// What else the question shows, between it and its buttons
		// (Publish's summary and lists).
		std::function<void(Wt::WContainerWidget*)> details{};
	};

	// What differs between the kinds an editor drafts. Every other id and
	// word the frame renders is the page editor's, spelled from kind_noun
	// where it names the kind ("delete-<kind>", "Delete <kind>", "The live
	// <kind> has not changed.").
	struct frame_words
	{
		// "page", "robot", "sponsor", "event": one plain lower-case word,
		// because it is spelled into ids as well as sentences.
		std::string kind_noun;
		std::string this_heading; // "This page"
		std::string delete_label; // "Delete page…"
		std::string publish_id;   // "publish-page"
		std::string this_id;      // "this-page"
	};

	// What the editor loaded, as the frame shows it.
	struct frame_state
	{
		// The live row is on the site.
		bool                       live{false};
		std::optional<draft_entry> draft;
		// A draft exists but its snapshot could not be read.
		bool                       draft_unreadable{false};
		// The live row has a recorded change since the draft's
		// based_on_revision (read only with a readable draft).
		bool                       draft_older{false};
		// Right after Save draft: Save draft's clean label is "Saved ✓".
		bool                       just_saved{false};
		// Right after Publish: Publish's clean label is a disabled
		// "Published ✓".
		bool                       just_published{false};
		// publish_refusal(session, {}) is empty: Publish, Unpublish and
		// Delete are offered.
		bool                       publisher{false};
		// Delete is offered (to a publisher).
		bool                       may_delete{false};
		// The draft's preview: the banner's link, and where the bar's
		// Preview goes when nothing is unsaved.
		std::string                preview_path;
		// When the fields were loaded from this person's unsaved copy: when
		// it was stored (the note under the banner).
		std::optional<Wt::WDateTime> unsaved_from;
		// That copy could not be read: the note offers only Discard them.
		bool                         unsaved_unreadable{false};
		// A person-photo takedown took a photo out of that copy.
		bool                         unsaved_photo_removed{false};
	};

	// The parts every draft editor shares (drafts spec §7): the draft banner,
	// the bottom bar (Discard draft…, Preview, Save draft, Publish…), the
	// "This <kind>" block (Unpublish…, Delete <kind>…) and the confirmation
	// host. The editor owns its content fields and every handler; the frame
	// builds the controls, asks the questions and keeps form_dirty.js's marks.
	//
	// A WObject so the dialog's closed() can name it as the connection's
	// target, which disconnects when the frame goes first. Each add_* builds
	// into a parent the editor's build() has just cleared; the frame's
	// pointers to what it built are observing, so a cleared parent leaves
	// none dangling.
	class draft_editor_frame: public Wt::WObject
	{
	public:
		// `form` is the container form_dirty.js watches (given `form_id`
		// here); `confirm_dialog` is the screen's one confirmation popup,
		// built in its constructor, never in an Ajax update.
		draft_editor_frame(Wt::WContainerWidget* form,
		                   std::string           form_id,
		                   frame_words           words,
		                   ui::modal_dialog&     confirm_dialog,
		                   const render_context& ctx);

		// The draft banner (#draft-banner), nothing without a draft.
		void add_banner(Wt::WContainerWidget* parent, const frame_state& state);
		// The note for fields loaded from this person's unsaved copy
		// (#unsaved-note), nothing without one: when it was stored, and
		// "Discard them" (#discard-unsaved), which asks first and then calls
		// on_discard. Save draft and Preview are the bar's.
		void add_unsaved_note(Wt::WContainerWidget* parent, const frame_state& state, std::function<void()> on_discard);
		// Where a confirmation goes without JavaScript (#editor-confirm-host):
		// at the top of the form, where a page load puts the reader.
		Wt::WContainerWidget* add_confirm_host(Wt::WContainerWidget* parent);
		// The bottom bar (#editor-bar). on_discard gets the draft version the
		// confirmation asked about. Preview (#preview-draft) is a button, a
		// submit without JavaScript: the server decides at the press whether
		// anything is unsaved (on_preview), never the browser.
		void add_bar(Wt::WContainerWidget*     parent,
		             const frame_state&        state,
		             std::function<void()>     on_save,
		             std::function<void()>     on_publish,
		             std::function<void(int)>  on_discard,
		             std::function<void()>     on_preview);
		// The "This <kind>" block (#<this_id>): the state, and for a
		// publisher Unpublish… (when live) and Delete <kind>… (may_delete),
		// each asking first with the question given.
		void add_this_block(Wt::WContainerWidget* parent,
		                    const frame_state&    state,
		                    std::function<void()> on_unpublish,
		                    std::function<void()> on_delete,
		                    std::string           unpublish_question,
		                    std::string           delete_question);

		// Asks `question`: in the popup with JavaScript, in #editor-confirm
		// inside the confirm host without. Decided at the press, because a
		// page's first render is plain HTML even for a browser that runs
		// scripts.
		void ask(confirmation question);
		// Where focus returns when a confirmation's confirm button closes the
		// popup (the control that opened it may be rebuilt away).
		void set_focus_target(Wt::WWidget* target);

		// form_dirty.js: clean after a write (mark_saved when the last bar
		// was built just_saved); judged by the fields again after the server
		// heard of one typed (an image key typed and left: put back, it is no
		// change); and dirty whatever the fields hold after a change the
		// browser did not type (a picked image, or the preview's copy after a
		// refused leave).
		void mark_clean();
		void recheck_dirty();
		void mark_dirty();
		// Dirty, from the person's stored unsaved copy: leaving asks nothing
		// until they type again (ui::mark_restored).
		void mark_restored();

		// Leaves the editor for `path` (Preview): the form is marked clean
		// first, so neither the leave question nor the browser's own
		// "Leave page?" asks about typing the press has just kept. With
		// JavaScript this session moves in place (the screen is retired, so
		// the caller returns at once); without, a redirect.
		void leave_for(const std::string& path);

		// The current bar's buttons, or null (no bar, or no Publish for a
		// drafter).
		Wt::WPushButton* save_button() const { return m_save.get(); }
		Wt::WPushButton* publish_button() const { return m_publish.get(); }

	private:
		void fill_confirmation(Wt::WContainerWidget* host, bool in_popup);

		std::string                 m_form_id;
		frame_words                 m_words;
		ui::modal_dialog&           m_dialog;
		// References to what outlives the render, never the render_context
		// itself, which is a stack temporary.
		auth::user_db&              m_users;
		const auth::session_data&   m_session;
		const display::date_format& m_formats;

		Wt::Core::observing_ptr<Wt::WContainerWidget> m_confirm_host;
		Wt::Core::observing_ptr<Wt::WPushButton>      m_save;
		Wt::Core::observing_ptr<Wt::WPushButton>      m_publish;
		Wt::Core::observing_ptr<Wt::WWidget>          m_focus_target;
		bool                                          m_just_saved{false};
		std::optional<confirmation>                   m_confirm;
	};
} // namespace admin
