#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WJavaScript.h>
#include <Wt/WSignal.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "tasks/permissions.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/form_checkbox.hpp"
#include "widgets/live_screen.hpp"
#include "widgets/outside_press.hpp"
#include "widgets/status_region.hpp"

namespace tasks
{
	// What the panel needs besides the task (spec 2026-12-17, Part 1).
	struct checklist_panel_deps
	{
		auth::user_db&                users;
		ui::actor_check               check;
		long long                     viewer_id{0};
		display::date_format          formats{};
		const std::chrono::time_zone* zone{nullptr};
		int                           heading_level{2}; // the "Checklists" section's; each checklist one below
		ui::confirm_popup*            confirm{nullptr}; // the screen's (Task 4)
		std::function<void()>         history_changed;  // a checklist added, renamed or deleted (Task 4)
	};

	// Where an item's drag reaches the server (resources/js/checklist.js, a
	// drag_gesture.js configuration): built once in the panel's constructor,
	// outside the list it redraws, on the task page and in the quick look
	// (checklist.js lifts inside the open <dialog>), with no fixed id: its
	// signal is exposed under its id, and a retired quick look's editor keeps
	// its bridge alive beside the new one's. The browser calls
	// window.ntrChecklistDrop(checklistId, itemId, index, build), which this
	// defines in its constructor (a session already running scripts) and again
	// in enableAjax() (a page load's upgrade), never through a JSlot;
	// `dropped` carries the checklist's id, the item's, the 0-based place it
	// takes (counted with it taken out) and the checklist's stamp as drawn
	// (list_order::list_stamp).
	class checklist_drop_bridge: public Wt::WContainerWidget
	{
	public:
		checklist_drop_bridge();

		Wt::JSignal<std::string, std::string, int, std::string>& dropped() { return m_drop; }

	protected:
		void enableAjax() override;

	private:
		void define_drop_function();

		Wt::JSignal<std::string, std::string, int, std::string> m_drop{this, "checklistDrop"};
	};

	// What commit_pending wrote and what it could not (spec
	// 2026-12-19-checklist-polish-design.md, decision 1).
	struct pending_commit
	{
		int                      added{0};
		std::vector<std::string> refusals; // one sentence per checklist whose items stayed pending
		// The task was archived, deleted or locked for review since it was
		// drawn: nothing more is written, the panel is read-only, and `lost`
		// holds the words of the items that went with that ("These items
		// weren't added: …"), for the save bar to keep in its note.
		std::optional<checklist_error> closed;
		std::string                    lost;
	};

	// A task's checklists on the task page and in the quick look, under the
	// description: section#task-checklists, its heading "Checklists" and
	// summary, then a block per checklist (its heading and "3 of 8", its
	// items, each a box drawn as a box with who ticked it, and the add row).
	//
	// Every action but adding an item writes at once through task_db's
	// checklist writes, never the task's version, and the section is
	// data-dirty-ignore, so typing here never makes the task form dirty.
	// An item added in "Add an item" is pending instead (spec
	// 2026-12-19-checklist-polish-design.md, decision 1): drawn at the end of
	// its checklist with a "Not saved" tag and a Remove, held by the panel,
	// and written only by the task's Save changes, which asks the panel
	// through the hand-off below (pending_count, pending_changed,
	// commit_pending, discard_pending); the editor makes its form dirty for
	// them (ui::mark_changed). Every press re-checks the sign-in and
	// re-derives edit_details (permissions_for over the settings now);
	// without it the panel is redrawn read-only. Every redraw of a row, a
	// block or the list draws a new container (Wt cannot create a button in
	// an Ajax update otherwise), and keeps what was typed: the add fields'
	// text and an open edit, reopened over its row when the item survives,
	// else handed to its checklist's add field.
	//
	// A review task draws nothing (no id at all); a task with no checklist is
	// drawn hidden unless the viewer may add one, and shown by a tick once a
	// checklist is added elsewhere.
	class checklist_panel: public Wt::WContainerWidget
	{
	public:
		checklist_panel(task_db& db, long long task_id, permissions viewer_permissions, checklist_panel_deps deps);

