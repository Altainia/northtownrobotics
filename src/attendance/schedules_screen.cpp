#include "attendance/schedules_screen.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WFormWidget.h>

#include <utility>

#include "attendance/schedules_view.hpp"
#include "widgets/focus.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace attendance
{
	bool schedules_scripted()
	{
		return Wt::WApplication::instance()->environment().ajax();
	}

	Wt::WAnchor* add_row_header_link(Wt::WContainerWidget* row, const std::string& path, const std::string& label)
	{
		auto* const cell = row->addNew<Wt::WContainerWidget>();
		cell->setHtmlTagName("th");
		cell->setAttributeValue("scope", "row");
		auto* const link = cell->addNew<Wt::WAnchor>(ui::page_link(path));
		ui::set_plain_text(link, label);
		return link;
	}

	schedules_deps schedules_deps_of(const render_context& ctx, now_fn now)
	{
		return schedules_deps{.store        = *ctx.attendance,
		                      .users        = ctx.users,
		                      .formats      = ctx.formats,
		                      .now          = std::move(now),
		                      .check        = ui::make_actor_check(ctx),
		                      .carry_notice = ctx.carry_notice,
		                      .navigate     = ctx.navigate,
		                      .viewer       = ctx.session.user_id};
	}

	void say_schedules_carried(attendance_frame& frame, Wt::WContainerWidget& root, const render_context& ctx)
	{
		if(ctx.carried_notice.empty())
		{
			return;
		}
		frame.status().announce(ctx.carried_notice, ctx.carried_note);
		if(ctx.carried_focus.empty())
		{
			return;
		}
		auto* const target = root.findById(ctx.carried_focus);
		if(target == nullptr)
		{
			return;
		}
		if(dynamic_cast<Wt::WFormWidget*>(target) == nullptr && dynamic_cast<Wt::WAnchor*>(target) == nullptr)
		{
			target->setAttributeValue("tabindex", "-1");
		}
		if(schedules_scripted())
		{
			ui::focus_in_place({ctx.carried_focus});
			return;
		}
		target->setAttributeValue("autofocus", "autofocus");
	}

	schedules_screen_base::schedules_screen_base(schedules_deps deps, const std::string& status_id):
	  attendance_frame{tab::schedules, std::nullopt, status_id},
	  m_deps{std::move(deps)},
	  m_db{m_deps.store, people_from(m_deps.users)}
	{
		m_outer = body()->addNew<Wt::WContainerWidget>();
	}

	void schedules_screen_base::rebuild()
	{
		m_outer->clear();
		draw(m_outer->addNew<Wt::WContainerWidget>());
	}

	void schedules_screen_base::close_toward_summary(ui::modal_dialog* dialog)
	{
		if(dialog == nullptr || !dialog->is_open())
		{
			return;
		}
		if(status().summary() != nullptr)
		{
			dialog->return_focus_to(*status().summary());
		}
		dialog->close();
	}

	bool schedules_screen_base::may_write(ui::modal_dialog* dialog)
	{
		const auto checked = check_schedules_press(m_deps.check);
		if(checked.what == press_check::verdict::signed_out)
		{
			return false;
		}
		if(checked.what == press_check::verdict::refused)
		{
			close_toward_summary(dialog);
			m_controls = false;
			rebuild();
			report(checked.sentence);
			return false;
		}
		return true;
	}

	void schedules_screen_base::go_to(const std::string& path, const std::string& text, std::string_view focus_id,
	                                  ui::modal_dialog* dialog)
	{
		if(m_deps.carry_notice)
		{
			m_deps.carry_notice({.text = text, .focus_id = std::string{focus_id}, .note = {}});
		}
		if(dialog != nullptr && dialog->is_open())
		{
			dialog->close();
		}
		// The application's own navigation (render_context::navigate): a post
		// without JavaScript is answered with a 302 to `path` in this
		// session, which keeps the carried notice, and the page at `path` is
		// drawn in place of this screen.
		if(m_deps.navigate)
		{
			m_deps.navigate(path);
		}
	}
} // namespace attendance
