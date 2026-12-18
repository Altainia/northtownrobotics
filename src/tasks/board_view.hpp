#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WAnchor.h>
#include <Wt/WDateTime.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "auth/capability.hpp"
#include "display/date_format.hpp"
#include "tasks/board_diff.hpp"
#include "tasks/permissions.hpp"
#include "tasks/quick_look.hpp"
#include "tasks/task_db.hpp"
#include "tasks/task_search.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/live_screen.hpp"
#include "widgets/outside_press.hpp"
#include "widgets/status_region.hpp"

namespace auth
{
	class user_db;
}

namespace ui
{
	class confirm_popup;
	class modal_dialog;
}

namespace tasks
{
	class new_task_form;
	class task_editor;

	// ── What a card says besides its title (pure; no Wt widgets) ─────────

	struct task_card_meta
	{
		// "Due Dec 4"; "Overdue · Nov 23" when the end date is past and the
		// task is not done; "Finished Nov 18" in Done, from its last move
		// into Done. Empty when there is nothing to say.
		std::string due;
		bool        overdue{false};
		// Up to three people's initials (ui::initials_of), in assignment order;
		// empty for a name with no letter, drawn as the person icon; a removed
		// account shows none. `more` is how many further people there are.
		std::vector<std::string> initials;
		int                      more{0};
		// The words the initials stand for, which is what a screen reader
		// gets: "Assigned to Ava Quill and Dev Pell". Empty for nobody.
		std::string assigned_to;
	};

	// `assignee_names` is each assignee's display name in stored order,
	// nullopt for one that no longer resolves. `finished` is the local day of
	// the task's last move into Done, if any. The year is named only when it
	// is not `today`'s.
	task_card_meta card_meta_for(const task_entry& task, std::chrono::year_month_day today,
	                             std::optional<std::chrono::year_month_day>     finished,
	                             const std::vector<std::optional<std::string>>& assignee_names,
	                             const display::date_format&                    formats);

	// How the board is shown; every member has a default.
	struct board_options
	{
		board_filter         filter{};
		display::date_format formats{};
		// The team's zone, for which day "today" and a finish time fall on;
		// nullptr reads both in UTC.
		const std::chrono::time_zone* zone{nullptr};
		// A test's "today"; unset, it is today in `zone`.
		std::optional<std::chrono::year_month_day> today;
		// Where "+ New task" goes: the shell's heading row, opposite the
		// heading. Unset, the board puts it at its own top.
		Wt::WContainerWidget* header_actions{nullptr};
		// The page's <h1>: where the focus goes when the control that held it
		// is gone and nothing stands in for it. Unset, the board's summary.
		Wt::WWidget* heading{nullptr};
		// For the quick look's task editor, as the task page passes them:
		// where attachments are stored, and which host is "ours".
		std::filesystem::path media_dir;
		std::string           site_url;
		// Run each time the quick look opens on a task, after it has marked
		// the viewer's notifications on that task read — even when there were
		// none, so a count that drifted is put right. Not for an archived or
		// vanished task, which does not open. The tasks screen hands it the
		// bell's refresh.
		std::function<void()> on_viewed;
	};

	// Where a move came from. A menu press focuses with setFocus (which
	// scrolls: the pressed control is gone and the page has been looked at);
	// a drag must not move the page, so it focuses in place.
	enum class move_origin
	{
		menu,
		drag
	};

	// The board's search box. Without JavaScript, Enter in it submits the
	// page's form through the form's first submit button (the header's mail
	// or bell toggle, never the board's own), so the box tells the board
	// what every post brings: `posted` gets the posted text as Wt reads it,
	// before the pressed button's handler runs.
	class search_box: public Wt::WLineEdit
	{
	public:
		using Wt::WLineEdit::WLineEdit;
		std::function<void(const std::string&)> posted;
		void                                    setFormData(const FormData& form_data) override;
	};

	// The board updates in place on a tick (ui::live_screen; spec
	// 2026-12-15-dynamic-updates-design.md, "The board, updating in place").
	class board_view: public Wt::WContainerWidget, public ui::live_screen
	{
	public:
		// Write-time re-derivation of permissions (perform_move, and the
		// new-task form) asks `check` for the capabilities the account holds
		// at the press, and re-reads the settings; `viewer_capabilities` is
		// what the screen was drawn for. ui::actor_check's call-site rule
		// applies to every press that writes or opens a form built from the
		// server's data.
		board_view(task_db& db, auth::user_db& users, permissions viewer_permissions,
		           auth::capability_set viewer_capabilities, ui::actor_check check, long long viewer_id,
		           board_options options = {});

