#include "tasks/new_task_form.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WDate.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "auth/user_db.hpp"
#include "tasks/assignee_picker.hpp"
#include "tasks/permissions.hpp"
#include "tasks/task_db.hpp"
#include "tasks/tasks_routes.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		// The board's own words before this form existed, kept: e2e and
		// people both know them.
		constexpr std::string_view title_required = "Title is required.";
		constexpr std::string_view not_permitted  = "You are no longer permitted to create tasks.";
		// task_editor.cpp's, for the same field.
		constexpr std::string_view bad_date     = "Enter a date like 2026-03-12, or leave it empty.";
		constexpr std::string_view check_fields = "This task was not created. Check the fields marked below.";

		Wt::WContainerWidget* add_tag(Wt::WContainerWidget* parent, const char* tag, const std::string& style)
		{
			auto* const box = parent->addNew<Wt::WContainerWidget>();
			box->setHtmlTagName(tag);
			box->setStyleClass(style);
			return box;
		}

		std::unique_ptr<Wt::WLineEdit> date_input()
		{
			auto edit = std::make_unique<Wt::WLineEdit>();
			edit->setAttributeValue("type", "date");
			edit->setAttributeValue("autocomplete", "off");
			return edit;
		}

		std::string text_of(const form_field& field)
		{
			return text::trim_copy(field.control->valueText().toUTF8());
		}

		Wt::WDate parse_date(const std::string& text)
		{
			return text.empty() ? Wt::WDate{} : Wt::WDate::fromString(Wt::WString::fromUTF8(text), "yyyy-MM-dd");
		}

		// Without JavaScript the page is one form: the browser's own
		// required-field check would stop this press before the server
		// could say what is missing in the site's own words.
		Wt::WPushButton* add_form_button(Wt::WContainerWidget* parent, const std::string& id, const std::string& label,
		                                 ui::button_kind kind)
		{
			auto* const button = ui::add_button(parent, label, kind, id);
			button->setAttributeValue("formnovalidate", "formnovalidate");
			return button;
		}
	} // namespace

	new_task_form::new_task_form(new_task_context ctx, std::optional<status> column, new_task_mode /*mode*/,
	                             status_region& status, created_fn on_created):
	  m_ctx{ctx}, m_status{status}, m_on_created{std::move(on_created)}
	{
		setStyleClass("new-task-form");

		// "task-title": the board's own id for this field before the popup,
		// which the e2e suite addresses it by.
		m_title = add_form_field(this, "task-title", "Title", std::make_unique<Wt::WLineEdit>(), true);

		auto* const grid = add_tag(this, "div", "new-task-grid");

		auto type_control = std::make_unique<Wt::WComboBox>();
		type_control->addItem("No type");
		m_type_ids.push_back(0);
		for(const auto& t: m_ctx.db.list_types())
		{
			type_control->addItem(Wt::WString::fromUTF8(t.name));
			m_type_ids.push_back(t.id);
		}
		m_type = add_form_field(grid, "task-type", "Type", std::move(type_control), false);

		auto column_control = std::make_unique<Wt::WComboBox>();
		int  chosen         = 0;
		for(std::size_t i = 0; i < all_statuses.size(); ++i)
		{
			column_control->addItem(std::string{status_label(all_statuses[i])});
			if(column == all_statuses[i])
			{
				chosen = static_cast<int>(i);
			}
		}
		column_control->setCurrentIndex(chosen);
		m_column = add_form_field(grid, "task-column", "Column", std::move(column_control), false);

		m_start = add_form_field(grid, "task-start", "Start", date_input(), false);
		m_end   = add_form_field(grid, "task-end", "End", date_input(), false);

		// The task page's own picker (assignee_picker.hpp): chips and "Add a
		// person…" with JavaScript, a checkbox list in a closed disclosure
		// without. Who may assign whom is the task page's rule for a task
		// nobody holds yet: oneself by self_assign_unassigned, anyone else by
		// reassign; create() asks again at the press.
		const auto                   perms = permissions_for(m_ctx.capabilities, m_ctx.db.settings());
		std::vector<assignee_option> options;
		for(const auto& member: m_ctx.users.list_users_with_capability(auth::actor::user(m_ctx.viewer_id),
		                                                               auth::capability::use_task_board))
		{
			options.push_back(assignee_option{.id         = member.id,
			                                  .name       = member.display_name,
			                                  .may_change = member.id == m_ctx.viewer_id ? perms.self_assign_unassigned
			                                                                             : perms.reassign});
		}
		m_assignees = addNew<assignee_picker>("task-assignees", std::move(options), std::vector<long long>{});
		m_assignees->addStyleClass("new-task-assignees");
		// The New task popup starts with nobody chosen, and the chips are its
		// only mark (ui::mark_popup_work): work while anyone is chosen, none
		// once the last chip goes, the typed fields judged as ever.
		m_assignees->changed().connect(
		  this, [this] { ui::mark_popup_work(*m_title.control, !m_assignees->selected().empty()); });

		auto* const actions = ui::add_form_actions(this);
		add_form_button(actions, "task-create-open", "Create and open", ui::button_kind::secondary)
		  ->clicked()
		  .connect([this] { create(true); });
		add_form_button(actions, "task-create", "Create", ui::button_kind::primary)->clicked().connect([this] {
			create(false);
		});
	}

	Wt::WWidget* new_task_form::first_control() const
	{
		return m_title.control;
	}

	void new_task_form::set_title_for_test(const std::string& title)
	{
		m_title.control->setValueText(Wt::WString::fromUTF8(title));
	}

	void new_task_form::set_type_for_test(long long type_id)
	{
		const auto found = std::ranges::find(m_type_ids, type_id);
		if(found != m_type_ids.end())
		{
			dynamic_cast<Wt::WComboBox*>(m_type.control)->setCurrentIndex(static_cast<int>(found - m_type_ids.begin()));
		}
	}

	void new_task_form::set_dates_for_test(const std::string& start, const std::string& end)
	{
		m_start.control->setValueText(Wt::WString::fromUTF8(start));
		m_end.control->setValueText(Wt::WString::fromUTF8(end));
	}

	void new_task_form::set_assignee_for_test(long long user_id, bool checked)
	{
		m_assignees->set_for_test(user_id, checked);
	}

	status new_task_form::chosen_column() const
	{
		const auto index = dynamic_cast<Wt::WComboBox*>(m_column.control)->currentIndex();
		return all_statuses.at(static_cast<std::size_t>(std::max(index, 0)));
	}

	std::string new_task_form::title_for_test() const
	{
		return m_title.control->valueText().toUTF8();
	}

	std::string new_task_form::title_error_for_test() const
	{
		return m_title.error->text().toUTF8();
	}

	void new_task_form::create(bool open)
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_ctx.check();
		if(!held)
		{
			return;
		}
		m_status.clear();
		clear_field_error(m_title);
		clear_field_error(m_type);
		clear_field_error(m_start);
		clear_field_error(m_end);

		// Re-derived at the press, from what the re-check read: a form
		// rendered before a coach's role changed must not create under the
		// old rules.
		const auto fresh = permissions_for(*held, m_ctx.db.settings());
		if(!fresh.create_tasks)
		{
			m_status.report(not_permitted);
			return;
		}
		for(const auto id: m_assignees->selected())
		{
			if(!(id == m_ctx.viewer_id ? fresh.self_assign_unassigned : fresh.reassign))
			{
				m_status.report("You are no longer permitted to make that assignment.");
				return;
			}
		}

		bool       refused = false;
		const auto title   = text_of(m_title);
		if(title.empty())
		{
			set_field_error(m_title, std::string{title_required});
			refused = true;
		}
		const auto start_text = text_of(m_start);
		const auto start      = parse_date(start_text);
		if(!start_text.empty() && !start.isValid())
		{
			set_field_error(m_start, std::string{bad_date});
			refused = true;
		}
		const auto end_text = text_of(m_end);
		const auto end      = parse_date(end_text);
		if(!end_text.empty() && !end.isValid())
		{
			set_field_error(m_end, std::string{bad_date});
			refused = true;
		}
		else if(start.isValid() && end.isValid() && end < start)
		{
			set_field_error(m_end, std::string{end_before_start});
			refused = true;
		}

		// A type deleted since the form was drawn is refused rather than
		// stored as an id that names nothing.
		const auto type_index = dynamic_cast<Wt::WComboBox*>(m_type.control)->currentIndex();
		const auto type_id =
		  type_index > 0 && static_cast<std::size_t>(type_index) < m_type_ids.size() ? m_type_ids[type_index] : 0;
		if(type_id != 0)
		{
			const auto types = m_ctx.db.list_types();
			if(std::ranges::none_of(types, [type_id](const task_type_entry& t) { return t.id == type_id; }))
			{
				set_field_error(m_type, "That type was deleted. Choose another.");
				refused = true;
			}
		}

		if(refused)
		{
			m_status.report(check_fields);
			return;
		}

		create_fields fields;
		fields.title        = title;
		fields.status       = chosen_column();
		fields.type_id      = type_id;
		fields.start_date   = start;
		fields.end_date     = end;
		fields.assignee_ids = m_assignees->selected();

		const auto id = m_ctx.db.create_task(fields, m_ctx.viewer_id);

		if(m_on_created)
		{
			// Copied first: the host may clear the dialog this form sits in.
			const auto on_created = m_on_created;
			on_created(id, open);
			return;
		}
		if(open)
		{
			Wt::WApplication::instance()->setInternalPath("/tasks/" + std::to_string(id), true);
			return;
		}
		reset();
		m_status.announce("Created.");
		m_title.control->setFocus();
	}

	void new_task_form::reset()
	{
		m_title.control->setValueText("");
		dynamic_cast<Wt::WComboBox*>(m_type.control)->setCurrentIndex(0);
		m_start.control->setValueText("");
		m_end.control->setValueText("");
		m_assignees->set_selected({});
	}

	new_task_page::new_task_page(new_task_context ctx, std::optional<status> column)
	{
		setStyleClass("new-task-page");
		auto* const back = addNew<Wt::WAnchor>(ui::page_link(std::string{paths::tasks_path}));
		ui::set_plain_text(back, "Back to the board");
		back->setStyleClass("new-task-back");
		m_status.attach(this, "new-task-summary");
		addNew<new_task_form>(ctx, column, new_task_mode::page, m_status, new_task_form::created_fn{});
	}
} // namespace tasks