		// A tick (spec 2026-12-15-dynamic-updates-design.md): brings what is
		// drawn up to the database in place. See the .cpp.
		void live_update(const ui::live_facts& facts);

		bool has_draft() const; // an add field not blank, an open edit or rename differing from what it opened with
		Wt::Signal<>& settled()
		{
			return m_settled;
		} // after every press that wrote or was refused, never after a sign-out

		// ── Pending items: the hand-off to the task editor's Save ─────────
		// How many items are added and not yet written, over every checklist.
		std::size_t pending_count() const;
		// Their words by checklist id, in the order they were added.
		std::map<long long, std::vector<std::string>> pending_by_checklist() const;
		// After every change to the pending items (added, removed, written,
		// discarded, or dropped by a redraw that found their checklist gone
		// or the panel read-only).
		Wt::Signal<>& pending_changed() { return m_pending_changed; }
		// Revert changes…: every pending item goes, nothing said.
		void discard_pending();
		// Save changes, after the task's own fields: each checklist's pending
		// items in one task_db::add_items (its own write, never the task's
		// version). A checklist written is redrawn without them; one refused
		// keeps them pending and gives its sentence; a task archived, deleted
		// or locked since turns the panel read-only (`closed`). Nothing is
		// said here: the editor says it in the save bar's summary.
		pending_commit commit_pending();

		// test seams: press what a person presses, by item or checklist id
		void type_new_item_for_test(long long checklist_id, const std::string& text);
		void add_item_for_test(long long checklist_id);
		void tick_for_test(long long item_id, bool ticked);
		void open_edit_for_test(long long item_id);
		void type_edit_for_test(long long item_id, const std::string& text);
		void save_edit_for_test(long long item_id);
		void delete_item_for_test(long long item_id);
		void move_item_for_test(long long item_id, int step); // -1 Move up, +1 Move down
		void open_add_checklist_for_test();
		void type_checklist_name_for_test(const std::string& name);
		void add_checklist_for_test();
		void open_menu_for_test(long long checklist_id); // presses the checklist's "⋯"
		// Opens Rename… from the menu when it is not open, types `name` and presses Save.
		void rename_for_test(long long checklist_id, const std::string& name);
		void move_checklist_for_test(long long checklist_id, int step); // the menu's Move up (-1) or down (+1)
		// The menu item, then the question's action (the popup's, else in place).
		void uncheck_all_for_test(long long checklist_id);
		void delete_checklist_for_test(long long checklist_id);
		// Without scripts: Save ticks pressed; a box set as a plain post sets
		// it, without its changed().
		void save_ticks_for_test(long long checklist_id);
		// A drop as checklist_drop_bridge reports it.
		void drop_for_test(const std::string& checklist_id, const std::string& item_id, int index,
		                   const std::string& build);
		void set_box_for_test(long long item_id, bool ticked);
		// A pending item's Remove, by the n of its id (checklist-pending-<n>).
		void           remove_pending_for_test(int n);
		bool           menu_outside_armed_for_test() const { return m_menu_outside->armed(); }
		Wt::JSignal<>& menu_outside_press_for_test() { return m_menu_outside->pressed(); }
		std::string    summary_text() const;
		std::string    new_item_text_for_test(long long checklist_id) const;
		// The id the last press focused in place (ui::focus_in_place), or empty.
		const std::string&     focus_target_for_test() const { return m_focus_target; }
		checklist_drop_bridge* drop_bridge_for_test() const { return m_drop_bridge; }

	private:
		// One item's row as drawn.
		struct row
		{
			Wt::WContainerWidget* li{nullptr};
			ui::form_checkbox*    box{nullptr};
			Wt::WText*            by{nullptr};
		};

