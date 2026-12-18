#include "quick_look.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WFormWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <utility>

#include "tasks/permissions.hpp"
#include "tasks/task_editor.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/focus.hpp"
#include "widgets/modal_dialog.hpp"

namespace tasks
{
	namespace
	{
		// Reload's "Discard what you've entered?" in the shared confirm popup.
		constexpr std::string_view reload_confirm_id = "quick-look-reload-confirm";
	}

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
			m_host.alert(m_host.gone.empty() ? title + " is no longer on the " + std::string{m_host.where} + "."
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
		m_retired_actions.reset();
		m_archived_title.reset();
		m_dialog.content()->clear();
		fill(*task, *held);
		m_dialog.open();
		if(auto* const first = m_editor->first_control())
		{
			first->setFocus();
		}
	}

	void quick_look::fill(const task_entry& task, const auth::capability_set& held)
	{
		const auto fresh   = permissions_for(held, m_deps.db.settings());
		const auto task_id = task.id;
		m_task_id          = task_id;
		m_title            = task.title;
		m_note_kind        = note_kind::none;
		m_notes_drawn      = 0;
		m_note_actions     = nullptr;

		m_dialog.set_title(task.title);
		m_dialog.set_wide(true);
		auto* const content = m_dialog.content();
		// One new div, so everything below it is written as HTML (the editor
		// holds disclosures and its own archive <dialog>).
		auto* const holder = content->addNew<Wt::WContainerWidget>();
		m_holder           = holder;

		// The note a tick may fill: its two polite regions are on the page,
		// empty, from the open, because a region that arrives holding its
		// words is often not read.
		m_note = holder->addNew<Wt::WContainerWidget>();
		m_note->setStyleClass("quick-look-note");
		const auto region = [this](const std::string& id) {
			auto* const text = m_note->addNew<Wt::WText>();
			text->setTextFormat(Wt::TextFormat::Plain);
			text->setInline(false);
			text->setId(id);
			text->setStyleClass("quick-look-note-text");
			text->setAttributeValue("role", "status");
			text->setAttributeValue("aria-live", "polite");
			return text;
		};
		m_changed_text  = region("quick-look-changed");
		m_archived_text = region("quick-look-archived");

		popup_host hooks{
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
		  // A copy made from inside ("Create copy"): the board shows its new
		  // card at once, and the quick look stays open over it.
		  .copied = [this](long long) { m_host.redraw(); },
		};
		auto* const editor = holder->addNew<task_editor>(
		  m_deps.db, task_id, fresh, held, m_deps.check, m_deps.viewer_id, m_deps.users, m_deps.media_dir,
		  m_deps.site_url, m_deps.formats, m_deps.zone, editor_host::popup, std::move(hooks), m_deps.confirm);
		m_editor = editor;
		// After each write: when nothing typed is left unused, a close
		// request closes without asking.
		editor->settled().connect([this, editor] {
			if(!editor->has_unsaved_work())
			{
				m_dialog.mark_clean();
			}
			// A save refused as stale adopts the task as it is now: the
			// changed note has nothing left to say.
			clear_caught_up_note();
		});
		m_dialog.on_next_close([this, task_id, holder] { closed(task_id, holder); });
	}

	void quick_look::live_check(const ui::live_facts& facts)
	{
		// The editor is never redrawn here, and nothing typed is touched: the
		// note only says what happened.
		if(!m_dialog.is_open() || m_editor == nullptr || m_note_kind == note_kind::archived)
		{
			return;
		}
		const auto task = m_deps.db.find_task(m_task_id);
		if(!task.has_value() || task->is_archived)
		{
			show_note(note_kind::archived);
			return;
		}
		// The editor's own writes move the version it loaded with them, so
		// only someone else's change differs. A checklist write never moves
		// it, so the note is only ever about the task's own fields.
		if(m_note_kind == note_kind::none && task->version != m_editor->loaded_version())
		{
			show_note(note_kind::changed);
		}
		else if(m_note_kind == note_kind::changed && task->version == m_editor->loaded_version())
		{
			clear_note();
		}
		// The checklists, which are written at once, are brought up to date in
		// place (task_editor::live_checklists): their typing is kept as on the
		// task page.
		m_editor->live_checklists(facts);
	}

	void quick_look::clear_caught_up_note()
	{
		if(m_note_kind != note_kind::changed || m_editor == nullptr || !m_dialog.is_open())
		{
			return;
		}
		const auto task = m_deps.db.find_task(m_task_id);
		if(task.has_value() && !task->is_archived && task->version == m_editor->loaded_version())
		{
			clear_note();
		}
	}

	void quick_look::clear_note()
	{
		// Retired, not destroyed, as show_note's.
		if(m_note_actions != nullptr)
		{
			m_retired_actions = m_note->removeWidget(m_note_actions);
			m_note_actions    = nullptr;
		}
		m_note->removeStyleClass("is-shown");
		m_changed_text->setText("");
		// Reload goes with the note: a focus it held, now lost, goes to the
		// editor's first field, else the popup's heading.
		if(m_note_kind == note_kind::changed)
		{
			const auto* const first = m_editor != nullptr ? m_editor->first_control() : nullptr;
			m_live_focus            = first != nullptr ? first->id() : m_dialog.id() + "-title";
			ui::focus_in_place_if_lost({m_live_focus, m_dialog.id() + "-title"});
		}
		m_note_kind = note_kind::none;
	}