		// A tick: when the board revision (or the day) moved since this board
		// drew, the cards that differ from a fresh load under the board's own
		// filter are redrawn where they are (diff_board), tinted for about
		// two seconds, the column counts follow, and a focused card's control
		// follows it (its column's heading when it left the board), with the
		// one sentence that says so. Waits, changing nothing, while a "⋯"
		// menu is open or the New task popup holds typing; the next tick
		// after the wait redraws. Assumes the permissions it drew with:
		// northtown_app navigates when the board's own grants change.
		void live_update() override;

		// ── Test seams ────────────────────────────────────────────────────
		// These exist because the behaviours they expose — what was announced,
		// and where focus went — have no other observable form. A rendered
		// HTML string cannot show that setFocus() was called on the right
		// widget, and that is the assertion this widget most needs.
		void        move_for_test(long long task_id, status destination);
		std::string focus_target_id() const;
		std::string move_button_id_for(long long task_id) const;
		std::string card_title_id_for(long long task_id) const;
		std::string column_heading_id_for(status column) const;
		// As pressing "+ New task" (nullopt) or a column's "+ Add".
		void open_new_task_for_test(std::optional<status> column) { open_new_task(column); }
		bool dialog_open_for_test() const;
		// The "⋯" menu: whether it is open, and the press outside it that
		// the browser would report (a test stands in for the browser).
		bool           move_menu_open_for_test(long long task_id) const;
		Wt::JSignal<>& move_outside_press_for_test() { return m_move_outside.pressed(); }
		bool           move_outside_armed_for_test() const { return m_move_outside.armed(); }
		new_task_form* new_task_form_for_test() const { return m_form; }
		// As the browser's drop signal (card id and column, both strings).
		void        drop_for_test(const std::string& task_id, const std::string& status) { on_drop(task_id, status); }
		std::string focus_elsewhere_id_for_test() const { return focus_elsewhere().id(); }
		// As a plain click on a card's title.
		void open_quick_look_for_test(long long task_id) { open_quick_look(task_id); }
		// The open quick look's editor; null when none is showing.
		task_editor* quick_look_for_test() const { return m_quick_look->editor(); }
		std::string  dialog_title_for_test() const;
		// As the browser's close (Escape, Close, an outside click).
		void close_dialog_for_test();
		// The search box: typing `typed` (each keystroke's textInput), and
		// Enter; what #board-search-status says; a filter chip's href by its
		// label; and the last no-JavaScript Search's redirect.
		void        search_typed_for_test(const std::string& typed);
		void        search_entered_for_test();
		std::string search_status_for_test() const;
		std::string chip_href_for_test(const std::string& label) const;
		std::string redirected_for_test() const { return m_redirected; }

	private:
		task_db&       m_db;
		auth::user_db& m_users;
		permissions    m_permissions;
		// Adopted from m_check at each press, so the New task form is drawn
		// for the account as it now stands.
		auth::capability_set m_viewer_capabilities{0};
		ui::actor_check      m_check;
		long long            m_viewer_id{0};
		board_options        m_options;
		// The search in force: m_options.filter.query parsed, from the address
		// at construction and from the box after each keystroke.
		search_query m_query;
		// Each live task's checklist text, read with the board only while a
		// query is in force (matches() reads it); empty otherwise.
		std::map<long long, std::string> m_checklist_text;
		// The search box, its spoken count (#board-search-status), and the
		// filter chips, relinked as the query is typed so each keeps it.
		search_box* m_search{nullptr};
		Wt::WText*  m_search_status{nullptr};
		struct filter_chip
		{
			enum board_filter::who who;
			std::string            label;
			Wt::WAnchor*           link{nullptr};
		};
		std::vector<filter_chip> m_chips;
		// The last no-JavaScript redirect, Search's or Apply's (a test seam's
		// answer).
		std::string m_redirected;
		// A keystroke in the box: the board filtered in place, the chips
		// relinked; Enter or leaving the box: the address follows; without
		// scripts, Search: a redirect to the address.
		void search_typed();
		void write_address();
		void search_submitted();
		// Without scripts: a redirect to `to` with `typed`, the posted box
		// text, as its query (Search, Apply and search_posted).
		void redirect_plain(board_filter to, const std::string& typed);
		// Without scripts, a post whose box text differs from the search
		// drawn: a redirect to it (Enter, which presses some other button).
		void search_posted(const std::string& typed);
		// The filter as an address may hold it: the query left out when a
		// browser would rewrite it (tasks::query_is_addressable).
		board_filter addressable_filter() const;
		void         relink_chips();
		// Each column's "No matching tasks." and the spoken count, for what
		// `drawn` shows.
		void draw_search_marks(const std::vector<drawn_card>& drawn);

