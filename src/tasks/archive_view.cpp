#include "tasks/archive_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLabel.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <format>
#include <map>
#include <string>
#include <string_view>
#include <utility>

#include "tasks/task_search.hpp"
#include "tasks/tasks_routes.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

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

		// The search: filters in place as it is typed, as the board's does.
		auto* const find = addNew<Wt::WContainerWidget>();
		find->setStyleClass("archive-search");
		auto* const label = find->addNew<Wt::WLabel>();
		ui::set_plain_text(label, "Search the archive");
		label->setStyleClass("visually-hidden");
		m_search = find->addNew<search_box>(Wt::WString::fromUTF8(m_query));
		m_search->setId("archive-search");
		m_search->setAttributeValue("type", "search");
		m_search->setAttributeValue("autocomplete", "off");
		m_search->setPlaceholderText("Search the archive…");
		label->setBuddy(m_search);
		m_search->textInput().connect(this, [this] { search_typed(); });
		// The address follows on Enter and on leaving the box, never per
		// keystroke: each write is a history entry (Wt has no replace).
		m_search->enterPressed().connect(this, [this] { write_address(); });
		m_search->blurred().connect(this, [this] { write_address(); });
		m_search->posted = [this](const std::string& typed) { search_posted(typed); };
		// Without JavaScript, a Search that goes to the address.
		find
		  ->addNew<ui::scripted_slot>([](Wt::WContainerWidget*) {},
		                              [this](Wt::WContainerWidget* slot) {
			                              auto* const search = ui::add_button(slot, "Search", ui::button_kind::secondary,
			                                                                  "archive-search-submit");
			                              search->clicked().connect([this] { search_submitted(); });
		                              })
		  ->setStyleClass("archive-search-slot");

		// The count, spoken: a list redrawn in place is otherwise silent.
		m_status = ui::add_paragraph(this, "", "archive-search-status");
		m_status->setId("archive-search-status");
		m_status->setAttributeValue("role", "status");
		m_status->setAttributeValue("aria-live", "polite");

		m_list = addNew<Wt::WContainerWidget>();
		m_list->setStyleClass("archive-results");
		draw_list();
	}

	void archive_view::draw_list()
	{
		m_list->clear();
		m_listed.clear();

		const auto archived  = m_db.list_archived_tasks();
		const auto query     = parse_query(m_query);
		// A query with no words ("?", "&") filters nothing, so nothing is
		// "found": the archive reads as unsearched, the text kept in the box.
		const bool searching = !query.empty();

		if(archived.empty())
		{
			// A real sentence, not a bare empty <ul> — a screen reader
			// announces an empty list as "list, 0 items", which reads as a
			// broken screen rather than an empty archive.
			auto* const empty = m_list->addNew<Wt::WText>();
			empty->setInline(false);
			empty->setHtmlTagName("p");
			empty->setId("archive-empty");
			ui::set_plain_text(empty, "No tasks have been archived.");
			ui::set_plain_text(m_status, searching ? found_count_text(0) : std::string{});
			return;
		}

		// Without a query, every archived task in the board's order; with
		// one, only the matches, best first, then the most recently
		// archived (one without an archive event last), then the newest.
		struct row
		{
			const task_entry* task;
			search_hit        hit;
		};
		std::vector<row> rows;
		if(!searching)
		{
			for(const auto& task: archived)
			{
				rows.push_back({&task, {}});
			}
		}
		else
		{
			const auto checklists = m_db.checklist_text();
			for(const auto& task: archived)
			{
				const auto found = checklists.find(task.id);
				auto       hit   = match_task(query, task.title, task.description,
                              found == checklists.end() ? std::string_view{} : found->second);
				if(hit.matched)
				{
					rows.push_back({&task, hit});
				}
			}
			const auto when = m_db.archived_at();
			std::ranges::stable_sort(rows, [&when](const row& a, const row& b) {
				if(a.hit.score != b.hit.score)
				{
					return a.hit.score > b.hit.score;
				}
				const auto at_a  = when.find(a.task->id);
				const auto at_b  = when.find(b.task->id);
				const bool has_a = at_a != when.end();
				const bool has_b = at_b != when.end();
				if(has_a != has_b)
				{
					return has_a;
				}
				if(has_a && at_a->second != at_b->second)
				{
					return at_a->second > at_b->second;
				}
				return a.task->id > b.task->id;
			});
		}

		ui::set_plain_text(m_status, searching ? found_count_text(rows.size()) : std::string{});

		if(rows.empty())
		{
			auto* const none = m_list->addNew<Wt::WText>();
			none->setInline(false);
			none->setHtmlTagName("p");
			none->setId("archive-no-match");
			ui::set_plain_text(none, no_match_text(m_query));
			return;
		}

		auto* const list = m_list->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		for(const auto& [task, hit]: rows)
		{
			m_listed.push_back(task->id);
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setId("archived-task-" + std::to_string(task->id));

			// A real link, not a click-handler <div> — it works with JS off
			// and it is middle-clickable, the rule board_view's cards and
			// notifications_view's rows both follow.
			auto* const link = item->addNew<Wt::WAnchor>(ui::page_link("/tasks/" + std::to_string(task->id)));
			// Format before text: a task title is person-typed, and
			// WAnchor's default TextFormat is XHTML, which would render
			// markup in a title as markup rather than literal text.
			ui::set_plain_text(link, task->title);
			link->setStyleClass("archive-task-link");

			// The assignees, as a sentence rather than a bare list of names:
			// a row that said only "Rivera, Okonkwo" leaves a screen reader
			// to guess what the relationship is.
			const auto names =
			  text::join_with(task->assignee_ids, ", ", [this](long long id) { return resolve_name(id); });
			ui::add_block(item,
			              names.empty() ? std::string{"Nobody was assigned."} : std::format("Assigned to {}.", names),
			              "archive-detail");

			if(searching)
			{
				const auto found = found_in_text(hit);
				if(!found.empty())
				{
					auto* const where = ui::add_paragraph(item, found, "archive-found");
					where->setId("archive-found-" + std::to_string(task->id));
				}
			}
		}
	}

	void archive_view::search_typed()
	{
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		auto query = search_query_text(m_search->text().toUTF8());
		// A space added or taken away changes nothing drawn: no redraw.
		if(query == m_query)
		{
			return;
		}
		m_query = std::move(query);
		draw_list();
	}

	void archive_view::write_address()
	{
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		auto* const app  = Wt::WApplication::instance();
		const auto  path = archive_path(query_is_addressable(m_query) ? m_query : std::string{});
		if(app->internalPath() != path)
		{
			app->setInternalPath(path, false);
		}
	}

	void archive_view::search_submitted()
	{
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		redirect_plain(m_search->text().toUTF8());
	}

	void archive_view::search_posted(const std::string& typed)
	{
		// No sign-in re-check here: this runs while Wt reads the post, where
		// retiring the screen is not safe, and a redirect to the Archive's own
		// address is routed (and re-checked) like any other request.
		if(search_query_text(typed) != m_query)
		{
			redirect_plain(typed);
		}
	}

	void archive_view::redirect_plain(const std::string& typed)
	{
		auto query = search_query_text(typed);
		if(!query_is_addressable(query))
		{
			query.clear();
		}
		// Absolute: bookmarkUrl is relative to this page, and from
		// /tasks/archive/find/<q> it would resolve under it (the 404).
		auto* const app = Wt::WApplication::instance();
		m_redirected    = app->makeAbsoluteUrl(ui::bookmark_url(archive_path(query)));
		app->redirect(m_redirected);
	}

	void archive_view::search_typed_for_test(const std::string& typed)
	{
		m_search->setText(Wt::WString::fromUTF8(typed));
		search_typed();
	}

	void archive_view::search_entered_for_test()
	{
		write_address();
	}

	std::vector<long long> archive_view::listed_for_test() const
	{
		return m_listed;
	}

	std::string archive_view::search_status_for_test() const
	{
		return m_status->text().toUTF8();
	}

	std::string archive_view::resolve_name(long long user_id) const
	{
		// One spelling of "this id no longer resolves", shared with every other
		// screen that renders an actor. See auth::display_name_for.
		return auth::display_name_for(m_users, user_id);
	}
} // namespace tasks