	void quick_look::show_note(note_kind kind)
	{
		// Retired, not destroyed: Reload's own press may be running inside
		// the actions it replaces (a task archived since the note).
		if(m_note_actions != nullptr)
		{
			m_retired_actions = m_note->removeWidget(m_note_actions);
			m_note_actions    = nullptr;
		}
		m_note->addStyleClass("is-shown");
		// A new container, so its button is written as HTML.
		m_note_actions = m_note->addNew<Wt::WContainerWidget>();
		m_note_actions->setStyleClass("quick-look-note-actions");
		if(kind == note_kind::changed)
		{
			m_changed_text->setText("This task was changed since you opened it. Reload it to see the change.");
			auto* const reload = ui::add_button(m_note_actions, "Reload", ui::button_kind::secondary,
			                                    "quick-look-reload", ui::button_size::small);
			reload->clicked().connect([this] { reload_pressed(); });
		}
		else
		{
			m_changed_text->setText("");
			m_archived_text->setText("This task was archived since you opened it.");
			// A close request, answered by dialog.js: it asks "Discard what
			// you've entered?" first when something is typed, and the close
			// it reports runs closed().
			auto* const close = ui::add_button(m_note_actions, "Close", ui::button_kind::secondary,
			                                   "quick-look-archived-close", ui::button_size::small);
			close->setAttributeValue("data-dialog-action", "request-close");
		}
		m_note_kind = kind;
		++m_notes_drawn;
		// Archived while Reload's question is open: Reload is gone, so
		// whichever way the question is answered the focus comes here.
		if(kind == note_kind::archived && m_deps.confirm != nullptr && m_deps.confirm->is_asking(reload_confirm_id))
		{
			m_deps.confirm->return_focus_to(*m_note_actions->widget(0));
		}
	}

	void quick_look::reload_pressed()
	{
		if(m_editor == nullptr || !m_dialog.is_open())
		{
			return;
		}
		const auto held = m_deps.check();
		if(!held)
		{
			return;
		}
		if(m_editor->has_unsaved_work())
		{
			// Without a confirmation popup to ask in, the typing is kept.
			if(m_deps.confirm == nullptr)
			{
				return;
			}
			auto* const holder = m_holder;
			if(m_note_actions == nullptr || m_note_actions->count() == 0)
			{
				return;
			}
			const auto& opener = *m_note_actions->widget(0);
			m_deps.confirm->ask(
			  ui::confirmation{
			    .question     = "Discard what you've entered?",
			    .explanation  = "Reloading draws the task as it is now, and what you typed in it is lost.",
			    .safe_label   = "Keep editing",
			    .action_label = "Discard",
			    .action_kind  = ui::button_kind::destructive,
			    .id           = std::string{reload_confirm_id},
			    .must_type    = std::nullopt,
			    .on_confirm =
			      [this, holder](const std::string&) {
				      // The same use, still open: a question answered late
				      // reloads nothing else.
				      if(m_holder != holder || !m_dialog.is_open())
				      {
					      return;
				      }
				      if(auto* const target = reload())
				      {
					      m_deps.confirm->return_focus_to(*target);
				      }
			      },
			    .on_cancel = {},
			    .details   = {},
			  },
			  opener);
			return;
		}
		if(auto* const target = reload())
		{
			ui::focus_in_place({target->id()});
		}
	}

	Wt::WWidget* quick_look::reload()
	{
		const auto held = m_deps.check();
		if(!held)
		{
			return nullptr;
		}
		if(m_host.held)
		{
			m_host.held(*held);
		}
		const auto task = m_deps.db.find_task(m_task_id);
		if(!task.has_value() || task->is_archived)
		{
			// Archived since the note was drawn: the archived note says so
			// (once: a tick may have drawn it while Reload's question was
			// open), and the typing stays. The focus goes to its Close.
			if(m_note_kind != note_kind::archived)
			{
				show_note(note_kind::archived);
			}
			if(m_note_actions == nullptr || m_note_actions->count() == 0)
			{
				return nullptr;
			}
			return m_note_actions->widget(0);
		}
		m_deps.db.mark_task_viewed(m_deps.viewer_id, m_task_id);
		if(m_deps.on_viewed)
		{
			m_deps.on_viewed();
		}
		// Retire, never destroy: the press may be running inside it (the
		// Reload button is in this holder).
		m_editor  = nullptr;
		m_retired = m_dialog.content()->removeWidget(m_holder);
		fill(*task, *held);
		// What was drawn is the popup's new baseline.
		m_dialog.mark_clean();
		if(auto* const first = m_editor->first_control())
		{
			return first;
		}
		return m_holder;
	}

	void quick_look::closed(long long task_id, Wt::WWidget* holder)
	{
		// Retire, never destroy: this may be running inside the editor's own
		// archive handler (popup_host::archived). Moved out of the dialog, it
		// is gone from the page; it is released at the next open, or with
		// this object.
		m_editor            = nullptr;
		m_holder            = nullptr;
		m_note              = nullptr;
		m_changed_text      = nullptr;
		m_archived_text     = nullptr;
		m_note_actions      = nullptr;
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