		// One checklist's block as drawn.
		struct block
		{
			Wt::WContainerWidget*    container{nullptr};
			Wt::WContainerWidget*    header{nullptr};
			Wt::WContainerWidget*    items{nullptr}; // the <ul>
			Wt::WContainerWidget*    add_label{nullptr};
			Wt::WPushButton*         add_button{nullptr};
			Wt::WText*               count{nullptr};
			Wt::WTextArea*           add_field{nullptr};
			Wt::WPushButton*         more{nullptr}; // the "⋯", with scripts only
			Wt::WContainerWidget*    more_wrap{nullptr};
			Wt::WContainerWidget*    menu{nullptr};
			Wt::WWidget*             uncheck_item{nullptr}; // shown while an item is ticked
			checklist_entry          drawn;
			std::map<long long, row> rows;
			// Each item's state as stored when the block was drawn: Save ticks
			// (without scripts) writes only the boxes that differ from it.
			std::map<long long, bool> drawn_ticks;
			// The pending items' rows, by n, after the stored ones.
			std::map<int, Wt::WContainerWidget*> pending_rows;
		};

		// An item added and not yet written (decision 1): its words, checked
		// by checklist_item_from, and the n of its ids.
		struct pending_item
		{
			int         n{0};
			std::string text;
		};

		// The item whose words are being edited.
		struct open_edit
		{
			long long   item_id{0};
			long long   checklist_id{0};
			std::string opened_with; // the item's text when the field was opened
			// The next redraw takes the item's text as it is now: set by Save's
			// own stale refusal, never by any other redraw.
			bool           adopt_fresh{false};
			Wt::WLineEdit* field{nullptr};
		};

		// A checklist's name being changed, in place of its heading.
		struct rename_state
		{
			long long   checklist_id{0};
			std::string drawn_name; // the name the field was opened over
			std::string text;       // what was typed, kept across redraws
			// The next redraw takes the name as it is now: set by Save's own
			// stale refusal only.
			bool           adopt_fresh{false};
			Wt::WLineEdit* field{nullptr};
		};

		// A question asked in place (no confirm popup): Uncheck all or Delete.
		enum class question_kind
		{
			uncheck_all,
			delete_checklist
		};
		struct inline_question
		{
			long long     checklist_id{0};
			question_kind kind{question_kind::uncheck_all};
		};

		task_db&             m_db;
		long long            m_task_id{0};
		permissions          m_permissions;
		checklist_panel_deps m_deps;
		// edit_details, the task not archived and not a review task; turned
		// off for good by a press that found edit_details gone.
		bool                       m_editable{false};
		bool                       m_drawn{false};
		status_region              m_status;
		Wt::WContainerWidget*      m_list{nullptr};
		std::map<long long, block> m_blocks;
		std::vector<long long>     m_order; // the checklists' ids as drawn
		Wt::WWidget*               m_heading{nullptr};
		// "+ Add checklist", or its name field: the list's last child.
		Wt::WContainerWidget*          m_add_area{nullptr};
		bool                           m_add_open{false};
		std::string                    m_add_text;
		Wt::WLineEdit*                 m_add_field{nullptr};
		std::optional<rename_state>    m_rename;
		std::optional<inline_question> m_inline;
		// The checklist a question in the screen's popup was last asked about
		// (Uncheck all, Delete checklist): a tick leaves it alone while the
		// popup asks it.
		long long m_asked{0};
		// The checklist whose "⋯" menu is open; one at a time.
		std::optional<long long> m_menu_open;
		// Its JSignal's owner is a child with no fixed id (see the drop
		// bridge): a retired quick look's panel, alive beside the new one,
		// shares the id "task-checklists", and the application keeps the
		// first signal exposed under "<owner id>.<name>".
		std::unique_ptr<ui::outside_press> m_menu_outside;
		checklist_drop_bridge*             m_drop_bridge{nullptr};
		std::optional<open_edit>           m_edit;
		Wt::Signal<>                       m_settled;
		std::string                        m_focus_target;
		// What a redraw did with an edit's words whose item went, said with
		// the press's own sentence (status_region's note), then emptied.
		std::string m_moved_note;
		// Without scripts: a box the person changed and has not saved, by
		// item, as its last post left it. Wt posts every box on the page with
		// any press, so a redraw for another press (Add, Rename, a move) draws
		// the box as posted rather than losing it, and writes nothing.
		// An entry for an item or checklist deleted elsewhere is inert: ids are
		// never reused, so no box is ever drawn from it.
		std::map<long long, bool> m_posted_ticks;
		// The pending items by checklist id, and the next n to give one
		// (never reused while the panel lives).
		std::map<long long, std::vector<pending_item>> m_pending;
		int                                            m_next_pending{1};
		Wt::Signal<>                                   m_pending_changed;

