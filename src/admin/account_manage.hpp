#pragma once

#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WText.h>

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "widgets/live_screen.hpp"
#include "widgets/status_region.hpp"

namespace attendance
{
	class attendance_db;
}

namespace ui
{
	class confirm_popup;
	class modal_dialog;
	struct confirmation;
} // namespace ui

namespace admin
{
	// What every account screen says when the account it is acting on has
	// gone (someone else deleted it while this one was open).
	inline constexpr std::string_view account_gone = "That account no longer exists.";

	// What "Delete account…" does, word for word true to remove_user and its
	// hooks: the user row, its sign-in (sessions, claim and verification
	// tokens), its task assignments (tasks::purge_assignments_on) and its
	// attendance record (attendance_db::purge_user). Nothing is kept.
	inline constexpr std::string_view delete_account_sentence =
	  "Removes the account, its sign-in, its task assignments and its attendance record.";

	// What the Manage and Create bodies need: the stores and the viewer.
	// Held by value; the references inside outlive every session (main.cpp
	// and northtown_app own them).
	struct account_deps
	{
		auth::user_db&      users;
		auth::session_data& session;
		// The site's own absolute base, so a claim link is readable off the
		// screen and scannable off a phone (see add_claim_link).
		std::string site_url;
		// The store the number field writes to. Null shows no number field,
		// as does a viewer without edit_attendance.
		attendance::attendance_db* attendance{nullptr};
		display::date_format       formats{};
		// For "link created <date>": the team's zone, UTC when null.
		const std::chrono::time_zone* zone{nullptr};
		// render_context's on_signed_out, for the sign-in re-check every
		// write here runs first (revocation.hpp). Empty in tests that do not
		// ask: the re-check still runs, nothing navigates.
		std::function<void()> on_signed_out{};
		// Whether Google sign-in is on (render_context::google): a stored
		// link reads "Google (off)" while it is not.
		bool google_on{false};
	};

	// Manage's "Signs in with": "Password", "Google", "Password, Google" or
	// "Not set up", a Google link marked "(off)" while Google is off.
	std::string signs_in_with_text(const auth::user_entry& user, bool google_on);

	// Popup: inside /admin/accounts' one dialog, which carries the heading.
	// Page: /admin/accounts/<id> and /admin/accounts/new without JavaScript,
	// which draws its own <h2> and a way back.
	enum class account_mode
	{
		popup,
		page,
	};

	// The Set up column: "Yes" once the account can sign in; otherwise "Not yet: link created
	// <date>", the date of its latest claim link (created or re-issued) in
	// the reader's format, or "Not yet" when no link was ever recorded.
	std::string set_up_text(auth::user_db& users, const auth::user_entry& user, const display::date_format& formats,
	                        const std::chrono::time_zone* zone);

	// The name a person is shown by: the display name, or the username when
	// the display name is blank.
	std::string account_name(const auth::user_entry& user);

	// The Manage body for one account, shared by the popup and
	// /admin/accounts/<id>: role, attendance number, the attendance-editing
	// grant, the attendance record link, a new claim link with its QR, and
	// Delete account… set apart at the bottom.
	//
	// Every rule here is the one the account list on /members enforced
	// (moved, not rewritten), and user_db enforces each again on every
	// press: a control this hides is a courtesy, not a boundary.
	class account_manage: public Wt::WContainerWidget
	{
	public:
		struct hooks
		{
			// After any action that may have changed the account: the
			// screen refreshes its table and marks its popup clean.
			std::function<void()> changed;
			// Popup only: the account no longer exists. The screen closes
			// the popup and says so. A page says so itself.
			std::function<void()> gone;
			// Popup only: the account was deleted, with the sentence to
			// announce. A page says so itself.
			std::function<void(const std::string&)> deleted;
			// Popup only: the dialog's heading for what the body now shows.
			std::function<void(const std::string&)> retitle;
			// Popup only: the screen's confirmation popup, built with the
			// screen (a <dialog> cannot be made in the Ajax update that
			// builds this body). "New claim link…" and "Delete account…" ask
			// in it, over Manage. Null: they ask in place of the sections, as
			// a page does.
			ui::confirm_popup* confirm{nullptr};
			// Popup only: the screen's display-name popup, built with the
			// screen for the same reason. "Change…" opens the name form in
			// it, stacked over Manage. Null: no Change… (every screen gives
			// one; a page asks on a page of its own).
			ui::modal_dialog* name_dialog{nullptr};
		};

		account_manage(account_deps deps, long long user_id, account_mode mode, hooks on);
		// No hooks (a page, or a test).
		account_manage(account_deps deps, long long user_id, account_mode mode);

		// False when the account did not exist at construction.
		bool found() const { return m_found; }

