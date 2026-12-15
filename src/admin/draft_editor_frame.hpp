#pragma once

#include <Wt/WObject.h>
#include <Wt/Core/observing_ptr.hpp>
#include <Wt/WContainerWidget.h>
#include <Wt/WJavaScript.h>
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
	class confirm_popup;
}

namespace admin
{
	// Words, never a colour (WCAG 1.4.1): a pill is its text on a fill, and
	// the fill only repeats what the text says.
	void add_pill(Wt::WContainerWidget* parent, std::string_view words, std::string_view modifier);
	// The Live / Not on site pill.
	// `id`, when given, names the pill: the editor's title row carries
	// <kind>-state-text, the one place an editor says whether it is live.
	void add_state_pill(Wt::WContainerWidget* parent, bool live, const std::string& id = {});

	// The working copy's words (working-copy spec): the bar's save status,
	// which resources/js/working_copy.js shows from the status element's
	// data attributes, and what the editor says when a store fails or finds
	// another tab's.
	inline constexpr std::string_view working_saving_words = "Saving…";
	inline constexpr std::string_view working_saved_words  = "All changes saved";
	inline constexpr std::string_view working_failed_words =
	  "Your last changes couldn't be saved. They're still on this page; we'll try again.";
	inline constexpr std::string_view other_tab_words =
	  "You're editing this in another tab or window. Reload this page to continue here.";
	// The note under the banner when the editor opened over this person's
	// working copy: "Your changes from <when> aren't submitted yet."
	std::string working_note_words(const std::string& when);

	// A drafted editor's form, stored as the person goes: the container the
	// frame watches, carrying the store request working_copy.js sends (a
	// JSignal, never a JSlot: CLAUDE.md), through a page-wide table the
	// script calls by the form's id (window.ntrWorkingStore[<id>]), defined
	// again on the Ajax upgrade because the first, plain-HTML render runs
	// none.
	class working_form: public Wt::WContainerWidget
	{
	public:
		working_form();
		// The browser's request: the sequence number working_copy.js echoes
		// back with the result. Public so a test can send it.
		Wt::JSignal<int>& store_requested() { return m_store; }
		// Defines the table entry under the form's id; the frame calls it
		// once it has set the id.
		void define_store_function();

	protected:
		void enableAjax() override;

	private:
		Wt::JSignal<int> m_store;
	};

	// Tells working_copy.js how the store it asked for went (`seq` its
	// request's number, 0 for a press's own store): the frame's form, and
	// any other form stored as the person goes (the album photo popup's).
	void answer_working_store(const std::string& form_id, int seq, store_outcome outcome);

	// What a working-mode frame asks of its editor.
	struct working_hooks
	{
		// The owner (the signed-in person), and the item.
		long long   owner{0};
		entity_kind kind{entity_kind::page};
		long long   id{0};
		// The press's re-checks before a store: the sign-in, the drafting
		// grant, the item still there, a refusal saying nothing was `verb`
		// (the press's own: "published", "submitted"; "saved" for a store
		// nobody pressed for). False: signed out (the tab already retired)
		// or refused and said; nothing may follow.
		std::function<bool(const std::string& verb)> may_store;
		// What the form holds now, as a working copy's payload.
		std::function<draft_payload()> payload;
		// Reload and rebuild from what is stored (after a takedown found by
		// a store).
		std::function<void()> rebuilt;
		// A failure from a press (focused), and from a store nobody pressed
		// for (status_region::alert: announced, the focus left in the field).
		std::function<void(const std::string&)> report;
		std::function<void(const std::string&)> alert;
		// A store that landed after a failure was said: the failure's words
		// are withdrawn (status_region::withdraw, silent), so the bar's "All
		// changes saved" never sits under "couldn't be saved".
		std::function<void(const std::string&)> withdraw;
	};

