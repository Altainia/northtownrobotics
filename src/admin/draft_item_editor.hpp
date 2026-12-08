#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/album_draft_editor.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_editor_frame.hpp"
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
		publish_preview (*describe)(const render_context&, long long);
	};

	// Each kind's words, defined beside its editor (robot_editor.cpp,
	// sponsor_editor.cpp, event_editor.cpp): the editor says them, and the
	// preview of unsaved changes asks Publish… in the same words.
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
	// they call — Save draft (version-checked: a draft saved since this
	// editor loaded it is refused and the typing kept), Discard draft…,
	// Publish… (Save & publish… when the form differs from what was
	// loaded), Unpublish… and Delete <noun>…. Every write is the draft; only
	// Publish changes the item on the site.
	//
	// The ids are spelled from the noun: form <noun>-editor-form, title
	// <noun>-editor-title, status <noun>-editor-summary and
	// <noun>-editor-live, and the frame's publish-<noun>, this-<noun>,
	// delete-<noun>, unpublish-<noun>.
	//
	// A kind supplies its fields: reset_fields, build_fields, form_state,
	// form_placements and valid, and payload_for when its draft carries more
	// than the snapshot and its placements (a robot's album changes). The
	// derived constructor calls load() and build() last.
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
		// Whether Preview may keep `state` as the unsaved copy: a copy holds
		// the entry, so a kind whose fields can hold text the entry cannot
		// (an event's time that does not parse) refuses it here, marking the
		// field and reporting the editor's own sentence, rather than
		// previewing (and later saving) the entry without it. The default:
		// true.
		virtual bool previewable(const Entry& state);
		// The draft a write saves. The default: the snapshot, the
		// placements, and the album changes given (or the saved draft's).
		virtual draft_payload payload_for(const Entry&                             state,
		                                  std::vector<placement>                   placements,
		                                  std::optional<std::vector<album_change>> album_changes);

		// Whether what the form holds differs from what is saved (the draft
		// or the live item this editor loaded, never the person's unsaved
		// copy), so that Publish… saves it first (Save & publish…) and
		// Preview keeps it as the copy. The default
		// compares the snapshot and the placements; a kind whose fields can
		// hold text its entry cannot (an event's unparseable time) says so
		// too, so that valid() refuses it rather than Publish dropping it.
		virtual bool form_differs(const Entry& state, const std::vector<placement>& placements) const;

		void load();
		void build();
		// EVERY rebuild after a press goes through here: load(), build(),
		// and the form clean (form_dirty.js), because what the form shows is
		// then what was loaded. A bare build() leaves the browser's dirty
		// mark on a form whose typing it has just replaced, so the bar says
		// "Unsaved changes" and leaving asks about typing that is gone.
		void rebuilt(bool just_saved, bool just_published = false);
		// What is typed, saved into the draft before an action that rebuilds
		// the form (Publish…'s Save & publish, Unpublish), so the rebuild
		// loses nothing: nothing to save (false), saved and rebuilt (true),
		// or refused (nullopt, already reported, the typing kept), with
		// valid()'s sentences led by `refused` and a failed write said as
		// `failed`.
		std::optional<bool> save_typing(const std::string& refused, const std::string& failed);
		// A draft write from the album, with what is typed checked first as
		// Save draft checks it (album_draft_host::write's contract).
		album_write write_typed(const std::function<void(std::vector<placement>&)>& edit,
		                        std::vector<album_change>                          changes);

		// The re-checks a press runs before it writes: the sign-in, then the
		// grant (drafting / publishing), then that the item is still there.
		// False: reported (or signed out), nothing to do.
		bool may_write_draft(const std::string& verb);
		bool may_publish(const std::string& verb);
		// Version-checked against the draft this editor loaded.
		draft_save write_draft(const Entry&                             state,
		                       std::vector<placement>                   placements,
		                       std::optional<std::vector<album_change>> album_changes = std::nullopt);
		void report_stale();
		// What item_draft_refusal compares `state` with: the live item as
		// loaded, and the readable saved draft's image key (a drafter may
		// keep what a coach put there).
		item_draft_base<Entry> draft_base() const;
		// item_draft_refusal for `state` and the placements the form holds
		// for it: Save draft's checks, which every write of what is typed
		// asks (Save draft, Save & publish, Unpublish, an album change).
		draft_refusal draft_check(const Entry& state) const;

		// The version a draft write expects: the unsaved copy's base when
		// the form was loaded from one, else the draft this editor loaded
		// (nullopt: none).
		std::optional<int> expected_version() const;
		// The live revision a copy stored now is based on: the loaded copy's
		// when the form was loaded from one, else, with no draft, the live
		// item's newest now (unsaved_copy::base_revision).
		std::optional<long long> copy_base_revision() const;

		void save_draft();
		void discard_draft(int version);
		// Preview: keeps what is typed as this person's unsaved copy and
		// opens its preview, or the draft's when nothing differs.
		void preview_now();
		// "Discard them": this person's copy only, never the draft.
		void discard_unsaved_now();
		// Removes the copy this editor loaded, and only while it is still
		// the one stored: another tab's newer copy is kept. False when the
		// discard failed (logged); the copy stays.
		bool discard_loaded_copy();
		void start_publish();
		void publish_now(std::optional<int> draft_version);
		void unpublish_now();
		void remove_item();

		std::string noun() const { return std::string{traits::noun}; }

		// References to the stores, never to the render_context, which is a
		// stack temporary.
		content_db&           m_content;
		revision_db&          m_revisions;
		draft_db&             m_drafts;
		auth::user_db&        m_users;
		// render_context's own sign-out callback: a press by an account that
		// has since been REMOVED must end the session rather than merely
		// refuse (revocation.hpp).
		std::function<void()> m_on_signed_out;
		auth::session_data&   m_session;

		long long         m_id{0};
		item_editor_words m_words;

		// What load() read: the live item, its draft, this person's unsaved
		// copy of it (only when its snapshot reads), what is saved (the
		// draft's item, or the live one) and what the form starts from (the
		// copy's item, or what is saved).
		std::optional<Entry>        m_live;
		std::optional<draft_entry>  m_draft;
		std::optional<unsaved_copy> m_copy;
		// When the copy this editor saw was stored, readable or not, and
		// whether it could not be read (the note then offers only Discard
		// them).
		std::optional<Wt::WDateTime> m_copy_at;
		bool                         m_copy_unreadable{false};
		Entry                       m_saved;
		Entry                       m_base;
		bool                       m_draft_unreadable{false};
		// The copy's placements (or the draft's), each image place's live
		// words where they hold none (with_live_words), and any made in the
		// picker since.
		std::vector<placement>     m_placements;
		// What form_differs compares the form's placements with: the draft's
		// as stored, or, with no draft, the image place's live words.
		std::vector<placement>     m_saved_placements;
		bool                       m_just_saved{false};
		bool                       m_just_published{false};

		Wt::WText*            m_title_text{nullptr};
		Wt::WContainerWidget* m_title_pills{nullptr};
		Wt::WContainerWidget* m_body{nullptr};

		// A COPY of the context: the picker's handlers fire long after the
		// render that built this screen has returned.
		render_context                      m_ctx;
		// Built in the constructor, outside m_body (which build() clears),
		// never in an Ajax update. Null for a kind with no image
		// (item_traits::has_image).
		ui::modal_dialog*                   m_picker{nullptr};
		std::unique_ptr<draft_editor_frame> m_frame;

		// The page load's upgrade: a form loaded from a copy is dirty, and
		// the mark sent while the page was plain HTML never ran.
		void enableAjax() override;

	private:
		frame_state frame_now() const;
		void        build_title();
	};

	extern template class draft_item_editor<robot_entry>;
	extern template class draft_item_editor<sponsor_entry>;
	extern template class draft_item_editor<event_entry>;
} // namespace admin