		void enableAjax() override;
		// The boxes' posted states that differ from what was drawn, into
		// m_posted_ticks (without scripts only): one checklist's, or every one.
		void capture_posted(std::optional<long long> only_checklist = std::nullopt);
		// A write that set every box of the checklist (Uncheck all, Delete):
		// its posted states are forgotten, so the redraw draws what is stored.
		void forget_posted(long long checklist_id);
		// Save ticks: the boxes that differ from what was drawn, in one write.
		void save_ticks(long long checklist_id);
		// The menu's actions as plain buttons in the header, without scripts.
		void draw_plain_actions(Wt::WContainerWidget* slot, long long checklist_id);
		// The checklist's "⋯" when it is drawn, else the plain button `suffix`.
		std::string actions_focus(long long checklist_id, std::string_view suffix) const;

		// The whole list, in a new container, from the database now; typing kept.
		void draw_list();
		// One checklist's block, in a new container in the old one's place;
		// typing kept. `add_text`, when given, is the add field's text instead
		// of what it holds. Answers false when the checklist is gone (its
		// block removed).
		bool redraw_checklist(long long checklist_id, const std::optional<std::string>& add_text = std::nullopt);
		std::unique_ptr<Wt::WContainerWidget> make_block(const checklist_entry& c, const std::string& add_text,
		                                                 const std::optional<std::string>& edit_text);
		// The header (heading or open rename, count, "⋯"), into `header`.
		void fill_header(block& b, Wt::WContainerWidget* header, const checklist_entry& c);
		void draw_row(block& b, Wt::WContainerWidget* list, const checklist_item_entry& item, std::size_t index,
		              const std::optional<std::string>& edit_text);
		// An item's row, not yet placed (draw_row places it at the list's end).
		std::unique_ptr<Wt::WContainerWidget> make_row(block& b, const checklist_item_entry& item, std::size_t index,
		                                               const std::optional<std::string>& edit_text);
		void        draw_item_words(row& r, const checklist_item_entry& item, std::size_t index, std::size_t count);
		void        draw_item_edit(row& r, const checklist_item_entry& item, const std::string& text);
		void        set_count(block& b);
		std::string by_text(const checklist_item_entry& item) const;

		// The re-check every press runs first: nullopt (and nothing else done)
		// when the sign-in ended; false, said and redrawn read-only, when
		// edit_details has gone.
		std::optional<bool> may_write();
		// A store refusal: said, and the checklist redrawn on stale; read-only
		// for archived, review_locked and not_found.
		void refused(checklist_error e, long long checklist_id, std::size_t room = 0);

		void tick(long long item_id, bool ticked);
		// "Add an item": checked, then pending (never written here).
		void add_items(long long checklist_id);
		// A pending item's row, not yet placed.
		std::unique_ptr<Wt::WContainerWidget> make_pending_row(block& b, long long checklist_id,
		                                                       const pending_item& item);
		void                                  remove_pending(long long checklist_id, int n);
		// The checklist's pending items dropped, said by the caller (a redraw
		// that found it gone says note_deleted_typing; the panel's own Delete
		// checklist asked about them first): answers whether any were dropped.
		bool drop_pending(long long checklist_id);
		void open_edit_on(long long item_id);
		void cancel_edit();
		void save_edit();
		void delete_item(long long item_id);
		void move_item(long long item_id, int step);
		// Move up / Move down (`step`) and a drop (no step) alike: the re-check,
		// task_db::move_item over the list as drawn, the redraw, the focus and
		// the toast. A drop's stale refusal says list_order's sentence and
		// refocuses the grip; any other refusal goes to refused().
		void move_item_to(long long item_id, long long checklist_id, std::size_t to,
		                  const std::vector<long long>& drawn, std::optional<int> step);
		// A drop as the bridge reports it: unknown ids or an unreadable build
		// are ignored without a word, a drop back in place does nothing.
		void drop_item(const std::string& checklist_id, const std::string& item_id, int index,
		               const std::string& build);

