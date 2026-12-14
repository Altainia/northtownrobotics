#pragma once

#include <Wt/WWidget.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "auth/capability.hpp"
#include "display/date_format.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"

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
	class task_editor;

	// What the quick look's editor is drawn with, as the task page passes them.
	struct quick_look_deps
	{
		task_db&                      db;
		auth::user_db&                users;
		ui::actor_check               check;
		long long                     viewer_id{0};
		std::filesystem::path         media_dir;
		std::string                   site_url;
		display::date_format          formats{};
		const std::chrono::time_zone* zone{nullptr};
		// Run each time the quick look opens on a task, after it has marked
		// the viewer's notifications on that task read (even when there were
		// none, so a count that drifted is put right). Not for an archived or
		// vanished task, which does not open. May be empty.
		std::function<void()> on_viewed;
		// The host's confirmation popup, built with the host on its full
		// render: the editor's "Revert changes…" and a comment's Delete ask
		// in it, over the quick look. Null: no Revert, Delete asks in place.
		ui::confirm_popup* confirm{nullptr};
	};

	// The page the quick look sits over: the board, the timeline, or the
	// task attachments page.
	struct quick_look_host
	{
		// "board" | "timeline", for "<title> is no longer on the <where>."
		std::string_view where;
		// Optional: the words after the title in place of "is no longer on the
		// <where>." (the attachments page lists archived tasks, so it says
		// "is archived or was deleted."). Empty: the board's and timeline's.
		std::string_view gone{};
		// After a close, and when the task pressed has vanished: the page is
		// redrawn from the database.
		std::function<void()> redraw;
		// The task's title or name as the page now shows it (after redraw),
		// or null when the page no longer shows it.
		std::function<Wt::WWidget*(long long task_id)> link_for;
		// Where focus goes when there is no link to return to.
		std::function<const Wt::WWidget&()> fallback_focus;
		// A confirmation (a toast), and a refusal said in place (the task
		// pressed has vanished): the host's status_region announce / alert.
		std::function<void(const std::string&)> announce;
		std::function<void(const std::string&)> alert;
		// The re-check's result, at each open and close (the board adopts it
		// as the capabilities its New task form is drawn for).
		std::function<void(const auth::capability_set&)> held;
		// Optional: the title the page last drew for a task the database no
		// longer has, for the "no longer on" announcement; "That task"
		// without it, or when it answers nullopt.
		std::function<std::optional<std::string>(long long task_id)> known_title;
		// Optional: the DOM id focus was moved to in place, when a vanished
		// task did not open (the board's focus_target_id seam).
		std::function<void(const std::string&)> focused;
	};

	// A task's editor (editor_host::popup) in a host's ui::modal_dialog. The
	// dialog is the host's, built once on the full render (a <dialog> cannot
	// be created in an Ajax update) and possibly shared with other uses (the
	// board's New task): only its content is refilled, per open.
	//
	// Retire, never destroy: a close may run inside the editor's own archive
	// handler (popup_host::archived), so the closed editor is moved out of the
	// dialog and held until the next open, release_retired(), or this
	// object's destruction.
	class quick_look
	{
	public:
		quick_look(ui::modal_dialog& dialog, quick_look_deps deps, quick_look_host host);
		~quick_look();
		quick_look(const quick_look&)            = delete;
		quick_look& operator=(const quick_look&) = delete;

		// As a plain click on the task's name: re-checks the sign-in (nothing
		// at all on a signed-out answer), then opens the task, or, archived
		// or gone, redraws the host and says so.
		void open(long long task_id);
		// Releases the editor a closed quick look left. A host reusing the
		// dialog for something else calls it from a press of its own, never
		// from inside the editor.
		void release_retired();
		// The open quick look's editor; null when none is showing.
		task_editor* editor() const { return m_editor; }
		// The open task's title, following a save that renames it.
		const std::string& title() const { return m_title; }

		// The DOM id the last close sent focus to.
		const std::string& focus_returned_to_for_test() const { return m_returned_focus; }

	private:
		void closed(long long task_id, Wt::WWidget* holder);
		void return_focus_to(const Wt::WWidget& target);

		ui::modal_dialog&          m_dialog;
		quick_look_deps            m_deps;
		quick_look_host            m_host;
		task_editor*               m_editor{nullptr};
		std::string                m_title;
		std::optional<std::string> m_archived_title;
		std::string                m_returned_focus;
		// Last, so it goes before anything it might reach.
		std::unique_ptr<Wt::WWidget> m_retired;
	};
} // namespace tasks