	// The Publish confirmation's details (confirmation::details): what
	// History will record, then each list publish_preview holds, under its
	// own lead sentence (#publish-details, #publish-summary,
	// #publish-needs-input, #publish-other-pages, #publish-not-listed,
	// #publish-photos, #publish-alt-changes).
	// `changes_path` (the item's /changes) adds #publish-see-changes, "See all
	// changes", opening in a new tab so the question is not lost.
	void add_publish_details(Wt::WContainerWidget* host, const publish_preview& preview,
	                         const std::string& changes_path = {});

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
		ui::button_kind confirm_kind{ui::button_kind::destructive};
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
		bool draft_unreadable{false};
		// The live row has a recorded change since the draft's
		// based_on_revision (read only with a readable draft).
		bool draft_older{false};
		// publish_refusal(session, {}) is empty: Publish, Unpublish and
		// Delete are offered.
		bool publisher{false};
		// Delete is offered (to a publisher).
		bool may_delete{false};
		// The item's preview (<editor>/preview): where the bar's Preview
		// goes (this person's copy, else the draft, else live); the
		// banner links the shared draft's, at <preview_path>/draft.
		std::string preview_path;
		// The shared draft's changes (changes_path(kind, id, draft)): the
		// banner's "See changes".
		std::string changes_path;
		// When the fields were loaded from this person's working copy: when
		// it was stored (the note under the banner).
		std::optional<Wt::WDateTime> unsaved_from;
		// That copy could not be read: the note says the form shows what is
		// saved.
		bool unsaved_unreadable{false};
		// A person-photo takedown took a photo out of that copy.
		bool unsaved_photo_removed{false};
		// A working copy of this person's is stored (readable or not):
		// Discard my changes… is shown.
		bool has_copy{false};
		// The review (review_flow.hpp's review_state_of): Send back… is
		// offered, to this author; the draft was sent back by this person,
		// and the review task to see.
		std::optional<std::string> send_back_to;
		// Not offered, because the draft's author (not a coach) can no
		// longer take it up: their name, for the note that says so.
		std::optional<std::string> cannot_send_back_to;
		std::optional<std::string> sent_back_by;
		std::optional<long long>   review_task_id;
	};

	// A confirmed Send back…: the coach's note, the author's name as the bar
	// showed it, and the draft version the bar was built over (a Submit
	// since is refused, review_flow.hpp's send_back).
	struct send_back_press
	{
		std::string note;
		std::string author;
		int         draft_version{0};
	};

	// The parts every draft editor shares (drafts spec §7): the draft banner,
	// the working copy's note, the bottom bar (the save status, Discard my
	// changes…, Discard draft…, Preview, Submit for review, Publish…), the
	// "This <kind>" block (Unpublish…, Delete <kind>…) and the confirmation
	// host. The editor owns its content fields and every handler; the frame
	// builds the controls, asks the questions and stores the working copy
	// (working-copy spec).
	//
	// A WObject so the dialog's closed() can name it as the connection's
	// target, which disconnects when the frame goes first. Each add_* builds
	// into a parent the editor's build() has just cleared; the frame's
	// pointers to what it built are observing, so a cleared parent leaves
	// none dangling.
	class draft_editor_frame: public Wt::WObject
	{
	public:
		// `form` is stored as the person goes (ui::track_working, given
		// `form_id` here), never tracked by form_dirty.js's baselines, and
		// every store goes through store_now; `confirm_dialog` is the
		// screen's one confirmation popup, built in its constructor, never
		// in an Ajax update.
		draft_editor_frame(working_form* form, std::string form_id, frame_words words,
		                   ui::modal_dialog& confirm_dialog, const render_context& ctx, working_hooks hooks);

		// The screen's one question popup for Send back… (built in its
		// constructor, never in an Ajax update), asked with JavaScript; without,
		// the question is drawn in the confirm host (ui::add_inline_confirmation,
		// the same ids).
		void set_send_back_popup(ui::confirm_popup& popup) { m_send_back_popup = &popup; }

		// The draft banner (#draft-banner), nothing without a draft. A draft
		// sent back says so in it (#sent-back-note: "Sent back by <name> — see
		// the review task", the last words a link to the task).
		void add_banner(Wt::WContainerWidget* parent, const frame_state& state);
		// The note for fields loaded from this person's working copy
		// (#unsaved-note), nothing without one: "Your changes from <when>
		// aren't submitted yet." (or that they could not be read), and a
		// takedown's line. Discard my changes… is the bar's.
		void add_unsaved_note(Wt::WContainerWidget* parent, const frame_state& state);
		// Where a confirmation goes without JavaScript (#editor-confirm-host):
		// at the top of the form, where a page load puts the reader.
		Wt::WContainerWidget* add_confirm_host(Wt::WContainerWidget* parent);
		// The bottom bar (#editor-bar): the save status (#editor-bar-status,
		// plain text, never a live region, which working_copy.js keeps:
		// "Saving…", "All changes saved", the failure, the other tab) with
		// Try again (#working-retry, the script's alone, shown after a failed
		// store), Discard my changes… (#discard-mine, while a copy is
		// stored; it asks, then on_discard_mine), Discard draft… (with a
		// draft; on_discard gets the version the confirmation asked about),
		// Preview (#preview-draft), Submit for review (#save-draft) and, for a
		// publisher, Publish…. Every one is a button, a submit without
		// JavaScript, whose handler stores the form first. For a publisher
		// offered it (frame_state::send_back_to), Send back… (#send-back,
		// secondary) before Publish…: it asks "Send this draft back to
		// <author>?" with an optional note (#send-back-note), then
		// on_send_back with the note, the author's name and the draft version
		// the bar was built over. For a publisher whose draft's author can no
		// longer take it up (frame_state::cannot_send_back_to), a note in its
		// place (#send-back-unavailable).
		void add_bar(Wt::WContainerWidget* parent, const frame_state& state, std::function<void()> on_save,
		             std::function<void()> on_publish, std::function<void(int)> on_discard,
		             std::function<void()> on_preview, std::function<void()> on_discard_mine = {},
		             std::function<void(const send_back_press&)> on_send_back = {});
		// The "This <kind>" block (#<this_id>): the state, and for a
		// publisher Unpublish… (when live) and Delete <kind>… (may_delete),
		// each asking first with the question given.
		void add_this_block(Wt::WContainerWidget* parent, const frame_state& state, std::function<void()> on_unpublish,
		                    std::function<void()> on_delete, std::string unpublish_question,
		                    std::string delete_question);

		// Asks `question`: in the popup with JavaScript, in #editor-confirm
		// inside the confirm host without. Decided at the press, because a
		// page's first render is plain HTML even for a browser that runs
		// scripts.
		void ask(confirmation question);
		// Where focus returns when a confirmation's confirm button closes the
		// popup (the control that opened it may be rebuilt away).
		void set_focus_target(Wt::WWidget* target);

		// working_copy.js: mark_clean resets its state for the form just
		// rebuilt; recheck_dirty and mark_dirty (a key typed and left, an
		// image picked: the server heard of a change) store at once.
		void mark_clean();
		void recheck_dirty();
		void mark_dirty();

		// Leaves the editor for `path` (Preview, after its store). With
		// JavaScript this session moves in place (the screen is retired, so
		// the caller returns at once); without, a redirect, to `fragment`
		// within it when one is given (an element id, for the scroll).
		void leave_for(const std::string& path, const std::string& fragment = {});

		// The current bar's buttons, or null (no bar, or no Publish for a
		// drafter).
		Wt::WPushButton* save_button() const { return m_save.get(); }
		Wt::WPushButton* publish_button() const { return m_publish.get(); }

		// ── The working copy ────────────────────────────────────────────────
		// After every build: the payload the copy is measured against (the
		// form as it shows the draft, else live, read through the same
		// payload function as every store, so an untouched form is no
		// change), and this person's copy as load() found it (readable or
		// not), whose version the next store sends. Also takes the item's
		// revision now: a copy begun after something moved the item on since
		// this load is stale too.
		void loaded(draft_payload base, const std::optional<unsaved_copy>& copy);
		// Stores what the form holds (or `payload`, an editor's own change
		// to it: a section added) as this person's working copy: the
		// re-checks first (nullopt: signed out, or refused and said; nothing
		// may follow), then the store. A failure and another tab's copy are
		// reported (the latter stops every later store); a takedown found is
		// taken out of the typing, stored again and the form rebuilt with the
		// note. Tells the browser how the store went.
		// `background`: a store nobody pressed for (the browser's, a key
		// typed and left, a pick), whose failure is said without moving the
		// focus. `verb` is what a refusal of the re-check says did not
		// happen: the press's own, "saved" for a store on its own.
		std::optional<store_outcome> store_now(std::optional<draft_payload> payload = std::nullopt,
		                                       bool background = false, const std::string& verb = "saved");
		// Whether a copy is stored (the last store's, or load()'s).
		bool has_copy() const { return m_copy_version != 0; }
		// The stale sentence (admin::stale_copy_refusal's) when the stored
		// copy's item has moved on since it was begun or since this editor
		// loaded; nullopt when it may be submitted or published.
		std::optional<std::string> stale_sentence();
		// Ends this person's copy (after it was submitted or published, or
		// discarded); false when the delete failed (logged).
		bool end_copy();
		// Discard my changes' check: the other-tab sentence when the stored
		// copy is not the one this tab holds (another tab stored since, or
		// this one stopped), so a stale tab never throws away newer typing.
		std::optional<std::string> discard_refusal();

	private:
		void fill_confirmation(Wt::WContainerWidget* host, bool in_popup);
		// Send back…'s question, in the popup or in the confirm host.
		void ask_send_back(const Wt::WWidget& opener, const std::string& author, int draft_version,
		                   std::function<void(const send_back_press&)> on_send_back);
		// The browser's store request, from working_copy.js.
		void store_from_browser(int seq);
		// working_copy.js's state after a store: `seq` 0 for a press's.
		void tell_browser(int seq, store_outcome outcome);
		void show_discard_mine();
		// working_hooks::withdraw for the failure a store says.
		void withdraw_failure();

		std::string m_form_id;
		frame_words m_words;
		// The drafts store and the editor's hooks.
		draft_db*     m_drafts{nullptr};
		working_hooks m_hooks;
		draft_payload m_store_base;
		// What this tab last stored (or loaded from the copy): a takedown's
		// keys are those it held that the stripped copy no longer does.
		draft_payload m_last_stored;
		int           m_copy_version{0};
		long long     m_loaded_revision{0};
		// Another tab's copy was found: nothing more is stored from here.
		bool m_stopped{false};
		// The store request being answered (0: a press's own store).
		int                                      m_store_seq{0};
		Wt::Core::observing_ptr<Wt::WPushButton> m_discard_mine;
		ui::modal_dialog&                        m_dialog;
		ui::confirm_popup*                       m_send_back_popup{nullptr};
		// References to what outlives the render, never the render_context
		// itself, which is a stack temporary.
		auth::user_db&              m_users;
		const auth::session_data&   m_session;
		const display::date_format& m_formats;

		Wt::Core::observing_ptr<Wt::WContainerWidget> m_confirm_host;
		Wt::Core::observing_ptr<Wt::WPushButton>      m_save;
		Wt::Core::observing_ptr<Wt::WPushButton>      m_publish;
		Wt::Core::observing_ptr<Wt::WWidget>          m_focus_target;
		std::optional<confirmation>                   m_confirm;
	};
} // namespace admin
