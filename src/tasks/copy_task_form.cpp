#include "tasks/copy_task_form.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "auth/user_db.hpp"
#include "tasks/permissions.hpp"
#include "tasks/task_db.hpp"
#include "tasks/tasks_routes.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/form_switch.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		// New task's words for the same refusals (new_task_form.cpp).
		constexpr std::string_view title_required = "Title is required.";
		constexpr std::string_view not_permitted  = "You are no longer permitted to create tasks.";
		constexpr std::string_view check_fields   = "The copy was not made. Check the fields marked below.";
		constexpr std::string_view source_gone    = "That task no longer exists.";
		constexpr std::string_view review_source  = "A review task cannot be copied.";
		constexpr std::string_view not_made       = "The copy could not be made. Try again in a moment.";

		constexpr std::size_t index_of(copy_part part)
		{
			return static_cast<std::size_t>(part);
		}

		// The switches in the order they are drawn, with their ids and
		// defaults (on, on, on, off, off).
		struct part_info
		{
			copy_part   part;
			const char* id;
			bool        on;
		};
		constexpr std::array<part_info, 5> part_infos{{
		  {copy_part::type, "copy-type", true},
		  {copy_part::description, "copy-description", true},
		  {copy_part::checklists, "copy-checklists", true},
		  {copy_part::assignees, "copy-assignees", false},
		  {copy_part::blockers, "copy-blockers", false},
		}};

		// Without JavaScript the page is one form: the browser's own
		// required-field check would stop the press before the server could
		// say what is missing in the site's own words (as New task's).
		Wt::WPushButton* add_form_button(Wt::WContainerWidget* parent, const std::string& id, const std::string& label,
		                                 ui::button_kind kind)
		{
			auto* const button = ui::add_button(parent, label, kind, id);
			button->setAttributeValue("formnovalidate", "formnovalidate");
			return button;
		}

		// What each switch would carry, as the source holds it now: an empty
		// label is a part the source does not have, and no switch is drawn.
		std::array<std::string, 5> part_labels(new_task_context& ctx, const task_entry& source)
		{
			std::array<std::string, 5> labels;
			if(source.type_id != 0)
			{
				for(const auto& t: ctx.db.list_types())
				{
					if(t.id == source.type_id)
					{
						labels[index_of(copy_part::type)] = "Type: " + t.name;
					}
				}
			}
			if(!text::is_blank(source.description))
			{
				labels[index_of(copy_part::description)] = "Description";
			}
			if(const auto lists = ctx.db.checklists_for(source.id); !lists.empty())
			{
				labels[index_of(copy_part::checklists)] =
				  "Checklists (" + std::to_string(lists.size()) + "), every box unticked";
			}
			// Only those copy_task would keep: holders of use_task_board.
			const auto holders =
			  ctx.users.list_users_with_capability(auth::actor::user(ctx.viewer_id), auth::capability::use_task_board);
			std::vector<std::string> names;
			for(const auto id: source.assignee_ids)
			{
				const auto found =
				  std::ranges::find_if(holders, [id](const auth::capability_holder& h) { return h.id == id; });
				if(found != holders.end())
				{
					names.push_back(found->display_name);
				}
			}
			if(!names.empty())
			{
				labels[index_of(copy_part::assignees)] = "Assignees: " + text::join_and(names);
			}
			// Only the blockers copy_task would link: neither Done nor
			// archived (blocker_entry::satisfied, the rule add_blocker keeps).
			std::vector<std::string> blockers;
			for(const auto& b: ctx.db.blockers_of(source.id))
			{
				if(!b.satisfied())
				{
					blockers.push_back(b.title);
				}
			}
			if(!blockers.empty())
			{
				labels[index_of(copy_part::blockers)] = "Blocked by: " + text::join_and(blockers);
			}
			return labels;
		}
	} // namespace

	copy_task_form::copy_task_form(new_task_context ctx, long long source_id, copy_form_mode mode,
	                               status_region& status, created_fn on_created):
	  m_ctx{ctx}, m_source{source_id}, m_status{status}, m_on_created{std::move(on_created)}
	{
		setId("copy-task-form");
		setStyleClass("copy-task-form");

		const auto source = m_ctx.db.find_task(m_source);

		auto title_control = std::make_unique<Wt::WLineEdit>();
		if(source.has_value())
		{
			title_control->setValueText(Wt::WString::fromUTF8("Copy of " + source->title));
		}
		m_title = add_form_field(this, "copy-title", "Title", std::move(title_control), true);
		m_title.control->parent()->addStyleClass("copy-task-title");

		auto column_control = std::make_unique<Wt::WComboBox>();
		for(const auto s: all_statuses)
		{
			column_control->addItem(std::string{status_label(s)});
		}
		column_control->setCurrentIndex(0);
		m_column = add_form_field(this, "copy-column", "Column", std::move(column_control), false);

		if(source.has_value())
		{
			m_labels = part_labels(m_ctx, *source);
		}
		auto* const parts = addNew<Wt::WContainerWidget>();
		parts->setStyleClass("copy-task-parts");
		for(const auto& info: part_infos)
		{
			const auto& label = m_labels[index_of(info.part)];
			if(!label.empty())
			{
				m_parts[index_of(info.part)] = ui::add_switch(parts, info.id, label, info.on);
			}
		}

		auto* const actions = ui::add_form_actions(this);
		if(mode == copy_form_mode::popup)
		{
			auto* const cancel = ui::add_button(actions, "Cancel", ui::button_kind::secondary, "copy-cancel");
			cancel->setAttributeValue("type", "button");
			cancel->setAttributeValue("data-dialog-action", "request-close");
		}
		else
		{
			auto* const cancel = actions->addNew<Wt::WAnchor>(ui::page_link(task_path(m_source)));
			ui::set_plain_text(cancel, "Cancel");
			cancel->setId("copy-cancel");
			ui::style_as_button(cancel, ui::button_kind::secondary);
		}
		add_form_button(actions, "copy-create-open", "Create copy and open", ui::button_kind::secondary)
		  ->clicked()
		  .connect([this] { create(true); });
		add_form_button(actions, "copy-create", "Create copy", ui::button_kind::primary)->clicked().connect([this] {
			create(false);
		});
	}

	Wt::WLineEdit* copy_task_form::title_control() const
	{
		return dynamic_cast<Wt::WLineEdit*>(m_title.control);
	}

	void copy_task_form::set_title_for_test(const std::string& title)
	{
		m_title.control->setValueText(Wt::WString::fromUTF8(title));
	}

	void copy_task_form::set_column_for_test(status s)
	{
		const auto found = std::ranges::find(all_statuses, s);
		dynamic_cast<Wt::WComboBox*>(m_column.control)
		  ->setCurrentIndex(static_cast<int>(found - all_statuses.begin()));
	}

	void copy_task_form::set_part_for_test(copy_part part, bool on)
	{
		if(auto* const s = m_parts[index_of(part)]; s != nullptr)
		{
			s->setChecked(on);
		}
	}

	bool copy_task_form::part_shown_for_test(copy_part part) const
	{
		return m_parts[index_of(part)] != nullptr;
	}

	std::string copy_task_form::part_label_for_test(copy_part part) const
	{
		return m_labels[index_of(part)];
	}

	std::string copy_task_form::title_error_for_test() const
	{
		return m_title.error->text().toUTF8();
	}

	void copy_task_form::create(bool open)
	{
		// One form, one copy: a double click or a second no-JavaScript submit
		// of the same form does nothing.
		if(m_spent)
		{
			return;
		}
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_ctx.check();
		if(!held)
		{
			return;
		}
		m_status.clear();
		clear_field_error(m_title);

		// Re-derived at the press, from what the re-check read.
		if(!permissions_for(*held, m_ctx.db.settings()).create_tasks)
		{
			m_status.report(not_permitted);
			return;
		}

		const auto title = text::trim_copy(m_title.control->valueText().toUTF8());
		if(title.empty())
		{
			set_field_error(m_title, std::string{title_required});
			m_status.report(check_fields);
			return;
		}

		const auto chosen = [this](copy_part part) {
			const auto* const s = m_parts[index_of(part)];
			return s != nullptr && s->isChecked();
		};
		copy_request request;
		request.source_id = m_source;
		request.title     = title;
		request.status    = all_statuses.at(
      static_cast<std::size_t>(std::max(dynamic_cast<Wt::WComboBox*>(m_column.control)->currentIndex(), 0)));
		request.type        = chosen(copy_part::type);
		request.description = chosen(copy_part::description);
		request.checklists  = chosen(copy_part::checklists);
		request.assignees   = chosen(copy_part::assignees);
		request.blockers    = chosen(copy_part::blockers);
		// Who may still be assigned, read now: someone demoted since the
		// form was drawn is left out without a word.
		for(const auto& member: m_ctx.users.list_users_with_capability(auth::actor::user(m_ctx.viewer_id),
		                                                               auth::capability::use_task_board))
		{
			request.eligible_assignees.push_back(member.id);
		}

		const auto made = m_ctx.db.copy_task(request, m_ctx.viewer_id);
		if(!made.has_value())
		{
			switch(made.error())
			{
			case task_error::not_found:
				m_status.report(source_gone);
				break;
			case task_error::review_locked:
				m_status.report(review_source);
				break;
			default:
				m_status.report(not_made);
				break;
			}
			return;
		}

		m_spent = true;
		if(m_on_created)
		{
			// Copied first: the host may clear the container this form sits in.
			const auto on_created = m_on_created;
			on_created(*made, open, title);
			return;
		}
		if(open)
		{
			Wt::WApplication::instance()->setInternalPath(task_path(*made), true);
			return;
		}
		m_status.announce("Copied as “" + title + "”.");
	}

	copy_task_page::copy_task_page(new_task_context ctx, long long source_id): m_ctx{ctx}, m_source{source_id}
	{
		setStyleClass("copy-task-page");
		const auto  source = m_ctx.db.find_task(m_source);
		auto* const back   = addNew<Wt::WAnchor>(ui::page_link(task_path(m_source)));
		ui::set_plain_text(back, "Back to " + (source.has_value() ? source->title : std::string{"the task"}));
		back->setStyleClass("new-task-back");
		m_status.attach(this, "copy-task-summary");
		m_holder = addNew<Wt::WContainerWidget>();
		add_form();
	}

	void copy_task_page::add_form()
	{
		m_holder->clear();
		auto* const form = m_holder->addNew<copy_task_form>(
		  m_ctx, m_source, copy_form_mode::page, m_status, [this](long long id, bool open, const std::string& title) {
			  if(open)
			  {
				  Wt::WApplication::instance()->setInternalPath(task_path(id), true);
				  return;
			  }
			  m_status.announce("Copied as “" + title + "”.");
			  // A fresh form for another copy; the one pressed is spent.
			  add_form();
			  if(Wt::WApplication::instance()->environment().ajax())
			  {
				  ui::focus_in_place({"copy-title"});
			  }
		  });
		// A plain page cannot select the title, only focus it on load.
		form->title_control()->setAttributeValue("autofocus", "autofocus");
	}
} // namespace tasks
