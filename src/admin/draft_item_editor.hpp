#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/album_draft_editor.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_editor_frame.hpp"
#include "admin/draft_changes_view.hpp"
#include "admin/draft_item.hpp"
#include "admin/draft_publish.hpp"
#include "admin/revision_db.hpp"
#include "widgets/render_context.hpp"

namespace ui
{
	class modal_dialog;
}

namespace admin
{
	// The sentences that differ between kinds of item. Everything else the
	// editor says is spelled from item_traits<Entry>::noun ("This robot no
	// longer exists", "Publish robot", "Delete the robot '<name>'? …").
	struct item_editor_words
	{
		// The shell's h1 ("Edit robot").
		std::string shell_title;
		// Publish…'s question, for a live item and for one not on the site.
		std::string publish_live; // "Publish this draft? The robot's page changes at once."
		std::string publish_new;  // "Publish this robot? Its page goes on the site at once."
		// Where Unpublish takes it off: "Take <name> off <off_where>? It
		// stays here and can be published again."
		std::string off_where; // "the site", "the sponsors page"
		// Unpublish's announcement.
		std::string unpublished;
		// The kind's publish functions (draft_publish.hpp).
		publish_result (*publish)(const render_context&, long long, const publish_hooks&, std::optional<int>);
		bool (*unpublish)(const render_context&, long long);
		publish_preview (*describe)(const render_context&, long long, const draft_payload*);
	};

	// Each kind's words, defined beside its editor (robot_editor.cpp,
	// sponsor_editor.cpp, event_editor.cpp): the editor says them.
	template<typename Entry>
	const item_editor_words& item_words();
	template<>
	const item_editor_words& item_words<robot_entry>();
	template<>
	const item_editor_words& item_words<sponsor_entry>();
	template<>
	const item_editor_words& item_words<event_entry>();

	// One item's editor on drafts (drafts spec §7, Part B), written once for
	// robots, sponsors and events: the title with its pills, the frame's
	// banner, bar, "This <noun>" block and confirmations, and every handler
	// they call — Submit for review (version-checked: a draft saved since
	// this editor loaded it is refused and the typing kept), Discard draft…,
	// Publish… (asking about the person's copy, which its confirm submits
	// before publishing), Unpublish… and Delete <noun>…. Typing is the
	// person's working copy until a hand-over; only Publish changes the item
	// on the site.
	//
	// The ids are spelled from the noun: form <noun>-editor-form, title
	// <noun>-editor-title, status <noun>-editor-summary and
	// <noun>-editor-live, and the frame's publish-<noun>, this-<noun>,
	// delete-<noun>, unpublish-<noun>.
	//
	// A kind supplies its fields: reset_fields, build_fields, form_state,
	// form_placements and valid, and payload_for when its draft carries more
	// than the snapshot and its placements (a robot's album changes). The
	// derived constructor calls read_saved() and build() last.
	template<typename Entry>
	class draft_item_editor: public admin_shell
	{
	public:
		draft_item_editor(long long id, const render_context& ctx, item_editor_words words);
		~draft_item_editor() override;

	protected:
		using traits = item_traits<Entry>;

		// Forgets every field widget, before build() clears them.
		virtual void reset_fields() = 0;
		// The kind's fields, between the confirm host and the bar.
		virtual void build_fields(Wt::WContainerWidget* parent) = 0;
		// What the form holds now, over m_base.
		virtual Entry form_state() const = 0;
		// The placements the form holds now, for `state`.
		virtual std::vector<placement> form_placements(const Entry& state) const = 0;
		// Every refusal for `state`, reported with `refused` leading ("The
		// draft was not saved", "Nothing was published"); may complete a
		// field as it is saved (a website's https://). False: nothing is
		// written.
		virtual bool valid(Entry& state, const std::string& refused) = 0;
		// Whether Preview, Submit for review and Publish may go on with
		// `state`: a copy holds the entry, so a kind whose fields can hold
		// text the entry cannot (an event's time that does not parse, kept in
		// the copy's raw fields) refuses here, marking the field and
		// reporting the editor's own sentence led by `refused`. The default:
		// true.
		virtual bool previewable(const Entry& state, const std::string& refused = "Nothing was previewed");
		// The draft a write saves. The default: the snapshot, the
		// placements, and the album states given (or the form's: the copy's,
		// else the saved draft's).
		virtual draft_payload payload_for(const Entry& state, std::vector<placement> placements,
		                                  std::optional<std::vector<album_state>> album_states);
		// The fields' typing the entry cannot hold, by field id (an event's
		// picker that does not read): kept in the working copy's raw fields,
		// and put back by restore_raw_fields after the copy's form is built.
		// The defaults: none, and nothing.
		virtual std::map<std::string, std::string> raw_fields_now() const;
		virtual void                               restore_raw_fields(const std::map<std::string, std::string>& raw);
		// Marks the item's image field with `mark` (a kind with an image: its
		// placed_image_field's mark). The default, for a kind with none:
		// nothing.
		virtual void mark_image(const Entry& state, const draft_field_mark& mark);
		// True while the screen draws a page of its own in the form's place
		// (a robot's gallery photo without JavaScript): build_fields alone,
		// under the title, with no banner, bar or "This <kind>" block. The
		// default: false.
		virtual bool fields_only() const { return false; }

