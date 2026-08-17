#include "tasks_shell.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include "tasks/permissions.hpp"

namespace tasks
{
	tasks_shell::tasks_shell(screen active, const std::string& title, bool can_manage)
	{
		setStyleClass("tasks-shell");

		auto* const heading = addNew<Wt::WText>();
		heading->setInline(false);
		heading->setHtmlTagName("h1");
		// Plain BEFORE setText: WText sanitises inside setText() against
		// whatever format is current at that instant, so the reverse order
		// escapes nothing. form_field.cpp records that this branch shipped
		// the wrong order four times.
		heading->setTextFormat(Wt::TextFormat::Plain);
		heading->setText(title);

		auto* const nav = addNew<Wt::WContainerWidget>();
		nav->setHtmlTagName("nav");
		nav->setStyleClass("tasks-nav");
		nav->setAttributeValue("aria-label", "Task board sections");

		auto* const list = nav->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		for(const auto& info: tasks_screens)
		{
			if(info.requires_manage && !can_manage)
			{
				continue;
			}
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");

			auto* const link =
			  item->addNew<Wt::WAnchor>(Wt::WLink(Wt::LinkType::InternalPath, std::string{info.path}),
			                            std::string{info.label});
			if(info.id == active)
			{
				link->setStyleClass("is-active");
				// aria-current, not a class alone: the styling says "here" to
				// a sighted user and nothing at all to anyone else.
				link->setAttributeValue("aria-current", "page");
			}
		}

		m_body = addNew<Wt::WContainerWidget>();
		m_body->setStyleClass("tasks-body");
	}

	std::unique_ptr<Wt::WWidget> render_tasks_screen(const std::string& path, const render_context& ctx)
	{
		(void)path;
		(void)ctx;
		return nullptr;
	}
} // namespace tasks