		// A tick's (live_update) parts. The checklist is left as it is while
		// its "⋯" menu is open or the screen's popup asks about it (and in
		// place, without scripts, while its question is drawn).
		bool live_held(long long checklist_id) const;
		// Whether the checklist's block holds typing (its add field, an open
		// edit or rename in it): such a block gone elsewhere stays drawn until
		// a press of its own finds it gone.
		bool holds_typing(long long checklist_id) const;
		// One checklist brought up to `fresh` in place: the header redrawn when
		// its name or place changed (never under an open rename), each row
		// that differs redrawn (never the one being edited), a tick set in
		// place. Answers whether a redrawn or removed element held `focused`.
		bool live_block(block& b, const checklist_entry& fresh, bool place_changed, const std::string& focused);
		// Hidden while there is no checklist and the viewer may add none.
		void update_hidden();
		// The checklists turned read-only (archived since, or edit_details gone).
		void live_read_only(const std::string& focused);

		// The add area, in a new container at the list's end.
		void draw_add_area();
		void draw_rename(Wt::WContainerWidget* header, const checklist_entry& c);
		void draw_menu(Wt::WContainerWidget* slot, long long checklist_id);
		void draw_question(Wt::WContainerWidget* container, const checklist_entry& c, question_kind kind);
		// The typed name fields' text into m_add_text and m_rename->text.
		void capture_names(std::optional<long long> only_checklist = std::nullopt);
		// A name's refusal on its field (its -error element) and in the summary.
		void refuse_name(const std::string& field_id, checklist_error e);

		void open_add_checklist();
		void cancel_add_checklist();
		void add_checklist();
		void toggle_menu(long long checklist_id);
		void close_menu();
		void open_rename(long long checklist_id);
		void cancel_rename();
		void save_rename();
		void move_checklist(long long checklist_id, int step);
		void ask(long long checklist_id, question_kind kind);
		void uncheck_all(long long checklist_id);
		// Uncheck all's or Delete's refusal: a question drawn in place is
		// taken away whatever the refusal, then refused() and the focus.
		void refused_in_question(checklist_error e, long long checklist_id, bool asked_in_place);
		// A question's answer that was refused: the popup's close focuses the
		// summary (or the section's heading), since the opener may be gone.
		void             focus_after_question();
		void             delete_checklist(long long checklist_id);
		ui::confirmation question_for(const checklist_entry& c, question_kind kind);

		// What an open edit's field holds now.
		std::optional<std::string> typed_edit() const;
		// ui::focus_in_place on `id`, remembered for the test seam.
		void focus(const std::string& id);
		// `id` when it is on the page, else the checklist's add field, its
		// heading, or the section's heading.
		void        focus_or_fallback(const std::string& id, long long checklist_id);
		bool        has_id(const std::string& id) const;
		static bool find_id(const Wt::WWidget& root, const std::string& id);
		// An edit's words, whose item went, into `add_text` (after what it
		// holds), with m_moved_note saying so.
		void move_edit_words(std::string& add_text, const std::optional<std::string>& edit_text);
		// A redraw found a checklist gone whose block held typing (its add
		// field, or an edit in it): m_moved_note says the text was not added.
		void note_deleted_typing();
		// The panel turned read-only while items were pending: their words go
		// into m_moved_note ("These items weren't added: …"), never silently.
		void note_lost_pending(const std::vector<std::string>& texts);
		void add_moved_note(std::string_view sentence);
		// A press that redrew and has nothing else to say says m_moved_note
		// now, alone in the note, so it is never left for a later press.
		void                        say_moved_note();
		bool                        has_draft_in_edit() const;
		const checklist_item_entry* drawn_item(long long item_id, long long* checklist_id = nullptr) const;
	};
} // namespace tasks