		// "Delete this account?", asking for the username: in the screen's
		// confirmation popup over Manage, or in place of the sections on a
		// page (/admin/accounts/<id>/delete).
		void show_delete_confirm();
		// Before a new claim link for an account already set up: what the
		// link can do, and who to, asked as show_delete_confirm asks. Not set
		// up, or one's own account, it shows the sections instead; it never
		// mints by itself.
		void show_claim_confirm();
		// The display name's form (ui::name_form, ids `manage-name-*`): in the
		// screen's name popup over Manage, or in place of the sections on a
		// page (/admin/accounts/<id>/name). On one's own account, which My
		// account renames, it shows the sections instead.
		void show_name_form();

		// The delete itself, as both forms' confirmation calls it with what
		// was typed. Re-checks the sign-in, then that `typed` is the
		// account's username (ui::typed_matches), refusing with "Type
		// <username> to confirm." and deleting nothing when it is not.
		void perform_delete(const std::string& typed);

		long long user_id() const { return m_user_id; }

		// A tick reached the open popup (spec 2026-12-15-dynamic-updates-design.md,
		// "Accounts, updating in place"), with what the browser said (`facts`):
		// when anything Manage shows has changed since it was drawn, every part
		// that holds no typing is drawn again as the account is now (the facts,
		// Signs in with, Set up, the name and its history, the permission
		// switches as the role now allows, Change role's value, the attendance
		// number's presence and value, the claim-link offer). A part holding
		// typing is left exactly as it is: Change role moved but not saved, the
		// attendance number typed or focused. The focus stays on the same
		// control by id, else goes to the popup's heading. An account deleted
		// says "This account was deleted." with Close, once. Nothing at all
		// while a question or the name form is asked over Manage: it is drawn
		// at the first tick after. Popup only; a page has no ticks. Nobody
		// pressed, so it says nothing and calls no hook.
		void live_update(const ui::live_facts& facts);

		// Test seam: where the last tick sent the focus ("" for nowhere).
		const std::string& live_focus_target() const { return m_live_focus; }

		// Whether a tick must reach this Manage although the list has nothing
		// new: it waited beneath a question, or holds a part drawn from an
		// older account (Change role moved, the number typed or focused).
		bool live_pending() const { return m_live_waited || m_held_stale; }

		status_region& status() { return m_status; }

		// Test seam: run once by the constructor straight after it reads the
		// account, standing in for another admin deleting it at that moment.
		static inline std::function<void()> after_read_for_test;

	private:
		// False when the account has gone, after account_vanished (which may
		// have destroyed this widget: the caller returns at once).
		bool build();
		// The sections for an entry already read; never reads it again, so
		// it never finds the account gone.
		void build_from(const auth::user_entry& entry);
		// build_from, leaving the role's row and the number's row in the page
		// as they are when asked (a tick with typing in them).
		void build_keeping(const auth::user_entry& entry, bool keep_role, bool keep_number);
		// Empties the body and forgets what was drawn in it.
		void clear_body();
		// Everything a build draws, as one string (live_update's comparison).
		std::string print_of(const auth::user_entry& user);
		// "This account was deleted." with Close, in place of the sections.
		void show_deleted();
		void build_header(const auth::user_entry& user);
		// "Display name": the name, and Change… for a manage_users holder on
		// any account but their own.
		void build_name(Wt::WContainerWidget* parent, const auth::user_entry& user);
		// "Signs in with": signs_in_with_text, with no action.
		void build_signs_in(Wt::WContainerWidget* parent, const auth::user_entry& user);
		// "Name history" under the grid, newest first, for a manage_users
		// holder; "No changes." with none.
		void build_name_history(Wt::WContainerWidget* parent, const auth::user_entry& user);
		// After the name form saved: says so, rebuilds the sections and, in
		// the popup, closes it with focus on the new Change….
		void name_saved(const std::string& stored);
		// After the name form refused: an account gone meanwhile closes the
		// name popup and is handed on as account_vanished; any other refusal
		// stays in the form.
		void name_refused();
		void build_role(Wt::WContainerWidget* parent, const auth::user_entry& user);
		void build_number(Wt::WContainerWidget* parent, const auth::user_entry& user);
		void build_grant(Wt::WContainerWidget* parent, const auth::user_entry& user);
		void build_content_grants(Wt::WContainerWidget* parent, const auth::user_entry& user);
		// "Allow changing their own name" (any account but the viewer's own)
		// and "Allow creating, assigning and archiving tasks" (a student or a
		// mentor), for a manage_users holder.
		void build_person_grants(Wt::WContainerWidget* parent, const auth::user_entry& user);
		void build_links(Wt::WContainerWidget* parent, const auth::user_entry& user);
		void build_delete(Wt::WContainerWidget* parent, const auth::user_entry& user);

