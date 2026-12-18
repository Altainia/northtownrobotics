#include "tasks/archive_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <format>
#include <string>
#include <utility>

#include "text.hpp"
#include "widgets/ui_text.hpp"
#include "widgets/page_link.hpp"

namespace tasks
{
	archive_view::archive_view(task_db& db, auth::user_db& users, ui::actor_check check, std::string query):
	  m_db{db}, m_users{users}, m_check{std::move(check)}, m_query{std::move(query)}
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
		ui::set_plain_text(heading, "Archive");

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
			ui::set_plain_text(empty, "No tasks have been archived.");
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
			auto* const link = item->addNew<Wt::WAnchor>(ui::page_link("/tasks/" + std::to_string(task.id)));
			// Format before text: a task title is person-typed, and
			// WAnchor's default TextFormat is XHTML, which would render
			// markup in a title as markup rather than literal text.
			ui::set_plain_text(link, task.title);
			link->setStyleClass("archive-task-link");

			// The assignees, as a sentence rather than a bare list of names:
			// a row that said only "Rivera, Okonkwo" leaves a screen reader
			// to guess what the relationship is.
			const auto names =
			  text::join_with(task.assignee_ids, ", ", [this](long long id) { return resolve_name(id); });
			ui::add_block(item,
			              names.empty() ? std::string{"Nobody was assigned."} : std::format("Assigned to {}.", names),
			              "archive-detail");
		}
	}

	std::string archive_view::resolve_name(long long user_id) const
	{
		// One spelling of "this id no longer resolves", shared with every other
		// screen that renders an actor. See auth::display_name_for.
		return auth::display_name_for(m_users, user_id);
	}
} // namespace tasks