		// Reads the live item, its draft and this person's working copy. Never
		// named load(): that is Wt's virtual, which marks the widget loaded.
		void read_saved();
		// The form, built twice when a copy is loaded: first showing what is
		// saved, whose payload is what the copy is measured against (so an
		// untouched form is no change, and typing back to it ends the copy),
		// then showing the copy.
		void build();
		// EVERY rebuild after a press goes through here: read_saved(), build(),
		// and working_copy.js's state reset, because what the form shows is
		// then what is stored.
		void rebuilt();
		// What the form holds now, as a working copy's payload (raw fields
		// included).
		draft_payload payload_now();
		// Stores the form first, as every press does (draft_editor_frame::
		// store_now); false when the press must stop (signed out, refused,
		// failed or another tab's copy, each already said).
		bool stored_first(const std::string& verb);
		// The copy handed to the shared draft: what is typed, checked as
		// Submit for review checks it, then the draft written (version-
		// checked) and the copy ended. Nothing to hand over (false), handed
		// over and rebuilt (true), or refused (nullopt, already reported, the
		// typing kept), with valid()'s sentences led by `refused` and a
		// failed write said as `failed`. The form must be stored first.
		// `record`: Submit for review's own hand-over, which records a
		// submission (the payload and live as it is now) with the draft.
		std::optional<bool> submit_typing(const std::string& refused, const std::string& failed, bool record = false);
		// The copy's entry as it would be handed over now: not stale, and
		// passing what the entry can hold and Submit's checks (completed as
		// they complete it). nullopt: reported (with `refused` leading
		// valid()'s sentences), the typing kept.
		std::optional<Entry> submittable(const std::string& refused);
		// An album change from the album editor: a store like any other.
		album_write write_typed(std::vector<album_state> states);

		// The re-checks a press runs before it writes: the sign-in, then the
		// grant (drafting / publishing), then that the item is still there.
		// False: reported (or signed out), nothing to do.
		bool may_write_draft(const std::string& verb);
		bool may_publish(const std::string& verb);
		// What item_draft_refusal compares `state` with: the live item as
		// loaded, and the readable saved draft's image key (a drafter may
		// keep what a coach put there).
		item_draft_base<Entry> draft_base() const;
		// item_draft_refusal for `state` and the placements the form holds
		// for it: Submit for review's checks, which every hand-over asks
		// (Submit, Publish, Unpublish).
		draft_refusal draft_check(const Entry& state) const;

		// Submit for review.
		void save_draft();
		// Send back… answered: the draft back to its author, with `note`.
		void send_back_now(const send_back_press& press);
		void discard_draft(int version);
		// Preview: stores the form, then opens the preview of this person's
		// copy, or the draft's when there is none.
		void preview_now();
		// Discard my changes: this person's copy only, never the draft.
		void discard_unsaved_now();
		// Publish…: stores the form and asks, describing the draft as the
		// confirm will make it; nothing is handed over yet, so a cancelled
		// question leaves the copy private and the draft as it was.
		void start_publish();
		// The confirm: stores the form again (a plain page posts it with the
		// answer), submits the copy under the draft version the question
		// described (`draft_version`), then publishes what that made.
		void publish_now(std::optional<int> draft_version);
		void unpublish_now();
		void remove_item();

		std::string noun() const { return std::string{traits::noun}; }

		// References to the stores, never to the render_context, which is a
		// stack temporary.
		content_db&    m_content;
		revision_db&   m_revisions;
		draft_db&      m_drafts;
		auth::user_db& m_users;
		// render_context's own sign-out callback: a press by an account that
		// has since been REMOVED must end the session rather than merely
		// refuse (revocation.hpp).
		std::function<void()> m_on_signed_out;
		auth::session_data&   m_session;

		long long         m_id{0};
		item_editor_words m_words;

		// What read_saved() read: the live item, its draft, this person's working
		// copy of it (only when its snapshot reads; m_copy_found whether it
		// reads or not), what is saved (the draft's item, or the live one)
		// and what the form starts from (the copy's item, or what is saved).
		std::optional<Entry>        m_live;
		std::optional<draft_entry>  m_draft;
		std::optional<unsaved_copy> m_copy;
		std::optional<unsaved_copy> m_copy_found;
		std::optional<Entry>        m_typed;
		// When the copy this editor saw was stored, readable or not, and
		// whether it could not be read (the note then offers only Discard
		// them).
		std::optional<Wt::WDateTime> m_copy_at;
		bool                         m_copy_unreadable{false};
		Entry                        m_saved;
		Entry                        m_base;
		bool                         m_draft_unreadable{false};
		// The copy's placements (or the draft's), each image place's live
		// words where they hold none (with_live_words), and any made in the
		// picker since.
		std::vector<placement> m_placements;
		// The form's placements when it shows what is saved: the draft's as
		// stored, or, with no draft, the image place's live words.
		std::vector<placement> m_saved_placements;
		// The album states the form holds: the copy's, else the draft's.
		std::vector<album_state> m_album_states;
		// The tray photos the last draft_check accepted the image key for
		// (draft_refusal::tray_keys), re-checked by the save that follows it.
		mutable std::set<std::string> m_checked_tray_keys;

		Wt::WText*            m_title_text{nullptr};
		Wt::WContainerWidget* m_title_pills{nullptr};
		working_form*         m_body{nullptr};

		// A COPY of the context: the picker's handlers fire long after the
		// render that built this screen has returned.
		render_context m_ctx;
		// Built in the constructor, outside m_body (which build() clears),
		// never in an Ajax update. Null for a kind with no image
		// (item_traits::has_image).
		ui::modal_dialog*                   m_picker{nullptr};
		std::unique_ptr<draft_editor_frame> m_frame;

	private:
		frame_state frame_now() const;
		void        build_title();
		// One build of the form from m_base, m_placements and m_album_states.
		void build_form();
	};

	extern template class draft_item_editor<robot_entry>;
	extern template class draft_item_editor<sponsor_entry>;
	extern template class draft_item_editor<event_entry>;
} // namespace admin