		// The board's announcements: a move, a refusal, a create.
		status_region                         m_status;
		Wt::WContainerWidget*                 m_no_match{nullptr};
		Wt::WContainerWidget*                 m_columns{nullptr};
		std::string                           m_focus_target_id;
		Wt::JSignal<std::string, std::string> m_drop{this, "boardDrop"};
		// Every task as it stood at the last render, keyed by id. This is
		// what perform_move's version guard checks against — NOT a fresh
		// find_task() read taken at click time, which would always match the
		// database's current row and could never detect staleness at all.
		std::map<long long, task_entry> m_rendered;
		// Task id -> the DOM id of its Move button, rebuilt on every render so
		// focus can be restored to the moved card in its NEW column.
		std::map<long long, std::string> m_move_button_ids;
		// Task id -> the Move button's pointer itself, rebuilt alongside the
		// id map above. Wt's find()/findById() search objectName, not id —
		// there is no API to look a widget up by its DOM id — so the pointer
		// is what perform_move() actually calls setFocus() on.
		std::map<long long, Wt::WPushButton*> m_move_buttons;
		// Task id -> its "⋯" slot (the button and the menu, what a press
		// must land outside of) and the menu, rebuilt alongside the maps
		// above; and the one menu that is open, if any.
		struct move_menu
		{
			Wt::WContainerWidget* slot{nullptr};
			Wt::WContainerWidget* menu{nullptr};
		};
		std::map<long long, move_menu> m_move_menus;
		std::optional<long long>       m_open_move;
		// One listener for the whole board: only one menu is open at a time.
		ui::outside_press m_move_outside{this, "moveOutside", "ntMoveOutside"};
		void              open_move_menu(long long task_id);
		void              close_move_menu(bool focus_button);

		// Refreshed once per rebuild(), never per card: each is one or two
		// queries for the whole board, and asking per card would be hundreds.
		std::map<long long, std::vector<long long>> m_live_blockers;
		std::map<long long, int>                    m_holding_up;
		std::map<long long, checklist_total>        m_checklists;
		std::map<long long, Wt::WDateTime>          m_finished;
		// Display names by user id, nullopt for a removed account; filled as
		// cards ask, cleared per rebuild.
		std::map<long long, std::optional<std::string>> m_names;

		// The board's one popup, for New task and the quick look alike, built
		// once on the full render for every viewer and never again (a
		// <dialog> cannot be created in an Ajax update). Only its content is
		// refilled, per open.
		ui::modal_dialog* m_dialog{nullptr};
		// The quick look's confirmation popup (quick_look_deps::confirm).
		ui::confirm_popup* m_confirm{nullptr};
		status_region      m_dialog_status;
		new_task_form*     m_form{nullptr};
		// What opened the popup, so focus can go back to it — or to its
		// replacement, when it was a column's "+ Add" that rebuild() redrew.
		std::optional<status> m_opened_from;
		Wt::WWidget*          m_new_task_button{nullptr};
		// The "+ New task" slot itself, removed when a press finds the
		// viewer may no longer create tasks (it sits outside the columns,
		// which rebuild() redraws).
		Wt::WWidget*                       m_create_slot{nullptr};
		std::map<status, Wt::WPushButton*> m_add_buttons;

		// The quick look: a card's title, plainly clicked, opens its task's
		// editor (popup mode) in m_dialog (tasks::quick_look, below). Task id
		// -> its card's title, rebuilt with the cards, so focus returns to the
		// card in its new column.
		std::map<long long, Wt::WAnchor*> m_card_titles;
		// The review tasks drawn (data-locked="review"): after a refused drop
		// their title takes the focus, having no "⋯".
		std::set<long long> m_locked_cards;

		std::chrono::year_month_day                today() const;
		std::optional<std::chrono::year_month_day> local_day(const Wt::WDateTime& at) const;
		const std::optional<std::string>&          name_of(long long user_id);
		bool                                       matches(const task_entry& task) const;

