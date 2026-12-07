#include "tasks/archive_form.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WTextArea.h>

#include <memory>
#include <string>
#include <utility>

#include "auth/user_db.hpp"
#include "tasks/permissions.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/button.hpp"
#include "widgets/md_editor.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	std::vector<roster_entry> board_roster(auth::user_db& users, long long viewer_id)
	{
		std::vector<roster_entry> roster;
		for(const auto& holder:
		    users.list_users_with_capability(auth::actor::user(viewer_id), auth::capability::use_task_board))
		{
			roster.push_back(roster_entry{holder.id, holder.display_name});
		}
		return roster;
	}

	archive_note archive_note_for(auth::user_db& users, long long viewer_id, const std::string& reason)
	{
		return archive_note{reason, board_roster(users, viewer_id)};
	}

	archive_form::archive_form(long long task_id, const std::string& task_title, archive_form_mode mode,
	                           std::function<void()> on_confirm, std::string site_url, ui::own_links own,
	                           const std::string& mention_roster)
	{
		setStyleClass("archive-form");

		// What it does, naming the task: the confirmation is this sentence,
		// and the button below only agrees to it.
		ui::add_paragraph(this, "\"" + task_title +
		                          "\" leaves the board for the archive. Its details, comments and attachments "
		                          "become read-only until someone restores it.");

		m_reason = add_form_field(this, "archive-reason", "Reason for archiving (optional)",
		                          std::make_unique<Wt::WTextArea>(), false);
		m_reason.control->setStyleClass("archive-reason");
		ui::add_block(this, "Posted as a comment on the task.", "field-help")->setId("archive-reason-help");
		m_reason.control->setAttributeValue("aria-describedby", "archive-reason-help archive-reason-error");
		// Posted as a comment, so written as one: the same toolbar and preview.
		auto* const reason = dynamic_cast<Wt::WTextArea*>(m_reason.control);
		ui::add_md_editor(dynamic_cast<Wt::WContainerWidget*>(reason->parent()), reason, "archive-reason",
		                  std::move(site_url))
		  ->set_own_links(own);
		// A mention in it reaches someone, so it suggests names as the comment
		// box does.
		reason->setAttributeValue("data-mention-roster", mention_roster);

		auto* const actions = addNew<Wt::WContainerWidget>();
		actions->setStyleClass("archive-form-actions");

		m_confirm = ui::add_button(actions, "Archive task", ui::button_kind::secondary, "archive-confirm");
		m_confirm->clicked().connect([on_confirm = std::move(on_confirm)] {
			if(on_confirm)
			{
				on_confirm();
			}
		});

		if(mode == archive_form_mode::popup)
		{
			// A close request, as the dialog's own Close is: it asks first
			// when a reason has been typed (dialog.js).
			auto* const cancel = ui::add_button(actions, "Cancel", ui::button_kind::secondary, "archive-cancel");
			cancel->setAttributeValue("type", "button");
			cancel->setAttributeValue("data-dialog-action", "request-close");
		}
		else
		{
			auto* const back = actions->addNew<Wt::WAnchor>(ui::page_link(task_path(task_id)));
			ui::set_plain_text(back, "Back to the task");
			back->setId("archive-back");
			back->setStyleClass("archive-back");
		}
	}

	std::string archive_form::reason() const
	{
		return dynamic_cast<Wt::WTextArea*>(m_reason.control)->text().toUTF8();
	}

	void archive_form::set_reason(const std::string& reason)
	{
		dynamic_cast<Wt::WTextArea*>(m_reason.control)->setText(Wt::WString::fromUTF8(reason));
	}

	Wt::WWidget* archive_form::first_control() const { return m_reason.control; }

	archive_task_page::archive_task_page(task_db& db, auth::user_db& users, long long task_id,
	                                     ui::actor_check check, long long viewer_id, std::string site_url):
	  m_db{db},
	  m_users{users},
	  m_task_id{task_id},
	  m_check{std::move(check)},
	  m_viewer_id{viewer_id},
	  m_site_url{std::move(site_url)}
	{
		setStyleClass("archive-task-page");
		m_status.attach(this, "archive-page-summary");

		const auto task = m_db.find_task(m_task_id);
		if(!task.has_value())
		{
			ui::add_paragraph(this, "This task no longer exists.");
			return;
		}
		if(task->is_archived)
		{
			ui::add_paragraph(this, "\"" + task->title + "\" is already archived.");
			auto* const back = addNew<Wt::WAnchor>(ui::page_link(task_path(m_task_id)));
			ui::set_plain_text(back, "Back to the task");
			back->setId("archive-back");
			return;
		}
		m_version = task->version;
		m_form    = addNew<archive_form>(m_task_id, task->title, archive_form_mode::page, [this] { confirm(); },
		                                    m_site_url, ui::own_links::same_tab,
		                                    mention_names_json(board_roster(m_users, m_viewer_id), m_viewer_id));
	}

	void archive_task_page::set_reason_for_test(const std::string& reason)
	{
		if(m_form != nullptr)
		{
			m_form->set_reason(reason);
		}
	}

	std::string archive_task_page::summary_for_test() const { return m_status.summary()->text().toUTF8(); }

	void archive_task_page::confirm()
	{
		if(m_form == nullptr)
		{
			return;
		}
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_status.clear();

		// Re-derived at the press, never the render: a page drawn before a
		// coach lost the role must not archive under the old one.
		if(!permissions_for(*held, m_db.settings()).archive_tasks)
		{
			m_status.report("You do not have permission to archive this task.");
			return;
		}

		const auto result =
		  m_db.archive_task(m_task_id, m_version, m_viewer_id, archive_note_for(m_users, m_viewer_id, m_form->reason()));
		if(result.has_value())
		{
			// To the task, which now says it is archived. A redirect, so the
			// address bar names the page shown.
			auto* const app = Wt::WApplication::instance();
			if(app->environment().ajax())
			{
				app->setInternalPath(task_path(m_task_id), true);
			}
			else
			{
				// Absolute: bookmarkUrl is relative to this page, /tasks/<id>/archive.
				app->redirect(app->makeAbsoluteUrl(app->bookmarkUrl(task_path(m_task_id))));
			}
			return;
		}

		if(result.error() == task_error::stale)
		{
			// The reason stays as typed; the version moves on, so pressing
			// again archives the task as it now stands.
			if(const auto now = m_db.current_state(m_task_id); now.has_value())
			{
				m_version = now->version;
			}
			m_status.report("This task was not archived: someone else changed it while you had this page open. "
			                "Press Archive task again to archive it as it now stands.");
			return;
		}
		if(result.error() == task_error::archived)
		{
			m_status.report("This task is already archived.");
			return;
		}
		m_status.report("This task could not be archived.");
	}
} // namespace tasks