		void change_role(int index);
		void save_number(const std::string& typed);
		// refresh(focus_id) after a saved number, its Save reading "Saved ✓".
		void refresh_saved_number(const std::string& focus_id);

		// The switch a scripted visitor pressed, else the button, by id.
		std::string grant_focus_id(const std::string& stem) const;

		void toggle_grant(bool granted);
		// The photo and drafting grants (drafts spec §1); `drafting` picks which.
		void toggle_content_grant(bool drafting, bool granted);
		void toggle_person_grant(bool tasks, bool granted);
		void mint_link();
		void perform_mint();
		// One confirmation, in the popup when there is one, else in place of
		// the sections; `opener_id` is the control that asked, where focus
		// returns and where a page's Cancel puts it.
		void ask(ui::confirmation c, const std::string& opener_id);
		// While the confirmation popup is open (a press inside it): where its
		// close puts focus, `target`, else the refusal's summary when one
		// is showing, else the opener as usual.
		void point_confirm_focus(Wt::WWidget* target);

		// Rebuilds the sections from the database after an action, puts
		// focus on `focus_id` when given (a success; a failure has already
		// focused its summary), and tells the screen.
		// False when the account is gone: this widget may no longer exist.
		bool refresh(const std::string& focus_id = {});
		// A grant press that was refused: rebuilds, then says `sentence`. When the
		// rebuilt screen still draws the pressed switch the sentence is an alert and
		// the focus stays on the switch; otherwise the summary takes the focus.
		void refuse_grant(const std::string& sentence, const std::string& stem);
		// The account is gone: the popup hands it to the screen (which
		// clears the popup, destroying this widget, so a caller touches no
		// member after it), a page says so in place.
		void account_vanished();

		account_deps m_deps;
		long long    m_user_id{0};
		account_mode m_mode;
		hooks        m_on;
		bool         m_found{false};
		std::string  m_label; // the username, for the messages
		// True for the build that follows a saved attendance number: Save
		// number then reads "Saved ✓" until the next change.
		bool                  m_number_saved{false};
		status_region         m_status;
		Wt::WText*            m_heading{nullptr}; // page mode only
		Wt::WContainerWidget* m_body{nullptr};
		// The one place a raw claim token is visible, and the one source of
		// both the link text and the QR beside it. Read on every build, so a
		// rebuild by another control keeps the link on screen; cleared by a
		// re-mint that failed, so a dead link never sits under a failure.
		// A fresh Manage (a new popup or page) starts without one.
		std::string m_last_claim_path;
		// The claim path whose use was last said as a toast: "This link has
		// been used." is a toast once per link, then static text beside it.
		std::string m_claim_used_told;

		// What the last build drew, for live_update: the account's facts as one
		// string (drawn_print), and the two parts that can hold typing with the
		// value each was drawn with. Null when not drawn.
		std::string           m_drawn_print;
		Wt::WContainerWidget* m_controls{nullptr};
		Wt::WWidget*          m_role_row{nullptr};
		Wt::WComboBox*        m_role_picker{nullptr};
		int                   m_role_drawn{-1};
		Wt::WWidget*          m_number_row{nullptr};
		Wt::WLineEdit*        m_number_edit{nullptr};
		std::string           m_number_drawn;
		std::string           m_live_focus;
		// live_pending(): a tick skipped beneath a question, and a part kept
		// by the last build.
		bool m_live_waited{false};
		bool m_held_stale{false};
	};

	// The create form, shared by the popup and /admin/accounts/new. The
	// claim link and QR it produces show beneath it, in the same popup or
	// page.
	class account_create: public Wt::WContainerWidget
	{
	public:
		// `manage` (the popup's) opens Manage for the account just created;
		// the page links to /admin/accounts/<id> instead.
		account_create(account_deps deps, account_mode mode, std::function<void()> created = {},
		               std::function<void(long long)> manage = {});

		status_region& status() { return m_status; }

	private:
		void build();
		void build_form();
		void build_result();
		void submit();

		// What was just created, shown in place of the form.
		struct made_account
		{
			long long   id{0};
			std::string username;
			std::string display_name;
			auth::role  role{auth::role::student};
		};

		account_deps                   m_deps;
		account_mode                   m_mode;
		std::function<void()>          m_created;
		std::function<void(long long)> m_manage;
		std::optional<made_account>    m_made;
		status_region                  m_status;
		Wt::WContainerWidget*          m_body{nullptr};
		form_field                     m_username;
		form_field                     m_display_name;
		form_field                     m_role;
		std::string                    m_last_claim_path;
	};

	// The claim link as text a coach reads aloud, and the QR a phone scans,
	// both from one URL. Text first: it is the accessible path.
	void add_claim_link(Wt::WContainerWidget* parent, const std::string& claim_url);
} // namespace admin
