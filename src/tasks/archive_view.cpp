#include "tasks/archive_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <string>

namespace tasks
{
	archive_view::archive_view(task_db& db, auth::user_db& users): m_db{db}, m_users{users}
	{
		setHtmlTagName("section");
		setStyleClass("archive-view");
		setAttributeValue("aria-labelledby", "archive-heading");

		auto* const heading = addNew<Wt::WText>();
		heading->setInline(false);
		heading->setHtmlTagName("h2");
		heading->setId("archive-heading");
		// Plain before setText even for a fixed English string, matching
		// notifications_view.cpp's discipline: there is exactly one ordering
		// to get right, everywhere.
		heading->setTextFormat(Wt::TextFormat::Plain);
		heading->setText("Archive");

		const auto archived = m_db.list_archived_tasks();

		if(archived.empty())
		{
			// A real sentence, not a bare empty <ul> — a screen reader
			// announces an empty list as "list, 0 items", which reads as a
			// broken screen rather than an empty archive.
			auto* const empty = addNew<Wt::WText>();
			empty->setInline(false);
			empty->setHtmlTagName("p");
			empty->setId("archive-empty");
			empty->setTextFormat(Wt::TextFormat::Plain);
			empty->setText("No tasks have been archived.");
			return;
		}

		auto* const list = addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		for(const auto& task: archived)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setId("archived-task-" + std::to_string(task.id));

			// A real link, not a click-handler <div> — it works with JS off
			// and it is middle-clickable, the rule board_view's cards and
			// notifications_view's rows both follow.
			auto* const link = item->addNew<Wt::WAnchor>(
			  Wt::WLink(Wt::LinkType::InternalPath, "/tasks/" + std::to_string(task.id)));
			// Format before text: a task title is person-typed, and
			// WAnchor's default TextFormat is XHTML, which would render
			// markup in a title as markup rather than literal text.
			link->setTextFormat(Wt::TextFormat::Plain);
			link->setText(Wt::WString::fromUTF8(task.title));
			link->setStyleClass("archive-task-link");

			// The assignees, as a sentence rather than a bare list of names:
			// a row that said only "Rivera, Okonkwo" leaves a screen reader
			// to guess what the relationship is.
			auto* const detail = item->addNew<Wt::WText>();
			detail->setInline(false);
			detail->setStyleClass("archive-detail");
			detail->setTextFormat(Wt::TextFormat::Plain);

			std::string names;
			for(const auto assignee_id: task.assignee_ids)
			{
				if(!names.empty())
				{
					names += ", ";
				}
				names += resolve_name(assignee_id);
			}
			detail->setText(Wt::WString::fromUTF8(names.empty() ? std::string{"Nobody was assigned."}
			                                                    : "Assigned to " + names + "."));
		}
	}

	std::string archive_view::resolve_name(long long user_id) const
	{
		const auto user = m_users.find_user_by_id(user_id);
		return user.has_value() ? user->display_name : std::string{"a removed member"};
	}
} // namespace tasks
