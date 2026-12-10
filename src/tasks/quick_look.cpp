#include "quick_look.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WFormWidget.h>

#include <utility>

#include "tasks/permissions.hpp"
#include "tasks/task_editor.hpp"
#include "widgets/focus.hpp"
#include "widgets/modal_dialog.hpp"

namespace tasks
{
	quick_look::quick_look(ui::modal_dialog& dialog, quick_look_deps deps, quick_look_host host):
	  m_dialog{dialog}, m_deps{std::move(deps)}, m_host{std::move(host)}
	{
	}

	quick_look::~quick_look() = default;

	void quick_look::release_retired()
	{
		m_retired.reset();
	}

	void quick_look::open(long long task_id)
	{
		// The editor is drawn from the server for the account as it now
		// stands: the sign-in first (ui::actor_check's call-site rule), and
		// the permissions derived fresh from what it holds and the settings.
		const auto held = m_deps.check();
		if(!held)
		{
			return;
		}
		if(m_host.held)
		{
			m_host.held(*held);
		}
		const auto fresh = permissions_for(*held, m_deps.db.settings());

		const auto task = m_deps.db.find_task(task_id);
		if(!task.has_value() || task->is_archived)
		{
			// Archived (or gone) since the page was drawn: nothing to open,
			// and the page catches up.
			std::optional<std::string> known;
			if(!task.has_value() && m_host.known_title)
			{
				known = m_host.known_title(task_id);
			}
			const auto title = task.has_value() ? task->title : known.value_or("That task");
			m_host.redraw();
			m_host.announce(m_host.gone.empty() ? title + " is no longer on the " + std::string{m_host.where} + "."
			                                    : title + " " + std::string{m_host.gone});
			// The name pressed went with the redraw: focus goes where an
			// archive's close sends it, in this update (no dialog closes to
			// carry it).
			const auto target = m_host.fallback_focus().id();
			if(m_host.focused)
			{
				m_host.focused(target);
			}
			ui::focus_in_place({target});
			return;
		}

		// Opening it is viewing the task, as its page is: the viewer's
		// notifications on it are read, then the bell follows.
		m_deps.db.mark_task_viewed(m_deps.viewer_id, task_id);
		if(m_deps.on_viewed)
		{
			m_deps.on_viewed();
		}

		// End a use still showing (its close handler retires a previous
		// quick look's editor), then release the editor a previous quick look
		// left: not on the stack, this is a press on the host's page.
		if(m_dialog.is_open())
		{
			m_dialog.close();
		}
		m_retired.reset();
		m_archived_title.reset();
		m_title = task->title;

		m_dialog.set_title(task->title);
		m_dialog.set_wide(true);
		auto* const content = m_dialog.content();
		content->clear();
		// One new div, so everything below it is written as HTML (the editor
		// holds disclosures and its own archive <dialog>).
		auto* const holder = content->addNew<Wt::WContainerWidget>();
		popup_host  hooks{
		   .title_changed =
        [this](const std::string& title) {
          m_title = title;
          m_dialog.set_title(title);
        },
      // Called from inside the editor's own archive handler: closing runs
      // closed(), which retires the editor rather than destroying it.
		   .archived =
        [this] {
          m_archived_title = m_title;
          m_dialog.close();
        },
    };
		auto* const editor = holder->addNew<task_editor>(
		  m_deps.db, task_id, fresh, *held, m_deps.check, m_deps.viewer_id, m_deps.users, m_deps.media_dir,
		  m_deps.site_url, m_deps.formats, m_deps.zone, editor_host::popup, std::move(hooks), m_deps.confirm);
		m_editor = editor;
		// After each write: when nothing typed is left unused, a close
		// request closes without asking.
		editor->settled().connect([this, editor] {
			if(!editor->has_unsaved_work())
			{
				m_dialog.mark_clean();
			}
		});
		m_dialog.on_next_close([this, task_id, holder] { closed(task_id, holder); });
		m_dialog.open();
		if(auto* const first = editor->first_control())
		{
			first->setFocus();
		}
	}

	void quick_look::closed(long long task_id, Wt::WWidget* holder)
	{
		// Retire, never destroy: this may be running inside the editor's own
		// archive handler (popup_host::archived). Moved out of the dialog, it
		// is gone from the page; it is released at the next open, or with
		// this object.
		m_editor            = nullptr;
		m_retired           = m_dialog.content()->removeWidget(holder);
		const auto archived = std::exchange(m_archived_title, std::nullopt);

		// The page is redrawn from the database: the sign-in first
		// (ui::actor_check's call-site rule), nothing after a sign-out.
		const auto held = m_deps.check();
		if(!held)
		{
			return;
		}
		if(m_host.held)
		{
			m_host.held(*held);
		}

		// What the quick look changed (a status, a title, dates, an archive)
		// shows on the page, which must hold the rows as they now stand.
		m_host.redraw();

		if(archived.has_value())
		{
			m_host.announce(*archived + " was archived.");
			return_focus_to(m_host.fallback_focus());
			return;
		}
		// The task's name in its new place; one the page no longer shows has
		// none.
		if(auto* const link = m_host.link_for(task_id))
		{
			return_focus_to(*link);
		}
		else
		{
			return_focus_to(m_host.fallback_focus());
		}
	}

	void quick_look::return_focus_to(const Wt::WWidget& target)
	{
		m_returned_focus = target.id();
		m_dialog.return_focus_to(target);
	}
} // namespace tasks