		void build_create_control(Wt::WContainerWidget* parent);
		void build_filters();
		void rebuild();
		// Everything a card draws but its column and place, read once per
		// load; its fingerprint is what the live diff compares.
		struct card_face
		{
			std::string     title;
			std::string     type_name; // empty: no type drawn
			std::string     type_color;
			int             blockers{0};
			int             holding_up{0};
			checklist_total checklist{};
			task_card_meta  meta;
			bool            locked{false};
		};
		card_face          face_of(const task_entry& task, const std::map<long long, task_type_entry>& types);
		static std::string fingerprint_of(const card_face& face);
		// A fresh read of the board as its filter shows it: m_rendered,
		// the blockers, holding-up and finish maps, and each shown card's
		// face, with the revision read before any of it.
		struct board_load
		{
			std::int64_t                   revision{0};
			std::vector<task_entry>        shown;
			std::map<long long, card_face> faces;
		};
		board_load              read_board();
		std::vector<drawn_card> drawn_of(const board_load& loaded) const;

		void build_column(status column, const board_load& loaded);
		void build_add_control(Wt::WContainerWidget* section, status column);
		// Builds the card at `index` in `list` (at the end for -1).
		Wt::WContainerWidget* build_card(Wt::WContainerWidget* list, int index, const task_entry& task,
		                                 const card_face& face);
		void                  draw_no_match(bool none);
		std::string           m_no_match_words;
		// A card's checklist count ("☑ 3/8", span.card-checklist), held so a
		// tick sets it in place: its card-meta, the span (null at no item),
		// its words, what it goes before (the people group, else the due
		// date; null when neither), and what it shows.
		struct card_checklist
		{
			Wt::WContainerWidget* meta{nullptr};
			Wt::WContainerWidget* badge{nullptr};
			Wt::WText*            mark{nullptr};
			Wt::WWidget*          next{nullptr};
			checklist_total       drawn{};
		};
		std::map<long long, card_checklist> m_card_checklists;
		// Draws, updates or removes the card's count to show `total`; nothing
		// when it already does. Never tints the card.
		void set_card_checklist(long long task_id, const checklist_total& total);
		// Takes a card off the board and out of every map naming it.
		void forget_card(long long task_id);

		// What the live update compares with and finds: what this board drew
		// (each shown card, the revision and the day it drew them on), each
		// column's heading and list, each card's <li>, and which card each
		// focusable card control belongs to (the browser reports the focus by
		// id with the tick).
		enum class card_control
		{
			title,
			move,
			people
		};
		struct column_parts
		{
			Wt::WText*            heading{nullptr};
			Wt::WContainerWidget* list{nullptr};
			// "No matching tasks.", shown while a query is in force and the
			// column shows no card.
			Wt::WText* empty{nullptr};
		};
		std::vector<drawn_card>                                   m_drawn;
		std::int64_t                                              m_drawn_revision{0};
		std::optional<std::chrono::year_month_day>                m_drawn_day;
		bool                                                      m_no_match_shown{false};
		std::map<status, column_parts>                            m_column_parts;
		std::map<long long, Wt::WContainerWidget*>                m_card_items;
		std::map<std::string, std::pair<long long, card_control>> m_card_controls;
		std::map<long long, std::string>                          m_card_people;
		// The cards the last update tinted, and when: untinted by the first
		// tick after the tint has lasted.
		std::vector<long long>                m_tinted;
		std::chrono::steady_clock::time_point m_tinted_at;
		bool                                  live_waits() const;
		void                                  open_new_task(std::optional<status> column);
		// A press on "+ New task" or "+ Add" by someone who may no longer
		// create tasks: says so, and redraws the board without them.
		void refuse_create(const permissions& fresh);
		void open_quick_look(long long task_id);
		// Where focus goes when the control pressed is gone and no card
		// stands in for it: "+ New task", else the live region.
		const Wt::WWidget& focus_elsewhere() const;
		void               created(long long id, bool open);
		void               perform_move(long long task_id, status destination, move_origin origin = move_origin::menu);
		void               focus_after_drop(long long task_id, move_origin origin);
		// The browser's drop: window.ntrBoardDrop(taskId, status). Anything
		// that is not a card of this board and one of the four columns, or
		// that names the card's own column, is ignored without a word.
		void on_drop(const std::string& task_id, const std::string& status);
		void define_drop_function();
		void enableAjax() override;
		// The card's "⋯" and its menu, for a scripted visitor only (built
		// through ui::scripted_slot by build_card).
		void build_move_menu(Wt::WContainerWidget* slot, Wt::WContainerWidget* item, long long task_id,
		                     const std::string& task_title, status task_status);

		// The quick look over m_dialog, which it shares with New task. It
		// holds a closed quick look's editor, moved out of the dialog but not
		// yet destroyed: the close may be running inside the editor's own
		// handler (an archive calls popup_host::archived from its click), so
		// it is released at the next open, New task's, or with the board.
		// Last, so it goes before anything it might reach.
		std::unique_ptr<quick_look> m_quick_look;
	};
} // namespace tasks
