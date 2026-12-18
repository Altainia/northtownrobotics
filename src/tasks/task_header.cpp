// The task page's header (layout overhaul, goal 3): the breadcrumb, the
// title as the page's <h1>, the line under it, the Watch toggle and the "⋯"
// menu with Copy… and "Archive this task…" and their popups. Part of
// task_editor; see task_editor.hpp for the page as a whole.

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WEvent.h>

#include <chrono>
#include <map>
#include <string>

#include "display/date_format.hpp"
#include "paths.hpp"
#include "tasks/archive_form.hpp"
#include "tasks/board_roster.hpp"
#include "tasks/copy_task_form.hpp"
#include "tasks/permissions.hpp"
#include "tasks/task_editor.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/button.hpp"
#include "widgets/date_text.hpp"
#include "widgets/external_links.hpp"
#include "widgets/icons.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		Wt::WContainerWidget* add_tag(Wt::WContainerWidget* parent, const char* tag, const std::string& style)
		{
			auto* const box = parent->addNew<Wt::WContainerWidget>();
			box->setHtmlTagName(tag);
			box->setStyleClass(style);
			return box;
		}

		// The dates in words, in the reader's order: "November 9 to December
		// 18, 2026"; one end alone says which it is.
		std::string date_words(const Wt::WDate& start, const Wt::WDate& end, const display::date_format& f)
		{
			if(start.isValid() && end.isValid())
			{
				return display::date_range(ui::calendar_day(start), ui::calendar_day(end), f);
			}
			if(start.isValid())
			{
				return "Starts " + display::plain_date(ui::calendar_day(start), f);
			}
			if(end.isValid())
			{
				return "Ends " + display::plain_date(ui::calendar_day(end), f);
			}
			return {};
		}

		// The Watch toggle's two faces. The tick is decoration: the name is
		// "Watching", and aria-pressed says the rest.
		constexpr std::string_view watching_markup = R"(Watching <span aria-hidden="true">✓</span>)";
	} // namespace

	void task_editor::build_header(Wt::WContainerWidget* parent)
	{
		const bool popup = m_host == editor_host::popup;
		// In the popup the dialog's own <h2> is the heading and the board is
		// right behind it: no breadcrumb, no <h1> (m_crumb_title and
		// m_heading stay null, and every use checks).
		if(!popup)
		{
			auto* const crumbs = add_tag(parent, "nav", "task-breadcrumb");
			crumbs->setAttributeValue("aria-label", "Breadcrumb");
			auto* const board = crumbs->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::tasks_path}));
			ui::set_plain_text(board, "Task board");
			ui::add_text(crumbs, "›", "task-breadcrumb-sep")->setAttributeValue("aria-hidden", "true");
			m_crumb_title = ui::add_text(crumbs, m_loaded_title, "task-breadcrumb-current");
			m_crumb_title->setAttributeValue("aria-current", "page");
		}

		auto* const head   = add_tag(parent, "div", "task-page-head");
		auto* const titles = add_tag(head, "div", "task-page-titles");
		if(!popup)
		{
			// The page's one <h1>, showing the SAVED title: the Title field
			// is where it is typed, and the heading follows only a
			// successful save.
			m_heading = ui::add_heading(titles, "h1", m_loaded_title, "task-page-heading");
		}
		m_meta = add_tag(titles, "div", "task-meta");
		refresh_meta();
		if(popup)
		{
			// The task's own page, for sharing or a longer look, in a new
			// tab so the board and the popup stay as they are.
			auto* const full = titles->addNew<Wt::WAnchor>(ui::page_link(task_path(m_task_id)));
			full->setId("task-open-full-page");
			full->addStyleClass("task-open-full-page");
			ui::mark_new_tab(full, "Open full page");
		}

		auto* const actions = add_tag(head, "div", "task-page-actions");

		m_watch = ui::add_button(actions, "", ui::button_kind::secondary, "watch-toggle");
		m_watch->addStyleClass("task-watch");
		m_watch->clicked().connect(this, &task_editor::toggle_watch);
		update_watch_button();

		// The menu exists only for a viewer it has something for: Copy…
		// (create_tasks) and archiving (archive_tasks), each by its own
		// permission. A press re-derives the permission anyway (the copy
		// form's create, toggle_archive). A review task is archived only by
		// its draft (Publish, Discard draft, Delete) and is never copied: no
		// menu to offer.
		if((!m_permissions.archive_tasks && !m_permissions.create_tasks) || m_review_locked)
		{
			return;
		}

		// With JavaScript, "⋯" and its menu. Without, the menu's items stand
		// in its place: an icon button cannot submit the page's form
		// (add_icon_button makes it type="button", so it never posts a form
		// it sits in), and a menu nobody can open hides the item for good.
		actions
		  ->addNew<ui::scripted_slot>([this](Wt::WContainerWidget* slot) { build_more_menu(slot); },
		                              [this](Wt::WContainerWidget* slot) { build_more_plain(slot); })
		  ->setStyleClass("task-more-slot");
	}

	void task_editor::build_more_plain(Wt::WContainerWidget* slot)
	{
		if(m_permissions.create_tasks)
		{
			// The copy page, /tasks/<id>/copy.
			auto* const copy = slot->addNew<Wt::WAnchor>(ui::page_link(copy_task_path(m_task_id)));
			ui::set_plain_text(copy, "Copy…");
			copy->setId("task-copy");
			ui::style_as_button(copy, ui::button_kind::secondary);
			m_copy = copy;
		}
		if(!m_permissions.archive_tasks)
		{
			return;
		}
		if(m_loaded_archived)
		{
			m_archive_text     = "Unarchive this task";
			auto* const button = ui::add_button(slot, m_archive_text, ui::button_kind::secondary, "archive-toggle");
			button->clicked().connect(this, [this] { toggle_archive(false); });
			m_archive = button;
			return;
		}
		m_archive_text   = "Archive this task…";
		auto* const link = slot->addNew<Wt::WAnchor>(ui::page_link(archive_task_path(m_task_id)));
		ui::set_plain_text(link, m_archive_text);
		link->setId("archive-toggle");
		ui::style_as_button(link, ui::button_kind::secondary);
		m_archive = link;
	}

	void task_editor::build_more_menu(Wt::WContainerWidget* parent)
	{
		auto* const more = add_tag(parent, "div", "task-more");
		m_more_wrap      = more;
		m_more           = ui::add_icon_button(more, ui::icon::ellipsis, "More actions");
		m_more->setId("task-more");
		m_more->setAttributeValue("aria-expanded", "false");
		m_more->setAttributeValue("aria-controls", "task-more-menu");
		m_more->clicked().connect(this, &task_editor::toggle_more);

		m_more_menu = add_tag(more, "ul", "task-more-menu");
		m_more_menu->setId("task-more-menu");
		m_more_menu->hide();

		// Copy… first: it is offered on a live and an archived task alike,
		// and only when the editor holds the popup it opens (built in the
		// constructor, for the permissions the editor was drawn with).
		if(m_permissions.create_tasks && m_copy_dialog != nullptr)
		{
			auto* const item = add_tag(m_more_menu, "li", "");
			auto* const copy = ui::add_menu_item(item, {}, "task-copy");
			ui::set_plain_text(copy, "Copy…");
			copy->clicked().connect(this, &task_editor::open_copy);
			m_copy = copy;
		}

		if(m_permissions.archive_tasks)
		{
			auto* const item   = add_tag(m_more_menu, "li", "");
			auto* const button = ui::add_menu_item(item, {}, "archive-toggle");
			if(m_loaded_archived)
			{
				// Restoring loses nothing and needs no reason: it acts at once.
				m_archive_text = "Unarchive this task";
				button->clicked().connect(this, [this] { toggle_archive(false); });
			}
			else
			{
				// The popup, which asks for the optional reason.
				m_archive_text = "Archive this task…";
				button->clicked().connect(this, &task_editor::open_archive);
			}
			ui::set_plain_text(button, m_archive_text);
			m_archive = button;
		}

		// Escape closes the menu and returns focus to the "⋯", as a card's
		// does on the board. On the wrapper: right after the click that
		// opens it, focus is still on the button.
		more->keyWentDown().connect([this](const Wt::WKeyEvent& event) {
			if(event.key() == Wt::Key::Escape && m_more_menu != nullptr && !m_more_menu->isHidden())
			{
				close_more(true);
			}
		});
	}

	void task_editor::refresh_meta()
	{
		if(m_meta == nullptr)
		{
			return;
		}
		m_meta->clear();
		m_block_marks = nullptr;
		// Every path that adopts a row redraws this line, so the Status
		// select is put back to the stored status here too: a select left
		// on a status the task does not have reads as though it had moved.
		reset_status_select();

		ui::add_text(m_meta, status_label(m_loaded_status), "task-status-pill");
		if(m_loaded_archived)
		{
			ui::add_text(m_meta, "Archived", "task-status-pill task-archived-pill");
		}

		for(const auto& t: m_db.list_types())
		{
			if(t.id != m_loaded_type_id)
			{
				continue;
			}
			auto* const chip = ui::add_text(m_meta, t.name, "card-type");
			// is_valid_type_color guards the custom property as the board's
			// card does: a stored color with a `;` in it must not become CSS.
			// Without one the chip's border takes the brand color.
			if(is_valid_type_color(t.color))
			{
				chip->setAttributeValue("style", "--card-type-color: " + t.color);
			}
		}

		if(const auto dates = date_words(m_loaded_start_date, m_loaded_end_date, m_formats); !dates.empty())
		{
			ui::add_text(m_meta, dates, "task-meta-dates");
		}

		m_block_marks = add_tag(m_meta, "span", "task-block-marks");
		refresh_block_marks();
	}

	void task_editor::refresh_block_marks()
	{
		// The two blocking marks, in words. Same rule as the board's:
		// live_blockers() / holding_up(), so the two always agree.
		if(m_block_marks == nullptr)
		{
			return;
		}
		m_block_marks->clear();
		const auto blocked = m_db.live_blockers();
		const auto holding = m_db.holding_up();
		if(const auto b = blocked.find(m_task_id); b != blocked.end())
		{
			ui::add_text(m_block_marks, blocker_mark(static_cast<int>(b->second.size())), "task-blocked-mark");
		}
		if(const auto h = holding.find(m_task_id); h != holding.end())
		{
			ui::add_text(m_block_marks, holding_up_mark(h->second), "task-holding-up");
		}
	}

	void task_editor::toggle_watch()
	{
		if(m_watch == nullptr)
		{
			return;
		}
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;
		toggle_watch_checked(*held);
		m_settled.emit();
	}

	void task_editor::toggle_watch_checked(auth::capability_set held_caps)
	{
		const bool currently_watching = m_db.watch_for(m_viewer_id, m_task_id).watching();
		// The EXPLICIT path: set_watching stores `false` rather than deleting
		// the row, which is what makes an opt-out survive the next auto-watch
		// trigger (a create or an assignment). A person pressed a button.
		m_db.set_watching(m_viewer_id, m_task_id, !currently_watching);
		update_watch_button();
		rebuild_watchers();
	}

	void task_editor::update_watch_button()
	{
		if(m_watch == nullptr)
		{
			return;
		}
		const bool watching = m_db.watch_for(m_viewer_id, m_task_id).watching();
		if(watching)
		{
			// Constant markup; nothing a person typed reaches it.
			m_watch->setTextFormat(Wt::TextFormat::XHTML);
			m_watch->setText(Wt::WString::fromUTF8(std::string{watching_markup}));
		}
		else
		{
			ui::set_plain_text(m_watch, "Watch");
		}
		m_watch->setAttributeValue("aria-pressed", watching ? "true" : "false");
	}

	std::string task_editor::watch_button_text() const
	{
		if(m_watch == nullptr)
		{
			return {};
		}
		return m_db.watch_for(m_viewer_id, m_task_id).watching() ? "Watching ✓" : "Watch";
	}

	void task_editor::toggle_more()
	{
		if(m_more_menu == nullptr)
		{
			return;
		}
		const bool opening = m_more_menu->isHidden();
		m_more_menu->setHidden(!opening);
		m_more->setAttributeValue("aria-expanded", opening ? "true" : "false");
		if(opening && m_more_wrap != nullptr)
		{
			m_more_outside.arm(*m_more_wrap);
		}
		else
		{
			m_more_outside.disarm();
		}
	}

	void task_editor::close_more(bool refocus)
	{
		if(m_more_menu == nullptr)
		{
			return;
		}
		m_more_outside.disarm();
		m_more_menu->hide();
		m_more->setAttributeValue("aria-expanded", "false");
		if(refocus)
		{
			m_more->setFocus(true);
		}
	}

	void task_editor::open_archive()
	{
		if(m_dialog == nullptr || m_loaded_archived)
		{
			return;
		}
		close_more(false);

		auto* const content = m_dialog->content();
		content->clear();
		m_archive_form = nullptr;
		// One new div, so everything below it is written as HTML.
		auto* const holder = content->addNew<Wt::WContainerWidget>();
		m_dialog_status.attach(holder, "archive-dialog-summary", false);
		m_archive_form = holder->addNew<archive_form>(
		  m_task_id, m_loaded_title, archive_form_mode::popup, [this] { toggle_archive(true); }, m_site_url,
		  own_link_mode(), mention_names_json(board_roster(m_users, m_viewer_id), m_viewer_id));
		m_dialog->set_title("Archive this task?");
		m_dialog->open();
		// Focus returns to the "⋯" when the popup closes: the menu item that
		// opened it is hidden with the menu. After open(), which forgets any
		// target named for an earlier use.
		if(m_more != nullptr)
		{
			m_dialog->return_focus_to(*m_more);
		}
		if(auto* const first = dynamic_cast<Wt::WFormWidget*>(m_archive_form->first_control()))
		{
			first->setFocus();
		}
	}

	void task_editor::open_copy()
	{
		if(m_copy_dialog == nullptr)
		{
			return;
		}
		close_more(false);

		auto* const content = m_copy_dialog->content();
		content->clear();
		m_copy_form = nullptr;
		// One new div, so everything below it is written as HTML.
		auto* const holder = content->addNew<Wt::WContainerWidget>();
		m_copy_status.attach(holder, "task-copy-summary", false);
		// The form re-checks the sign-in and create_tasks at its press.
		m_copy_form = holder->addNew<copy_task_form>(
		  new_task_context{.db           = m_db,
		                   .users        = m_users,
		                   .capabilities = m_viewer_capabilities,
		                   .check        = m_check,
		                   .viewer_id    = m_viewer_id},
		  m_task_id, copy_form_mode::popup, m_copy_status,
		  [this](long long id, bool open, const std::string& title) { copied(id, open, title); });
		m_copy_dialog->set_title("Copy this task");
		m_copy_dialog->open();
		// Focus returns to the "⋯" when the popup closes, however it closes:
		// the menu item that opened it is hidden with the menu. After open(),
		// which forgets any target named for an earlier use.
		if(m_more != nullptr)
		{
			m_copy_dialog->return_focus_to(*m_more);
		}
		// The title, focused and wholly selected, so typing replaces it.
		if(auto* const title = m_copy_form->title_control())
		{
			title->setFocus();
			// In code points: Wt's setUnicodeSelectionRange turns them into the
			// browser's UTF-16 units, so an emoji is counted once here.
			title->setSelection(0, static_cast<int>(title->text().value().size()));
		}
	}

	void task_editor::copied(long long id, bool open, const std::string& title)
	{
		if(open)
		{
			// The copy's own page; this editor may be retired with the page,
			// so nothing of its own is touched after.
			Wt::WApplication::instance()->setInternalPath(task_path(id), true);
			return;
		}
		m_copy_dialog->close();
		m_status.announce("Copied as “" + title + "”.");
		// The quick look redraws its board, which shows the new card; this
		// editor and its popup stay as they are.
		if(const auto told = m_hooks.copied)
		{
			told(id);
		}
	}

	copy_task_form* task_editor::copy_form_for_test() const
	{
		return m_copy_dialog != nullptr && m_copy_dialog->is_open() ? m_copy_form : nullptr;
	}

	bool task_editor::copy_dialog_open_for_test() const
	{
		return m_copy_dialog != nullptr && m_copy_dialog->is_open();
	}

	void task_editor::toggle_archive(bool archive)
	{
		if(m_archive == nullptr && !(m_dialog != nullptr && m_dialog->is_open()))
		{
			return;
		}
		// ui::actor_check's call-site rule: nothing after a sign-out, the
		// popup included (the tab is already on /members).
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;
		if(toggle_archive_checked(archive, *held))
		{
			return;
		}
		m_settled.emit();
	}

	bool task_editor::toggle_archive_checked(bool archive, auth::capability_set held_caps)
	{
		const bool in_popup = m_dialog != nullptr && m_dialog->is_open() && m_archive_form != nullptr;
		const auto report   = [this, in_popup](const std::string& message) {
      m_status.report(message);
      if(in_popup)
      {
        m_dialog_status.report(message);
      }
		};

		m_status.clear();
		if(in_popup)
		{
			m_dialog_status.clear();
		}
		// The panel describes a CURRENT conflict: this path either leaves it
		// empty or repopulates it below.
		m_conflict_detail->clear();

		// Re-derived from the capabilities the re-check read and the CURRENT
		// settings, never m_permissions: a rendered control is not a held
		// permission.
		const auto fresh = permissions_for(held_caps, m_db.settings());
		if(!fresh.archive_tasks)
		{
			m_permissions = fresh;
			// Disabled, not removed: nothing typed is lost (the popup's reason
			// stays), and the control stops advertising an act it can only
			// have refused.
			if(m_archive != nullptr)
			{
				m_archive->setDisabled(true);
			}
			if(in_popup && m_archive_form->confirm_button() != nullptr)
			{
				m_archive_form->confirm_button()->setEnabled(false);
			}
			report("You do not have permission to archive this task.");
			return false;
		}

		if(archive == m_loaded_archived)
		{
			report(archive ? "This task is already archived. Reload the page to see it as it now stands."
			               : "This task is not archived. Reload the page to see it as it now stands.");
			return false;
		}

		// The reason travels WITH the archive, in one call: task_db writes it
		// inside the same transaction, so a refused archive leaves no
		// explanation standing for something that never happened. A blank
		// reason is no reason: task_db writes nothing for one.
		std::optional<archive_note> note;
		if(archive && in_popup)
		{
			note = archive_note_for(m_users, m_viewer_id, m_archive_form->reason());
		}

		const auto result = archive ? m_db.archive_task(m_task_id, m_loaded_version, m_viewer_id, note)
		                            : m_db.unarchive_task(m_task_id, m_loaded_version, m_viewer_id);
		if(result.has_value())
		{
			adopt_current_state(*result);
			if(archive && m_host == editor_host::popup)
			{
				// The board shows no archived task, so there is nothing to
				// rebuild: close this editor's own popup, then hand over.
				// The host closes the quick look, which may destroy this
				// editor while this handler is still running, so nothing
				// after the call may touch a member: the hook is copied to a
				// local first, and the caller returns at once on true.
				if(in_popup)
				{
					m_dialog->close();
				}
				const auto archived = m_hooks.archived;
				if(archived)
				{
					archived();
				}
				return true;
			}
			// The WHOLE page: the freeze decides the notice, the disabled
			// fields, whether a save bar exists, and the comment thread's
			// forms. The last act on this page's widgets before the close.
			rebuild();
			if(in_popup)
			{
				// The "⋯" that opened the popup was rebuilt: its replacement.
				if(m_more != nullptr)
				{
					m_dialog->return_focus_to(*m_more);
				}
				m_dialog->close();
			}
			// AFTER the rebuild: it replaced the status region.
			m_status.announce(archive ? "Task archived." : "Task unarchived.");
			return false;
		}

		if(result.error() == task_error::stale)
		{
			// The same surface a refused Save raises, from the same helper.
			const auto now = m_db.current_state(m_task_id);
			if(now)
			{
				adopt_current_state(*now);
				refresh_meta();
				refresh_unsaved();
			}
			report(std::string{archive ? "This task was not archived" : "This task was not unarchived"} +
			       ": someone else changed it while you had it open. Press the button again to act on their "
			       "version, or reload the page.");
			rebuild_conflict_detail(now);
			return false;
		}

		if(result.error() == task_error::review_locked)
		{
			report(std::string{review_locked_sentence});
			return false;
		}
		report(archive ? "This task could not be archived." : "This task could not be unarchived.");
		return false;
	}

	// ── Test seams for the header ─────────────────────────────────────────

	std::string task_editor::heading_text() const
	{
		return m_heading == nullptr ? std::string{} : m_heading->text().toUTF8();
	}

	std::string task_editor::breadcrumb_text() const
	{
		return m_crumb_title == nullptr ? std::string{} : "Task board › " + m_crumb_title->text().toUTF8();
	}

	std::string task_editor::meta_text_for_test() const
	{
		std::string out;
		if(m_meta == nullptr)
		{
			return out;
		}
		const auto append = [&out](const Wt::WWidget* widget, const auto& self) -> void {
			if(const auto* const text = dynamic_cast<const Wt::WText*>(widget))
			{
				out += text->text().toUTF8() + " | ";
			}
			if(const auto* const box = dynamic_cast<const Wt::WContainerWidget*>(widget))
			{
				for(int i = 0; i < box->count(); ++i)
				{
					self(box->widget(i), self);
				}
			}
		};
		append(m_meta, append);
		return out;
	}

	bool task_editor::has_archive_control() const
	{
		return m_archive != nullptr;
	}

	bool task_editor::archive_enabled_for_test() const
	{
		return m_archive != nullptr && m_archive->isEnabled();
	}

	std::string task_editor::archive_button_text() const
	{
		return m_archive == nullptr ? std::string{} : m_archive_text;
	}

	bool task_editor::more_menu_open_for_test() const
	{
		return m_more_menu != nullptr && !m_more_menu->isHidden();
	}

	void task_editor::press_more_for_test()
	{
		toggle_more();
	}

	void task_editor::open_archive_for_test()
	{
		open_archive();
	}

	bool task_editor::archive_dialog_open_for_test() const
	{
		return m_dialog != nullptr && m_dialog->is_open();
	}

	void task_editor::press_archive_for_test()
	{
		toggle_archive(!m_loaded_archived);
	}

	bool task_editor::has_archive_reason_control() const
	{
		return m_archive_form != nullptr && m_dialog != nullptr && m_dialog->is_open();
	}

	void task_editor::set_archive_reason_for_test(const std::string& reason)
	{
		if(has_archive_reason_control())
		{
			m_archive_form->set_reason(reason);
		}
	}

	bool task_editor::watching_for_test() const
	{
		return m_db.watch_for(m_viewer_id, m_task_id).watching();
	}

	void task_editor::press_watch_for_test()
	{
		toggle_watch();
	}
} // namespace tasks
