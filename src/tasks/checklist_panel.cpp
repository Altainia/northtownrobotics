// A task's checklists on the task page and in the quick look (spec
// 2026-12-17-checklists-copy-search-design.md, Part 1): the items, ticked,
// added, edited, deleted and moved, each written at once.

#include "checklist_panel.hpp"

#include <Wt/WApplication.h>
#include <Wt/WDateTime.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>

#include <algorithm>
#include <charconv>
#include <utility>

#include "auth/user_db.hpp"
#include "list_placement.hpp"
#include "tasks/checklist_rules.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/date_text.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/form_checkbox.hpp"
#include "widgets/icons.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		constexpr std::string_view no_longer_permitted = "You are no longer permitted to edit this task's details.";

		std::string checklist_id_of(long long checklist_id, std::string_view suffix = {})
		{
			return "checklist-" + std::to_string(checklist_id) + std::string{suffix};
		}

		std::string item_id_of(long long item_id, std::string_view suffix = {})
		{
			return "checklist-item-" + std::to_string(item_id) + std::string{suffix};
		}

		std::string quoted(const std::string& text)
		{
			return "“" + text + "”";
		}

		// A <label for> holding plain words, and optionally more words only a
		// screen reader hears.
		Wt::WContainerWidget* add_label(Wt::WContainerWidget* parent, const std::string& for_id,
		                                std::string_view shown, std::string_view hidden = {},
		                                std::string_view style = {})
		{
			auto* const label = parent->addNew<Wt::WContainerWidget>();
			label->setHtmlTagName("label");
			label->setAttributeValue("for", for_id);
			if(!style.empty())
			{
				label->setStyleClass(std::string{style});
			}
			if(!shown.empty())
			{
				ui::add_text(label, shown);
			}
			if(!hidden.empty())
			{
				ui::add_text(label, hidden, "visually-hidden");
			}
			return label;
		}
	} // namespace

	checklist_panel::checklist_panel(task_db& db, long long task_id, permissions viewer_permissions,
	                                 checklist_panel_deps deps):
	  m_db{db}, m_task_id{task_id}, m_permissions{viewer_permissions}, m_deps{std::move(deps)}
	{
		const auto task = m_db.find_task(m_task_id);
		// A review task has no checklists: nothing is drawn, not even the id.
		if(!task || task->review.has_value())
		{
			setHidden(true);
			return;
		}
		m_editable            = m_permissions.edit_details && !task->is_archived;
		const auto checklists = m_db.checklists_for(m_task_id);
		if(checklists.empty() && !m_editable)
		{
			setHidden(true);
			return;
		}

		m_drawn = true;
		setHtmlTagName("section");
		setId("task-checklists");
		setStyleClass("task-checklists");
		setAttributeValue("data-dirty-ignore", "");
		setAttributeValue("aria-labelledby", "task-checklists-heading");
		auto* const heading = ui::add_heading(this, "h" + std::to_string(m_deps.heading_level), "Checklists");
		heading->setId("task-checklists-heading");
		// Focusable by script only: where the focus goes when a checklist is deleted.
		heading->setAttributeValue("tabindex", "-1");
		m_heading = heading;
		m_menu_outside.pressed().connect([this] { close_menu(); });
		m_status.attach(this, "task-checklists-summary");
		if(!m_deps.in_popup)
		{
			// What a grip does, named by each grip's aria-describedby: with
			// scripts only, as the grips are. Never in the quick look, where
			// drag_gesture.js lifts nothing inside the open <dialog>. Built
			// whether or not the viewer may edit now, so grips drawn by a later
			// redraw always have a bridge; every drop is re-checked.
			addNew<ui::scripted_slot>(
			  [](Wt::WContainerWidget* slot) {
				  ui::add_paragraph(slot,
				                    "Drag to move it within its checklist, or press Space or Enter, then the arrow keys.",
				                    "visually-hidden")
				    ->setId("checklist-grip-help");
			  },
			  [](Wt::WContainerWidget*) {});
			// Outside m_list, which every redraw replaces: built once.
			addNew<checklist_drop_bridge>()->dropped().connect(
			  this, [this](const std::string& checklist, const std::string& item, int index, const std::string& build) {
				  drop_item(checklist, item, index, build);
			  });
		}
		draw_list();
	}

	// ---- Drawing ----

	void checklist_panel::draw_list()
	{
		// What was typed, kept across the redraw.
		std::map<long long, std::string> add_texts;
		for(const auto& [id, b]: m_blocks)
		{
			if(b.add_field != nullptr)
			{
				add_texts[id] = b.add_field->text().toUTF8();
			}
		}
		const auto edit_text = typed_edit();
		capture_names();
		capture_posted();
		close_menu();

		int index = -1;
		if(m_list != nullptr)
		{
			index = indexOf(m_list);
			removeWidget(m_list);
		}
		m_blocks.clear();
		m_add_area = nullptr;
		m_list     = index < 0 ? addNew<Wt::WContainerWidget>() : insertNew<Wt::WContainerWidget>(index);
		m_list->setStyleClass("checklists");

		const auto checklists = m_db.checklists_for(m_task_id);
		m_order.clear();
		for(const auto& c: checklists)
		{
			m_order.push_back(c.id);
		}
		const auto gone = [&](long long id) { return !std::ranges::contains(m_order, id); };
		if(m_rename && gone(m_rename->checklist_id))
		{
			m_rename.reset();
		}
		if(m_inline && gone(m_inline->checklist_id))
		{
			m_inline.reset();
		}
		if(m_edit && std::ranges::none_of(checklists, [&](const checklist_entry& c) {
			   return std::ranges::any_of(c.items, [&](const auto& i) { return i.id == m_edit->item_id; });
		   }))
		{
			// The item went: its typing goes to its checklist's add field.
			move_edit_words(add_texts[m_edit->checklist_id], edit_text);
			m_edit.reset();
		}
		for(const auto& c: checklists)
		{
			const auto found = add_texts.find(c.id);
			m_list->addWidget(make_block(c, found == add_texts.end() ? std::string{} : found->second, edit_text));
		}
		draw_add_area();
	}

	bool checklist_panel::redraw_checklist(long long checklist_id, const std::optional<std::string>& add_text)
	{
		const auto at = m_blocks.find(checklist_id);
		if(at == m_blocks.end() || m_list == nullptr)
		{
			draw_list();
			return m_blocks.contains(checklist_id);
		}
		std::string kept_add =
		  add_text.value_or(at->second.add_field != nullptr ? at->second.add_field->text().toUTF8() : std::string{});
		const auto edit_text = typed_edit();
		capture_names(checklist_id);
		capture_posted(checklist_id);
		if(m_menu_open == checklist_id)
		{
			close_menu();
		}

		std::optional<checklist_entry> fresh;
		for(auto& c: m_db.checklists_for(m_task_id))
		{
			if(c.id == checklist_id)
			{
				fresh = std::move(c);
				break;
			}
		}

		auto* const old   = at->second.container;
		const int   index = m_list->indexOf(old);
		if(m_edit && m_edit->checklist_id == checklist_id &&
		   (!fresh || std::ranges::none_of(fresh->items, [&](const auto& i) { return i.id == m_edit->item_id; })))
		{
			// The item went: its typing goes to the add field.
			if(fresh)
			{
				move_edit_words(kept_add, edit_text);
			}
			m_edit.reset();
		}
		m_blocks.erase(at);
		m_list->removeWidget(old);
		if(!fresh)
		{
			std::erase(m_order, checklist_id);
			if(m_rename && m_rename->checklist_id == checklist_id)
			{
				m_rename.reset();
			}
			if(m_inline && m_inline->checklist_id == checklist_id)
			{
				m_inline.reset();
			}
			return false;
		}
		m_list->insertWidget(index, make_block(*fresh, kept_add, edit_text));
		return true;
	}

	std::unique_ptr<Wt::WContainerWidget> checklist_panel::make_block(const checklist_entry&            c,
	                                                                  const std::string&                add_text,
	                                                                  const std::optional<std::string>& edit_text)
	{
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setId(checklist_id_of(c.id));
		container->setStyleClass("checklist");

		auto& b     = m_blocks[c.id];
		b           = block{};
		b.container = container.get();
		b.drawn     = c;

		auto* const header = container->addNew<Wt::WContainerWidget>();
		header->setStyleClass("checklist-header");
		if(m_editable && m_rename && m_rename->checklist_id == c.id)
		{
			draw_rename(header, c);
		}
		else
		{
			auto* const heading =
			  ui::add_heading(header, "h" + std::to_string(m_deps.heading_level + 1), c.name, "checklist-name");
			heading->setId(checklist_id_of(c.id, "-heading"));
			heading->setAttributeValue("tabindex", "-1");
		}
		b.count = ui::add_text(header, "", "checklist-count");
		b.count->setId(checklist_id_of(c.id, "-count"));
		set_count(b);
		if(m_editable)
		{
			// "⋯" and its menu need scripts; without them, the menu's actions
			// are plain buttons in the header.
			const auto checklist_id = c.id;
			header
			  ->addNew<ui::scripted_slot>(
			    [this, checklist_id](Wt::WContainerWidget* slot) { draw_menu(slot, checklist_id); },
			    [this, checklist_id](Wt::WContainerWidget* slot) { draw_plain_actions(slot, checklist_id); })
			  ->setStyleClass("checklist-more-slot");
		}
		if(m_editable && m_inline && m_inline->checklist_id == c.id)
		{
			draw_question(container.get(), c, m_inline->kind);
		}

		auto* const list = container->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setId(checklist_id_of(c.id, "-items"));
		list->setStyleClass("checklist-items");
		list->setAttributeValue("data-checklist-list", "");
		list->setAttributeValue("data-checklist-id", std::to_string(c.id));
		std::vector<long long> ids;
		for(const auto& item: c.items)
		{
			ids.push_back(item.id);
		}
		list->setAttributeValue("data-checklist-build", list_order::list_stamp(ids));
		for(std::size_t i = 0; i < c.items.size(); ++i)
		{
			draw_row(b, list, c.items[i], i, edit_text);
		}
		if(m_editable && !c.items.empty())
		{
			// A box ticked without scripts is a field of the page's form:
			// written only by Save ticks, never by another press's post.
			const auto checklist_id = c.id;
			const auto name         = c.name;
			container
			  ->addNew<ui::scripted_slot>([](Wt::WContainerWidget*) {},
			                              [this, checklist_id, name](Wt::WContainerWidget* slot) {
				                              auto* const actions = ui::add_form_actions(slot);
				                              auto* const save =
				                                ui::add_button(actions, "Save ticks", ui::button_kind::primary,
				                                               checklist_id_of(checklist_id, "-save-ticks"));
				                              ui::set_button_label(save, "Save ticks", "in " + name);
				                              save->clicked().connect([this, checklist_id] { save_ticks(checklist_id); });
			                              })
			  ->setStyleClass("checklist-save-ticks");
		}

		if(m_editable)
		{
			auto* const add = container->addNew<Wt::WContainerWidget>();
			add->setStyleClass("checklist-add field");
			const auto field_id = checklist_id_of(c.id, "-new");
			add_label(add, field_id, "Add an item", " to " + c.name);
			b.add_field = add->addNew<Wt::WTextArea>();
			b.add_field->setId(field_id);
			b.add_field->setRows(1);
			b.add_field->setAttributeValue("data-checklist-add", "");
			b.add_field->setText(Wt::WString::fromUTF8(add_text));
			auto* const actions = ui::add_form_actions(add);
			auto* const press =
			  ui::add_button(actions, "Add", ui::button_kind::secondary, checklist_id_of(c.id, "-add"));
			ui::set_button_label(press, "Add", "item to " + c.name);
			const auto checklist_id = c.id;
			press->clicked().connect([this, checklist_id] { add_items(checklist_id); });
		}
		return container;
	}

	void checklist_panel::draw_row(block& b, Wt::WContainerWidget* list, const checklist_item_entry& item,
	                               std::size_t index, const std::optional<std::string>& edit_text)
	{
		auto& r = b.rows[item.id];
		r       = row{};
		r.li    = list->addNew<Wt::WContainerWidget>();
		r.li->setHtmlTagName("li");
		r.li->setId(item_id_of(item.id));
		r.li->setStyleClass("checklist-item");
		r.li->setAttributeValue("data-checklist-item", std::to_string(item.id));
		if(m_editable && m_edit && m_edit->item_id == item.id)
		{
			// A Save compares with the text the edit was opened over. Only a
			// first draw (nothing typed yet) or the redraw after this edit's own
			// stale refusal takes the text as it is now: any other redraw keeps
			// it, so another tab's change since is still refused.
			if(m_edit->field == nullptr || m_edit->adopt_fresh)
			{
				m_edit->opened_with = item.text;
				m_edit->adopt_fresh = false;
			}
			draw_item_edit(r, item, edit_text.value_or(item.text));
			return;
		}
		draw_item_words(r, item, index, b.drawn.items.size());
	}

	void checklist_panel::draw_item_words(row& r, const checklist_item_entry& item, std::size_t index,
	                                      std::size_t count)
	{
		if(m_editable && !m_deps.in_popup && count >= 2)
		{
			// The grip, first: with scripts only (drag_gesture.js), never in
			// the quick look, and only where there is somewhere to go.
			const auto grip_id = item_id_of(item.id, "-grip");
			const auto text    = item.text;
			r.li
			  ->addNew<ui::scripted_slot>(
			    [grip_id, text](Wt::WContainerWidget* slot) {
				    auto* const grip = ui::add_icon_button(slot, ui::icon::grip_vertical, "Move " + text, "Drag to move");
				    grip->setId(grip_id);
				    grip->setAttributeValue("data-checklist-grip", "");
				    grip->setAttributeValue("aria-describedby", "checklist-grip-help");
			    },
			    [](Wt::WContainerWidget*) {})
			  ->setStyleClass("checklist-grip-slot");
		}
		const auto box_id = item_id_of(item.id, "-box");
		const auto by_id  = item_id_of(item.id, "-by");
		// A box drawn as a box: an item is ticked, not a setting turned on.
		auto* const box = r.li->addNew<ui::form_checkbox>();
		box->setId(box_id);
		// Compared at Save ticks with the box as posted; a box changed and not
		// saved is drawn as the person left it.
		if(const auto found = m_blocks.find(item.checklist_id); found != m_blocks.end())
		{
			found->second.drawn_ticks[item.id] = item.checked;
		}
		bool shown = item.checked;
		if(const auto posted = m_posted_ticks.find(item.id);
		   posted != m_posted_ticks.end() && !Wt::WApplication::instance()->environment().ajax())
		{
			if(posted->second == item.checked)
			{
				m_posted_ticks.erase(posted);
			}
			else
			{
				shown = posted->second;
			}
		}
		box->setChecked(shown);
		box->setEnabled(m_editable);
		box->setAttributeValue("data-dialog-ignore", "");
		box->setAttributeValue("aria-describedby", by_id);
		r.box = box;
		add_label(r.li, box_id, item.text, {}, "checklist-item-text");
		r.by = ui::add_text(r.li, by_text(item), "checklist-item-by");
		r.by->setId(by_id);

		const auto item_id = item.id;
		box->changed().connect([this, item_id] {
			// Without scripts a box is a field: Save ticks writes it.
			if(!Wt::WApplication::instance()->environment().ajax())
			{
				return;
			}
			for(const auto& [cid, b]: m_blocks)
			{
				const auto found = b.rows.find(item_id);
				if(found != b.rows.end() && found->second.box != nullptr)
				{
					tick(item_id, found->second.box->isChecked());
					return;
				}
			}
		});

		if(!m_editable)
		{
			return;
		}
		auto* const actions = r.li->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("checklist-item-actions");
		auto* const edit = ui::add_button(actions, "Edit", ui::button_kind::secondary, item_id_of(item.id, "-edit"),
		                                  ui::button_size::small);
		ui::set_button_label(edit, "Edit", item.text);
		edit->clicked().connect([this, item_id] { open_edit_on(item_id); });
		auto* const del = ui::add_button(actions, "Delete", ui::button_kind::destructive,
		                                 item_id_of(item.id, "-delete"), ui::button_size::small);
		ui::set_button_label(del, "Delete", item.text);
		del->clicked().connect([this, item_id] { delete_item(item_id); });
		// Move up and Move down keep their places: a row without one holds an
		// empty slot of its size, so every row's buttons line up.
		const auto empty_slot = [actions] {
			auto* const slot = actions->addNew<Wt::WContainerWidget>();
			slot->setStyleClass("checklist-move-slot");
			slot->setAttributeValue("aria-hidden", "true");
		};
		if(index == 0)
		{
			empty_slot();
		}
		if(index > 0)
		{
			auto* const up = ui::add_icon_button(actions, ui::icon::chevron_up, "Move " + item.text + " up", "Move up");
			up->setId(item_id_of(item.id, "-up"));
			up->clicked().connect([this, item_id] { move_item(item_id, -1); });
		}
		if(index + 1 < count)
		{
			auto* const down =
			  ui::add_icon_button(actions, ui::icon::chevron_down, "Move " + item.text + " down", "Move down");
			down->setId(item_id_of(item.id, "-down"));
			down->clicked().connect([this, item_id] { move_item(item_id, +1); });
		}
		else
		{
			empty_slot();
		}
	}

	void checklist_panel::draw_item_edit(row& r, const checklist_item_entry& item, const std::string& text)
	{
		r.li->addStyleClass("checklist-item-editing");
		const auto field_id = item_id_of(item.id, "-field");
		add_label(r.li, field_id, {}, "Edit " + item.text, "visually-hidden");
		auto* const field = r.li->addNew<Wt::WLineEdit>();
		field->setId(field_id);
		field->setStyleClass("checklist-item-field");
		field->setAttributeValue("data-checklist-edit", "");
		field->setText(Wt::WString::fromUTF8(text));
		m_edit->field = field;

		auto* const actions = ui::add_form_actions(r.li);
		auto* const cancel  = ui::add_button(actions, "Cancel", ui::button_kind::secondary,
		                                     item_id_of(item.id, "-cancel"), ui::button_size::small);
		cancel->clicked().connect([this] { cancel_edit(); });
		auto* const save = ui::add_button(actions, "Save", ui::button_kind::primary, item_id_of(item.id, "-save"),
		                                  ui::button_size::small);
		save->clicked().connect([this] { save_edit(); });
	}

	void checklist_panel::set_count(block& b)
	{
		ui::set_plain_text(b.count, checklist_count_text(b.drawn.done(), static_cast<int>(b.drawn.items.size())));
	}

	std::string checklist_panel::by_text(const checklist_item_entry& item) const
	{
		if(!item.checked)
		{
			return {};
		}
		return auth::display_name_for(m_deps.users, item.checked_by) + " · " +
		       ui::short_when(item.checked_at, m_deps.formats, m_deps.zone);
	}

	void checklist_panel::focus(const std::string& id)
	{
		m_focus_target = id;
		ui::focus_in_place({id});
	}

	void checklist_panel::move_edit_words(std::string& add_text, const std::optional<std::string>& edit_text)
	{
		if(!m_editable || !edit_text || text::is_blank(*edit_text) || *edit_text == m_edit->opened_with)
		{
			return;
		}
		if(text::is_blank(add_text))
		{
			add_text     = *edit_text;
			m_moved_note = "Your words were put in Add an item.";
		}
		else
		{
			add_text += "\n" + *edit_text;
			m_moved_note = "Your words were added at the end of Add an item, after what was there.";
		}
	}

	bool checklist_panel::has_id(const std::string& id) const
	{
		return find_id(*this, id);
	}

	bool checklist_panel::find_id(const Wt::WWidget& root, const std::string& id)
	{
		if(root.id() == id)
		{
			return true;
		}
		for(auto* const child: const_cast<Wt::WWidget&>(root).children())
		{
			if(child != nullptr && find_id(*child, id))
			{
				return true;
			}
		}
		return false;
	}

	void checklist_panel::focus_or_fallback(const std::string& id, long long checklist_id)
	{
		for(const auto& candidate: {id, checklist_id_of(checklist_id, "-new"),
		                            checklist_id_of(checklist_id, "-heading"), std::string{"task-checklists-heading"}})
		{
			if(has_id(candidate))
			{
				focus(candidate);
				return;
			}
		}
	}

	// ---- Presses ----

	std::optional<bool> checklist_panel::may_write()
	{
		const auto held = m_deps.check();
		if(!held)
		{
			return std::nullopt;
		}
		if(!m_editable)
		{
			return false;
		}
		if(!permissions_for(*held, m_db.settings()).edit_details)
		{
			m_editable = false;
			m_edit.reset();
			draw_list();
			m_status.report(no_longer_permitted);
			m_settled.emit();
			return false;
		}
		return true;
	}

	void checklist_panel::refused(checklist_error e, long long checklist_id, std::size_t room)
	{
		switch(e)
		{
		case checklist_error::stale:
			redraw_checklist(checklist_id);
			break;
		case checklist_error::archived:
		case checklist_error::review_locked:
		case checklist_error::not_found:
			m_editable = false;
			m_edit.reset();
			draw_list();
			break;
		default:
			break;
		}
		m_status.report(checklist_refusal(e, room), std::exchange(m_moved_note, {}));
		m_settled.emit();
	}

	void checklist_panel::tick(long long item_id, bool ticked)
	{
		long long   checklist_id = 0;
		const auto* drawn        = drawn_item(item_id, &checklist_id);
		if(drawn == nullptr)
		{
			return;
		}
		const auto allowed = may_write();
		if(!allowed)
		{
			return;
		}
		if(!*allowed)
		{
			return;
		}
		auto&      b      = m_blocks.at(checklist_id);
		const auto result = m_db.set_ticked(item_id, ticked, m_deps.viewer_id);
		if(!result)
		{
			// The box goes back to what is drawn, or the checklist is redrawn.
			if(auto found = b.rows.find(item_id); found != b.rows.end() && found->second.box != nullptr)
			{
				found->second.box->setChecked(drawn->checked);
			}
			refused(result.error(), checklist_id);
			return;
		}
		// Set in place, from the row as stored: who ticked it and when.
		for(const auto& c: m_db.checklists_for(m_task_id))
		{
			for(const auto& stored: c.items)
			{
				if(stored.id != item_id)
				{
					continue;
				}
				for(auto& item: b.drawn.items)
				{
					if(item.id == item_id)
					{
						item = stored;
					}
				}
				if(auto found = b.rows.find(item_id); found != b.rows.end() && found->second.by != nullptr)
				{
					ui::set_plain_text(found->second.by, by_text(stored));
				}
			}
		}
		set_count(b);
		m_status.clear();
		m_settled.emit();
	}

	void checklist_panel::add_items(long long checklist_id)
	{
		const auto found = m_blocks.find(checklist_id);
		if(found == m_blocks.end() || found->second.add_field == nullptr)
		{
			return;
		}
		// Nothing typed: Enter or Add does nothing, and says nothing.
		const auto typed = found->second.add_field->text().toUTF8();
		if(text::is_blank(typed))
		{
			return;
		}
		const auto allowed = may_write();
		if(!allowed || !*allowed)
		{
			return;
		}
		const auto lines = pasted_items(typed);
		if(lines.size() > 1)
		{
			// A paste: the line at fault is named, and nothing is added.
			for(std::size_t i = 0; i < lines.size(); ++i)
			{
				if(const auto item = checklist_item_from(lines[i]); !item)
				{
					m_status.report("Line " + std::to_string(i + 1) + ": " + checklist_refusal(item.error()));
					m_settled.emit();
					return;
				}
			}
		}
		const auto result = m_db.add_items(checklist_id, lines.empty() ? std::vector<std::string>{typed} : lines);
		if(!result)
		{
			std::size_t room = 0;
			if(result.error() == checklist_error::too_many_items)
			{
				for(const auto& c: m_db.checklists_for(m_task_id))
				{
					if(c.id == checklist_id && c.items.size() < items_per_checklist_max)
					{
						room = items_per_checklist_max - c.items.size();
					}
				}
			}
			refused(result.error(), checklist_id, room);
			return;
		}
		const auto added = result->size();
		if(!redraw_checklist(checklist_id, std::string{}))
		{
			m_settled.emit();
			return;
		}
		focus(checklist_id_of(checklist_id, "-new"));
		m_status.announce(added == 1 ? std::string{"Added."} : "Added " + std::to_string(added) + " items.",
		                  std::exchange(m_moved_note, {}));
		m_settled.emit();
	}

	void checklist_panel::open_edit_on(long long item_id)
	{
		long long   checklist_id = 0;
		const auto* drawn        = drawn_item(item_id, &checklist_id);
		if(drawn == nullptr)
		{
			return;
		}
		// One edit at a time: an open one holding typing stays open, and the
		// focus goes back to it, rather than its words being dropped.
		if(m_edit && (m_edit->item_id == item_id || has_draft_in_edit()))
		{
			focus_or_fallback(item_id_of(m_edit->item_id, "-field"), m_edit->checklist_id);
			return;
		}
		// Only reveals a field: nothing is written, so nothing is re-checked.
		const auto previous = m_edit ? std::optional<long long>{m_edit->checklist_id} : std::nullopt;
		m_edit              = open_edit{.item_id = item_id, .checklist_id = checklist_id, .opened_with = drawn->text};
		if(previous && *previous != checklist_id)
		{
			redraw_checklist(*previous);
		}
		// The open edit's field is drawn with the item's text as it is now.
		const bool shown = redraw_checklist(checklist_id);
		if(!m_edit || m_edit->field == nullptr)
		{
			// The item (or its checklist) went since it was drawn.
			m_edit.reset();
			if(shown)
			{
				focus_or_fallback(checklist_id_of(checklist_id, "-new"), checklist_id);
			}
			else
			{
				focus_or_fallback("task-checklists-heading", checklist_id);
			}
			m_status.report(checklist_stale_sentence, std::exchange(m_moved_note, {}));
			m_settled.emit();
			return;
		}
		focus(item_id_of(item_id, "-field"));
	}

	void checklist_panel::cancel_edit()
	{
		if(!m_edit)
		{
			return;
		}
		const auto item_id      = m_edit->item_id;
		const auto checklist_id = m_edit->checklist_id;
		m_edit.reset();
		redraw_checklist(checklist_id);
		focus_or_fallback(m_editable ? item_id_of(item_id, "-edit") : item_id_of(item_id, "-box"), checklist_id);
	}

	bool checklist_panel::has_draft_in_edit() const
	{
		const auto typed = typed_edit();
		return typed && *typed != m_edit->opened_with;
	}

	void checklist_panel::save_edit()
	{
		if(!m_edit || m_edit->field == nullptr)
		{
			return;
		}
		const auto allowed = may_write();
		if(!allowed || !*allowed)
		{
			return;
		}
		const auto item_id      = m_edit->item_id;
		const auto checklist_id = m_edit->checklist_id;
		const auto typed        = m_edit->field->text().toUTF8();
		const auto result       = m_db.edit_item(item_id, m_edit->opened_with, typed);
		if(!result)
		{
			// Reopened over the item as it is now, so a second Save is over that.
			m_edit->adopt_fresh = result.error() == checklist_error::stale;
			refused(result.error(), checklist_id);
			return;
		}
		m_edit.reset();
		redraw_checklist(checklist_id);
		focus_or_fallback(item_id_of(item_id, "-edit"), checklist_id);
		m_status.announce("Saved.", std::exchange(m_moved_note, {}));
		m_settled.emit();
	}

	void checklist_panel::delete_item(long long item_id)
	{
		long long   checklist_id = 0;
		const auto* drawn        = drawn_item(item_id, &checklist_id);
		if(drawn == nullptr)
		{
			return;
		}
		const auto allowed = may_write();
		if(!allowed || !*allowed)
		{
			return;
		}
		const auto  text  = drawn->text;
		const auto& items = m_blocks.at(checklist_id).drawn.items;
		// The next item's box, else the previous's, else the add field.
		std::vector<long long> after;
		std::vector<long long> before;
		bool                   past = false;
		for(const auto& item: items)
		{
			if(item.id == item_id)
			{
				past = true;
				continue;
			}
			(past ? after : before).push_back(item.id);
		}
		const auto result = m_db.delete_item(item_id, text);
		if(!result)
		{
			refused(result.error(), checklist_id);
			return;
		}
		if(redraw_checklist(checklist_id))
		{
			std::string target = checklist_id_of(checklist_id, "-new");
			const auto& now    = m_blocks.at(checklist_id).rows;
			if(const auto next = std::ranges::find_if(after, [&](long long id) { return now.contains(id); });
			   next != after.end())
			{
				target = item_id_of(*next, "-box");
			}
			else if(const auto prev = std::ranges::find_if(before.rbegin(), before.rend(),
			                                               [&](long long id) { return now.contains(id); });
			        prev != before.rend())
			{
				target = item_id_of(*prev, "-box");
			}
			focus(target);
		}
		m_status.announce("Deleted " + quoted(text) + ".", std::exchange(m_moved_note, {}));
		m_settled.emit();
	}

	void checklist_panel::move_item(long long item_id, int step)
	{
		long long   checklist_id = 0;
		const auto* drawn        = drawn_item(item_id, &checklist_id);
		if(drawn == nullptr)
		{
			return;
		}
		std::vector<long long> ids;
		std::size_t            from = 0;
		for(const auto& item: m_blocks.at(checklist_id).drawn.items)
		{
			if(item.id == item_id)
			{
				from = ids.size();
			}
			ids.push_back(item.id);
		}
		const auto to = static_cast<long long>(from) + step;
		if(to < 0 || to >= static_cast<long long>(ids.size()))
		{
			return;
		}
		move_item_to(item_id, checklist_id, static_cast<std::size_t>(to), ids, step);
	}

	void checklist_panel::move_item_to(long long item_id, long long checklist_id, std::size_t to,
	                                   const std::vector<long long>& drawn, std::optional<int> step)
	{
		const auto allowed = may_write();
		if(!allowed || !*allowed)
		{
			return;
		}
		const auto* item = drawn_item(item_id);
		if(item == nullptr)
		{
			return;
		}
		const auto text    = item->text;
		const auto grip_id = item_id_of(item_id, "-grip");
		const auto result  = m_db.move_item(item_id, to, drawn);
		if(!result)
		{
			if(step.has_value() || result.error() != checklist_error::stale)
			{
				refused(result.error(), checklist_id);
				return;
			}
			// A drop whose place has gone: the list goes back as stored now.
			redraw_checklist(checklist_id);
			focus_or_fallback(grip_id, checklist_id);
			m_status.report(std::string{list_order::stale_list_sentence}, std::exchange(m_moved_note, {}));
			m_settled.emit();
			return;
		}
		if(!redraw_checklist(checklist_id))
		{
			m_settled.emit();
			return;
		}
		const auto& now      = m_blocks.at(checklist_id).drawn.items;
		const auto  position = std::ranges::find_if(now, [&](const auto& i) { return i.id == item_id; });
		const auto  index    = static_cast<std::size_t>(position - now.begin());
		if(!step.has_value())
		{
			focus_or_fallback(grip_id, checklist_id);
		}
		else
		{
			// The same button, or the other one at an end.
			const bool  at_top    = index == 0;
			const bool  at_bottom = index + 1 >= now.size();
			std::string target    = item_id_of(item_id, *step < 0 ? "-up" : "-down");
			if(*step < 0 && at_top)
			{
				target = item_id_of(item_id, at_bottom ? "-box" : "-down");
			}
			else if(*step > 0 && at_bottom)
			{
				target = item_id_of(item_id, at_top ? "-box" : "-up");
			}
			focus(target);
		}
		m_status.announce("Moved " + quoted(text) + " to position " + std::to_string(index + 1) + " of " +
		                    std::to_string(now.size()) + ".",
		                  std::exchange(m_moved_note, {}));
		m_settled.emit();
	}

	void checklist_panel::drop_item(const std::string& checklist_text, const std::string& item_text, int index,
	                                const std::string& build)
	{
		const auto id_of_text = [](const std::string& text) -> std::optional<long long> {
			long long  id  = 0;
			const auto end = text.data() + text.size();
			if(text.empty() || text.front() == '+' || text.front() == '-' ||
			   std::from_chars(text.data(), end, id).ptr != end || id <= 0)
			{
				return std::nullopt;
			}
			return id;
		};
		const auto checklist_id = id_of_text(checklist_text);
		const auto item_id      = id_of_text(item_text);
		const auto drawn        = list_order::parse_list_stamp(build);
		if(!checklist_id || !item_id || !drawn || index < 0 || m_deps.in_popup)
		{
			return;
		}
		long long  owner = 0;
		const auto found = drawn_item(*item_id, &owner);
		if(found == nullptr || owner != *checklist_id)
		{
			return;
		}
		const auto at = std::ranges::find(*drawn, *item_id);
		if(at == drawn->end() || static_cast<std::size_t>(index) >= drawn->size())
		{
			return;
		}
		// Back in its own place: nothing to write, nothing to say.
		if(static_cast<std::size_t>(at - drawn->begin()) == static_cast<std::size_t>(index))
		{
			return;
		}
		move_item_to(*item_id, *checklist_id, static_cast<std::size_t>(index), *drawn, std::nullopt);
	}

	// ---- State ----

	std::optional<std::string> checklist_panel::typed_edit() const
	{
		if(!m_edit || m_edit->field == nullptr)
		{
			return std::nullopt;
		}
		return m_edit->field->text().toUTF8();
	}

	const checklist_item_entry* checklist_panel::drawn_item(long long item_id, long long* checklist_id) const
	{
		for(const auto& [id, b]: m_blocks)
		{
			for(const auto& item: b.drawn.items)
			{
				if(item.id == item_id)
				{
					if(checklist_id != nullptr)
					{
						*checklist_id = id;
					}
					return &item;
				}
			}
		}
		return nullptr;
	}

	bool checklist_panel::has_draft() const
	{
		for(const auto& [id, b]: m_blocks)
		{
			if(b.add_field != nullptr && !text::is_blank(b.add_field->text().toUTF8()))
			{
				return true;
			}
		}
		if(m_add_open)
		{
			const auto typed = m_add_field != nullptr ? m_add_field->text().toUTF8() : m_add_text;
			if(!text::is_blank(typed))
			{
				return true;
			}
		}
		if(m_rename)
		{
			const auto typed = m_rename->field != nullptr ? m_rename->field->text().toUTF8() : m_rename->text;
			if(typed != m_rename->drawn_name)
			{
				return true;
			}
		}
		return has_draft_in_edit();
	}

	// ---- Test seams ----

	void checklist_panel::type_new_item_for_test(long long checklist_id, const std::string& text)
	{
		if(const auto found = m_blocks.find(checklist_id); found != m_blocks.end() && found->second.add_field)
		{
			found->second.add_field->setText(Wt::WString::fromUTF8(text));
		}
	}

	void checklist_panel::add_item_for_test(long long checklist_id)
	{
		add_items(checklist_id);
	}

	void checklist_panel::tick_for_test(long long item_id, bool ticked)
	{
		for(auto& [id, b]: m_blocks)
		{
			if(const auto found = b.rows.find(item_id); found != b.rows.end() && found->second.box != nullptr)
			{
				found->second.box->setChecked(ticked);
				found->second.box->changed().emit();
				return;
			}
		}
	}

	void checklist_panel::open_edit_for_test(long long item_id)
	{
		open_edit_on(item_id);
	}

	void checklist_panel::type_edit_for_test(long long item_id, const std::string& text)
	{
		if(m_edit && m_edit->item_id == item_id && m_edit->field != nullptr)
		{
			m_edit->field->setText(Wt::WString::fromUTF8(text));
		}
	}

	void checklist_panel::save_edit_for_test(long long item_id)
	{
		if(m_edit && m_edit->item_id == item_id)
		{
			save_edit();
		}
	}

	void checklist_panel::delete_item_for_test(long long item_id)
	{
		delete_item(item_id);
	}

	void checklist_panel::drop_for_test(const std::string& checklist_id, const std::string& item_id, int index,
	                                    const std::string& build)
	{
		drop_item(checklist_id, item_id, index, build);
	}

	void checklist_panel::move_item_for_test(long long item_id, int step)
	{
		move_item(item_id, step);
	}

	std::string checklist_panel::summary_text() const
	{
		return m_status.summary() == nullptr ? std::string{} : m_status.summary()->text().toUTF8();
	}

	std::string checklist_panel::new_item_text_for_test(long long checklist_id) const
	{
		const auto found = m_blocks.find(checklist_id);
		return found == m_blocks.end() || found->second.add_field == nullptr
		         ? std::string{}
		         : found->second.add_field->text().toUTF8();
	}

	// ---- Checklists themselves: add, the "⋯" menu, rename, move, uncheck all, delete ----

	void checklist_panel::capture_names(std::optional<long long> only_checklist)
	{
		if(!only_checklist && m_add_field != nullptr)
		{
			m_add_text  = m_add_field->text().toUTF8();
			m_add_field = nullptr;
		}
		if(m_rename && m_rename->field != nullptr && (!only_checklist || *only_checklist == m_rename->checklist_id))
		{
			m_rename->text  = m_rename->field->text().toUTF8();
			m_rename->field = nullptr;
		}
	}

	void checklist_panel::draw_add_area()
	{
		if(m_list == nullptr)
		{
			return;
		}
		if(m_add_field != nullptr)
		{
			m_add_text  = m_add_field->text().toUTF8();
			m_add_field = nullptr;
		}
		if(m_add_area != nullptr)
		{
			m_list->removeWidget(m_add_area);
			m_add_area = nullptr;
		}
		if(!m_editable)
		{
			m_add_open = false;
			return;
		}
		const bool scripted = Wt::WApplication::instance()->environment().ajax();
		// Typing kept from before the page was upgraded stays open.
		if(scripted && !m_add_open && !text::is_blank(m_add_text))
		{
			m_add_open = true;
		}
		m_add_area = m_list->addNew<Wt::WContainerWidget>();
		m_add_area->setStyleClass("checklist-add-checklist");
		// Without scripts there is nothing to reveal: the name form is drawn open.
		if(!m_add_open && scripted)
		{
			ui::add_button(m_add_area, "+ Add checklist", ui::button_kind::secondary, "checklist-add-open")
			  ->clicked()
			  .connect([this] { open_add_checklist(); });
			return;
		}
		auto* const field_row = m_add_area->addNew<Wt::WContainerWidget>();
		field_row->setStyleClass("field");
		add_label(field_row, "checklist-add-name", "Checklist name");
		m_add_field = field_row->addNew<Wt::WLineEdit>();
		m_add_field->setId("checklist-add-name");
		m_add_field->setAttributeValue("data-checklist-name", "");
		m_add_field->setAttributeValue("data-checklist-enter", "checklist-add-confirm");
		m_add_field->setAttributeValue("data-checklist-escape", "checklist-add-cancel");
		m_add_field->setAttributeValue("aria-describedby", "checklist-add-name-error");
		m_add_field->setText(Wt::WString::fromUTF8(m_add_text));
		auto* const error = ui::add_text(field_row, "", "field-error");
		error->setId("checklist-add-name-error");
		auto* const actions = ui::add_form_actions(m_add_area);
		if(scripted)
		{
			ui::add_button(actions, "Cancel", ui::button_kind::secondary, "checklist-add-cancel")
			  ->clicked()
			  .connect([this] { cancel_add_checklist(); });
		}
		ui::add_button(actions, "Add checklist", ui::button_kind::primary, "checklist-add-confirm")
		  ->clicked()
		  .connect([this] { add_checklist(); });
	}

	void checklist_panel::draw_rename(Wt::WContainerWidget* header, const checklist_entry& c)
	{
		if(m_rename->adopt_fresh)
		{
			m_rename->drawn_name  = c.name;
			m_rename->adopt_fresh = false;
		}
		auto* const form = header->addNew<Wt::WContainerWidget>();
		form->setStyleClass("checklist-rename field");
		const auto field_id = checklist_id_of(c.id, "-name");
		add_label(form, field_id, "Name of " + m_rename->drawn_name);
		auto* const field = form->addNew<Wt::WLineEdit>();
		field->setId(field_id);
		field->setAttributeValue("data-checklist-name", "");
		field->setAttributeValue("data-checklist-enter", checklist_id_of(c.id, "-rename-save"));
		field->setAttributeValue("data-checklist-escape", checklist_id_of(c.id, "-rename-cancel"));
		field->setAttributeValue("aria-describedby", field_id + "-error");
		field->setText(Wt::WString::fromUTF8(m_rename->text));
		m_rename->field   = field;
		auto* const error = ui::add_text(form, "", "field-error");
		error->setId(field_id + "-error");
		auto* const actions = ui::add_form_actions(form);
		ui::add_button(actions, "Cancel", ui::button_kind::secondary, checklist_id_of(c.id, "-rename-cancel"),
		               ui::button_size::small)
		  ->clicked()
		  .connect([this] { cancel_rename(); });
		ui::add_button(actions, "Save", ui::button_kind::primary, checklist_id_of(c.id, "-rename-save"),
		               ui::button_size::small)
		  ->clicked()
		  .connect([this] { save_rename(); });
	}

	void checklist_panel::draw_menu(Wt::WContainerWidget* slot, long long checklist_id)
	{
		const auto found = m_blocks.find(checklist_id);
		if(found == m_blocks.end())
		{
			return;
		}
		auto&       b    = found->second;
		const auto& name = b.drawn.name;
		auto* const wrap = slot->addNew<Wt::WContainerWidget>();
		wrap->setStyleClass("checklist-more");
		wrap->setAttributeValue("data-checklist-more", "");
		b.more_wrap = wrap;
		b.more      = ui::add_icon_button(wrap, ui::icon::ellipsis, "Actions for " + name, "Actions");
		b.more->setId(checklist_id_of(checklist_id, "-more"));
		b.more->setAttributeValue("aria-expanded", "false");
		b.more->setAttributeValue("aria-controls", checklist_id_of(checklist_id, "-menu"));
		b.more->clicked().connect([this, checklist_id] { toggle_menu(checklist_id); });

		b.menu = wrap->addNew<Wt::WContainerWidget>();
		b.menu->setHtmlTagName("ul");
		b.menu->setId(checklist_id_of(checklist_id, "-menu"));
		b.menu->setStyleClass("checklist-menu");
		b.menu->setAttributeValue("data-checklist-menu", "");
		b.menu->hide();
		const auto item = [&](std::string_view label, std::string_view suffix, std::function<void()> act) {
			auto* const li = b.menu->addNew<Wt::WContainerWidget>();
			li->setHtmlTagName("li");
			ui::add_menu_item(li, label, checklist_id_of(checklist_id, suffix))->clicked().connect(std::move(act));
			return li;
		};
		item("Rename…", "-rename", [this, checklist_id] { open_rename(checklist_id); });
		const auto at = std::ranges::find(m_order, checklist_id);
		if(at != m_order.begin() && at != m_order.end())
		{
			item("Move up", "-move-up", [this, checklist_id] { move_checklist(checklist_id, -1); });
		}
		if(at != m_order.end() && at + 1 != m_order.end())
		{
			item("Move down", "-move-down", [this, checklist_id] { move_checklist(checklist_id, +1); });
		}
		// Always drawn, shown only while an item is ticked: a tick changes the
		// count in place, and Wt cannot add a button to this menu in an update.
		b.uncheck_item = item("Uncheck all…", "-uncheck-all",
		                      [this, checklist_id] { ask(checklist_id, question_kind::uncheck_all); });
		b.uncheck_item->setHidden(b.drawn.done() == 0);
		item("Delete checklist…", "-delete",
		     [this, checklist_id] { ask(checklist_id, question_kind::delete_checklist); });
	}

	void checklist_panel::toggle_menu(long long checklist_id)
	{
		const bool was_open = m_menu_open == checklist_id;
		close_menu();
		if(was_open)
		{
			return;
		}
		const auto found = m_blocks.find(checklist_id);
		if(found == m_blocks.end() || found->second.menu == nullptr)
		{
			return;
		}
		if(found->second.uncheck_item != nullptr)
		{
			found->second.uncheck_item->setHidden(found->second.drawn.done() == 0);
		}
		found->second.menu->show();
		found->second.more->setAttributeValue("aria-expanded", "true");
		m_menu_outside.arm(*found->second.more_wrap, true); // Tab out of it closes it too
		m_menu_open = checklist_id;
	}

	void checklist_panel::close_menu()
	{
		m_menu_outside.disarm();
		if(!m_menu_open)
		{
			return;
		}
		const auto found = m_blocks.find(*std::exchange(m_menu_open, std::nullopt));
		if(found != m_blocks.end() && found->second.menu != nullptr)
		{
			found->second.menu->hide();
			found->second.more->setAttributeValue("aria-expanded", "false");
		}
	}

	void checklist_panel::refuse_name(const std::string& field_id, checklist_error e)
	{
		const auto sentence = checklist_refusal(e);
		auto*      field    = dynamic_cast<Wt::WLineEdit*>(findById(field_id));
		auto*      error    = dynamic_cast<Wt::WText*>(findById(field_id + "-error"));
		if(field != nullptr)
		{
			field->setAttributeValue("aria-invalid", "true");
			field->addStyleClass("has-error");
		}
		if(error != nullptr)
		{
			ui::set_plain_text(error, sentence);
		}
		m_status.report(sentence);
		m_settled.emit();
	}

	// "+ Add checklist": reveals the name field in place; nothing is written.
	void checklist_panel::open_add_checklist()
	{
		if(!m_editable)
		{
			return;
		}
		if(!m_add_open)
		{
			m_add_open = true;
			m_add_text.clear();
			draw_add_area();
		}
		focus("checklist-add-name");
	}

	void checklist_panel::cancel_add_checklist()
	{
		m_add_open = false;
		m_add_text.clear();
		m_add_field = nullptr;
		draw_add_area();
		focus_or_fallback("checklist-add-open", 0);
	}

	void checklist_panel::add_checklist()
	{
		if(m_add_field == nullptr)
		{
			return;
		}
		const auto allowed = may_write();
		if(!allowed || !*allowed)
		{
			return;
		}
		const auto typed  = m_add_field->text().toUTF8();
		const auto result = m_db.add_checklist(m_task_id, typed, m_deps.viewer_id);
		if(!result)
		{
			switch(result.error())
			{
			case checklist_error::blank_name:
			case checklist_error::name_too_long:
			case checklist_error::too_many_checklists:
				refuse_name("checklist-add-name", result.error());
				return;
			default:
				refused(result.error(), 0);
				return;
			}
		}
		m_add_open = false;
		m_add_text.clear();
		m_add_field = nullptr;
		draw_list();
		focus_or_fallback(checklist_id_of(*result, "-new"), *result);
		std::string name;
		if(const auto found = m_blocks.find(*result); found != m_blocks.end())
		{
			name = found->second.drawn.name;
		}
		m_status.announce("Added the checklist " + quoted(std::as_const(name)) + ".", std::exchange(m_moved_note, {}));
		if(m_deps.history_changed)
		{
			m_deps.history_changed();
		}
		m_settled.emit();
	}

	void checklist_panel::open_rename(long long checklist_id)
	{
		close_menu();
		const auto found = m_blocks.find(checklist_id);
		if(found == m_blocks.end() || !m_editable)
		{
			return;
		}
		capture_names(m_rename ? std::optional<long long>{m_rename->checklist_id} : std::nullopt);
		// One rename at a time: an open one holding typing keeps it.
		if(m_rename && m_rename->checklist_id != checklist_id && m_rename->text != m_rename->drawn_name)
		{
			redraw_checklist(m_rename->checklist_id);
			focus_or_fallback(checklist_id_of(m_rename->checklist_id, "-name"), m_rename->checklist_id);
			return;
		}
		if(!m_rename || m_rename->checklist_id != checklist_id)
		{
			const auto  previous = m_rename ? std::optional<long long>{m_rename->checklist_id} : std::nullopt;
			const auto& name     = found->second.drawn.name;
			m_rename             = rename_state{.checklist_id = checklist_id, .drawn_name = name, .text = name};
			if(previous)
			{
				redraw_checklist(*previous);
			}
		}
		redraw_checklist(checklist_id);
		focus_or_fallback(checklist_id_of(checklist_id, "-name"), checklist_id);
	}

	void checklist_panel::cancel_rename()
	{
		if(!m_rename)
		{
			return;
		}
		const auto checklist_id = m_rename->checklist_id;
		m_rename.reset();
		redraw_checklist(checklist_id);
		focus_or_fallback(actions_focus(checklist_id, "-rename"), checklist_id);
	}

	void checklist_panel::save_rename()
	{
		if(!m_rename || m_rename->field == nullptr)
		{
			return;
		}
		const auto allowed = may_write();
		if(!allowed || !*allowed)
		{
			return;
		}
		const auto checklist_id = m_rename->checklist_id;
		const auto typed        = m_rename->field->text().toUTF8();
		const auto result       = m_db.rename_checklist(checklist_id, m_rename->drawn_name, typed, m_deps.viewer_id);
		if(!result)
		{
			switch(result.error())
			{
			case checklist_error::blank_name:
			case checklist_error::name_too_long:
				refuse_name(checklist_id_of(checklist_id, "-name"), result.error());
				return;
			default:
				// Reopened over the name as it is now, so a second Save is over that.
				m_rename->adopt_fresh = result.error() == checklist_error::stale;
				refused(result.error(), checklist_id);
				return;
			}
		}
		m_rename.reset();
		redraw_checklist(checklist_id);
		focus_or_fallback(actions_focus(checklist_id, "-rename"), checklist_id);
		std::string name;
		if(const auto found = m_blocks.find(checklist_id); found != m_blocks.end())
		{
			name = found->second.drawn.name;
		}
		m_status.announce("Renamed the checklist to " + quoted(std::as_const(name)) + ".",
		                  std::exchange(m_moved_note, {}));
		if(m_deps.history_changed)
		{
			m_deps.history_changed();
		}
		m_settled.emit();
	}

	void checklist_panel::move_checklist(long long checklist_id, int step)
	{
		close_menu();
		const auto found = m_blocks.find(checklist_id);
		if(found == m_blocks.end())
		{
			return;
		}
		const auto allowed = may_write();
		if(!allowed || !*allowed)
		{
			return;
		}
		const auto name = found->second.drawn.name;
		const auto at   = std::ranges::find(m_order, checklist_id);
		const auto to   = (at - m_order.begin()) + step;
		if(to < 0 || to >= static_cast<long long>(m_order.size()))
		{
			return;
		}
		const auto drawn  = m_order;
		const auto result = m_db.move_checklist(checklist_id, static_cast<std::size_t>(to), drawn);
		if(!result)
		{
			if(result.error() != checklist_error::stale)
			{
				refused(result.error(), checklist_id);
				return;
			}
			// The order moved on elsewhere: every block and menu is drawn
			// again in the order stored now, so the next move works on it.
			draw_list();
			focus_or_fallback(actions_focus(checklist_id, step < 0 ? "-move-up" : "-move-down"), checklist_id);
			m_status.report(checklist_refusal(result.error()), std::exchange(m_moved_note, {}));
			m_settled.emit();
			return;
		}
		draw_list();
		const auto now = std::ranges::find(m_order, checklist_id);
		// The same button, or the other one at an end.
		std::string target = actions_focus(checklist_id, step < 0 ? "-move-up" : "-move-down");
		if(!has_id(target))
		{
			target = actions_focus(checklist_id, step < 0 ? "-move-down" : "-move-up");
		}
		focus_or_fallback(target, checklist_id);
		if(now == m_order.end())
		{
			m_settled.emit();
			return;
		}
		m_status.announce("Moved " + quoted(std::as_const(name)) + " to position " +
		                    std::to_string(now - m_order.begin() + 1) + " of " + std::to_string(m_order.size()) + ".",
		                  std::exchange(m_moved_note, {}));
		m_settled.emit();
	}

	ui::confirmation checklist_panel::question_for(const checklist_entry& c, question_kind kind)
	{
		const auto checklist_id = c.id;
		if(kind == question_kind::uncheck_all)
		{
			return ui::confirmation{
			  .question     = "Uncheck every item in " + c.name + "?",
			  .explanation  = "Every item ticked now is unticked, including any ticked since you opened this page.",
			  .safe_label   = "Cancel",
			  .action_label = "Uncheck all",
			  .action_kind  = ui::button_kind::destructive,
			  .id           = "checklist-uncheck",
			  .on_confirm   = [this, checklist_id](const std::string&) { uncheck_all(checklist_id); },
			};
		}
		const auto  count       = c.items.size();
		std::string explanation = count == 0 ? std::string{"It holds no items."}
		                          : count == 1
		                            ? std::string{"It holds 1 item. It is deleted with it."}
		                            : "It holds " + std::to_string(count) + " items. They are deleted with it.";
		return ui::confirmation{
		  .question     = "Delete the checklist " + c.name + "?",
		  .explanation  = std::move(explanation),
		  .safe_label   = "Cancel",
		  .action_label = "Delete checklist",
		  .action_kind  = ui::button_kind::destructive,
		  .id           = "checklist-delete",
		  .on_confirm   = [this, checklist_id](const std::string&) { delete_checklist(checklist_id); },
		};
	}

	// A menu item: asks first, in the screen's popup or, without one, in place.
	// Only a question is drawn, so nothing is re-checked until its answer.
	void checklist_panel::ask(long long checklist_id, question_kind kind)
	{
		close_menu();
		const auto found = m_blocks.find(checklist_id);
		if(found == m_blocks.end())
		{
			return;
		}
		if(m_deps.confirm != nullptr && found->second.more != nullptr)
		{
			m_deps.confirm->ask(question_for(found->second.drawn, kind), *found->second.more);
			return;
		}
		const auto previous = m_inline ? std::optional<long long>{m_inline->checklist_id} : std::nullopt;
		m_inline            = inline_question{.checklist_id = checklist_id, .kind = kind};
		if(previous && *previous != checklist_id)
		{
			redraw_checklist(*previous);
		}
		redraw_checklist(checklist_id);
	}

	void checklist_panel::draw_question(Wt::WContainerWidget* container, const checklist_entry& c,
	                                    question_kind kind)
	{
		auto       question     = question_for(c, kind);
		const auto checklist_id = c.id;
		question.on_cancel      = [this, checklist_id, kind] {
      m_inline.reset();
      redraw_checklist(checklist_id);
      focus_or_fallback(
        actions_focus(checklist_id, kind == question_kind::uncheck_all ? "-uncheck-all" : "-delete"),
        checklist_id);
		};
		ui::add_inline_confirmation(container, std::move(question), ui::inline_focus::safe)
		  ->addStyleClass("checklist-question");
	}

	void checklist_panel::focus_after_question()
	{
		if(m_deps.confirm != nullptr)
		{
			m_deps.confirm->focus_after(m_status, m_heading);
		}
	}

	void checklist_panel::uncheck_all(long long checklist_id)
	{
		m_inline.reset();
		const auto allowed = may_write();
		if(!allowed)
		{
			return;
		}
		if(!*allowed)
		{
			focus_after_question();
			return;
		}
		const auto result = m_db.uncheck_all(checklist_id);
		if(!result)
		{
			refused(result.error(), checklist_id);
			focus_after_question();
			return;
		}
		forget_posted(checklist_id);
		redraw_checklist(checklist_id);
		m_status.announce(*result == 1 ? std::string{"Unchecked 1 item."}
		                               : "Unchecked " + std::to_string(*result) + " items.",
		                  std::exchange(m_moved_note, {}));
		const auto found = m_blocks.find(checklist_id);
		if(m_deps.confirm != nullptr && m_deps.confirm->is_open())
		{
			m_deps.confirm->focus_after(m_status, found == m_blocks.end() ? nullptr : found->second.more);
		}
		else
		{
			focus_or_fallback(actions_focus(checklist_id, "-rename"), checklist_id);
		}
		m_settled.emit();
	}

	void checklist_panel::delete_checklist(long long checklist_id)
	{
		m_inline.reset();
		const auto found = m_blocks.find(checklist_id);
		if(found == m_blocks.end())
		{
			focus_after_question();
			return;
		}
		const auto allowed = may_write();
		if(!allowed)
		{
			return;
		}
		if(!*allowed)
		{
			focus_after_question();
			return;
		}
		// What the question named: a rename or an item added since is refused.
		const auto name = found->second.drawn.name;
		const auto result =
		  m_db.delete_checklist(checklist_id, name, found->second.drawn.items.size(), m_deps.viewer_id);
		if(!result)
		{
			// stale (renamed, or items added or removed, since the question
			// was asked): the checklist is redrawn as it is now and said.
			refused(result.error(), checklist_id);
			focus_after_question();
			return;
		}
		if(m_rename && m_rename->checklist_id == checklist_id)
		{
			m_rename.reset();
		}
		if(m_edit && m_edit->checklist_id == checklist_id)
		{
			m_edit.reset();
		}
		forget_posted(checklist_id);
		draw_list();
		m_status.announce("Deleted the checklist " + quoted(std::as_const(name)) + ".",
		                  std::exchange(m_moved_note, {}));
		if(m_deps.confirm != nullptr && m_deps.confirm->is_open())
		{
			m_deps.confirm->focus_after(m_status, m_heading);
		}
		else
		{
			focus("task-checklists-heading");
		}
		if(m_deps.history_changed)
		{
			m_deps.history_changed();
		}
		m_settled.emit();
	}

	// ---- Test seams: checklists ----

	void checklist_panel::open_add_checklist_for_test()
	{
		open_add_checklist();
	}

	void checklist_panel::type_checklist_name_for_test(const std::string& name)
	{
		if(m_add_field != nullptr)
		{
			m_add_field->setText(Wt::WString::fromUTF8(name));
		}
	}

	void checklist_panel::add_checklist_for_test()
	{
		add_checklist();
	}

	void checklist_panel::open_menu_for_test(long long checklist_id)
	{
		toggle_menu(checklist_id);
	}

	void checklist_panel::rename_for_test(long long checklist_id, const std::string& name)
	{
		if(!m_rename || m_rename->checklist_id != checklist_id)
		{
			open_rename(checklist_id);
		}
		if(m_rename && m_rename->field != nullptr)
		{
			m_rename->field->setText(Wt::WString::fromUTF8(name));
			save_rename();
		}
	}

	void checklist_panel::move_checklist_for_test(long long checklist_id, int step)
	{
		move_checklist(checklist_id, step);
	}

	namespace
	{
		// The menu item `suffix` of the checklist, pressed; then the question's
		// action, in the popup or in place.
		void press_and_answer(checklist_panel& panel, ui::confirm_popup* popup, long long checklist_id,
		                      std::string_view suffix, const std::string& question_id)
		{
			auto* const item = dynamic_cast<Wt::WPushButton*>(panel.findById(checklist_id_of(checklist_id, suffix)));
			if(item == nullptr)
			{
				return;
			}
			item->clicked().emit(Wt::WMouseEvent{});
			Wt::WWidget& root   = popup != nullptr ? static_cast<Wt::WWidget&>(*popup) : panel;
			auto* const  action = dynamic_cast<Wt::WPushButton*>(root.findById(question_id + "-action"));
			if(action != nullptr)
			{
				action->clicked().emit(Wt::WMouseEvent{});
			}
		}
	} // namespace

	void checklist_panel::uncheck_all_for_test(long long checklist_id)
	{
		press_and_answer(*this, m_deps.confirm, checklist_id, "-uncheck-all", "checklist-uncheck");
	}

	void checklist_panel::delete_checklist_for_test(long long checklist_id)
	{
		press_and_answer(*this, m_deps.confirm, checklist_id, "-delete", "checklist-delete");
	}
	void checklist_panel::save_ticks_for_test(long long checklist_id)
	{
		save_ticks(checklist_id);
	}

	void checklist_panel::set_box_for_test(long long item_id, bool ticked)
	{
		for(auto& [id, b]: m_blocks)
		{
			if(const auto found = b.rows.find(item_id); found != b.rows.end() && found->second.box != nullptr)
			{
				found->second.box->setChecked(ticked);
				return;
			}
		}
	}

	// ---- Without scripts ----

	void checklist_panel::enableAjax()
	{
		Wt::WContainerWidget::enableAjax();
		// With scripts every box is drawn as stored.
		m_posted_ticks.clear();
		// The name form drawn open for a page without scripts becomes
		// "+ Add checklist" again, unless it holds typing.
		if(m_drawn && m_editable && !m_add_open)
		{
			draw_add_area();
		}
	}

	std::string checklist_panel::actions_focus(long long checklist_id, std::string_view suffix) const
	{
		const auto more = checklist_id_of(checklist_id, "-more");
		return has_id(more) ? more : checklist_id_of(checklist_id, suffix);
	}

	void checklist_panel::capture_posted(std::optional<long long> only_checklist)
	{
		if(Wt::WApplication::instance()->environment().ajax())
		{
			return;
		}
		for(const auto& [cid, b]: m_blocks)
		{
			if(only_checklist && *only_checklist != cid)
			{
				continue;
			}
			for(const auto& [item_id, r]: b.rows)
			{
				const auto drawn = b.drawn_ticks.find(item_id);
				if(r.box == nullptr || drawn == b.drawn_ticks.end())
				{
					continue;
				}
				if(r.box->isChecked() != drawn->second)
				{
					m_posted_ticks[item_id] = r.box->isChecked();
				}
				else
				{
					m_posted_ticks.erase(item_id);
				}
			}
		}
	}

	void checklist_panel::forget_posted(long long checklist_id)
	{
		const auto found = m_blocks.find(checklist_id);
		if(found == m_blocks.end())
		{
			return;
		}
		auto& b = found->second;
		for(const auto& item: b.drawn.items)
		{
			m_posted_ticks.erase(item.id);
			// The box as drawn, so the redraw's capture finds nothing to keep.
			const auto r     = b.rows.find(item.id);
			const auto drawn = b.drawn_ticks.find(item.id);
			if(r != b.rows.end() && r->second.box != nullptr && drawn != b.drawn_ticks.end())
			{
				r->second.box->setChecked(drawn->second);
			}
		}
	}

	void checklist_panel::draw_plain_actions(Wt::WContainerWidget* slot, long long checklist_id)
	{
		const auto found = m_blocks.find(checklist_id);
		if(found == m_blocks.end())
		{
			return;
		}
		const auto& b    = found->second;
		const auto& name = b.drawn.name;
		auto* const row  = slot->addNew<Wt::WContainerWidget>();
		row->setStyleClass("checklist-plain-actions");
		const auto add = [&](std::string_view label, std::string_view suffix, ui::button_kind kind,
		                     std::function<void()> act) {
			auto* const button = ui::add_button(row, std::string{label}, kind, checklist_id_of(checklist_id, suffix),
			                                    ui::button_size::small);
			ui::set_button_label(button, label, name);
			button->clicked().connect(std::move(act));
		};
		add("Rename…", "-rename", ui::button_kind::secondary, [this, checklist_id] { open_rename(checklist_id); });
		const auto at = std::ranges::find(m_order, checklist_id);
		if(at != m_order.begin() && at != m_order.end())
		{
			add("Move up", "-move-up", ui::button_kind::secondary,
			    [this, checklist_id] { move_checklist(checklist_id, -1); });
		}
		if(at != m_order.end() && at + 1 != m_order.end())
		{
			add("Move down", "-move-down", ui::button_kind::secondary,
			    [this, checklist_id] { move_checklist(checklist_id, +1); });
		}
		if(b.drawn.done() > 0)
		{
			add("Uncheck all…", "-uncheck-all", ui::button_kind::secondary,
			    [this, checklist_id] { ask(checklist_id, question_kind::uncheck_all); });
		}
		add("Delete checklist…", "-delete", ui::button_kind::destructive,
		    [this, checklist_id] { ask(checklist_id, question_kind::delete_checklist); });
	}

	void checklist_panel::save_ticks(long long checklist_id)
	{
		const auto found = m_blocks.find(checklist_id);
		if(found == m_blocks.end())
		{
			return;
		}
		const auto allowed = may_write();
		if(!allowed || !*allowed)
		{
			return;
		}
		auto& b = m_blocks.at(checklist_id);
		// Only what the person changed from what was drawn: a box left as
		// drawn never overwrites another's tick made since.
		std::vector<tick_change> changes;
		for(const auto& item: b.drawn.items)
		{
			const auto drawn = b.drawn_ticks.find(item.id);
			const auto r     = b.rows.find(item.id);
			if(r != b.rows.end() && r->second.box != nullptr && drawn != b.drawn_ticks.end())
			{
				if(r->second.box->isChecked() != drawn->second)
				{
					changes.push_back({.item_id = item.id, .ticked = r->second.box->isChecked()});
				}
			}
			else if(const auto posted = m_posted_ticks.find(item.id); posted != m_posted_ticks.end())
			{
				// A box not drawn now (its item being edited) keeps its earlier post.
				changes.push_back({.item_id = item.id, .ticked = posted->second});
			}
		}
		const auto focus_save = [this, checklist_id] {
			focus_or_fallback(checklist_id_of(checklist_id, "-save-ticks"), checklist_id);
		};
		if(changes.empty())
		{
			focus_save();
			m_status.announce("Nothing to save.");
			m_settled.emit();
			return;
		}
		const auto result = m_db.apply_ticks(checklist_id, changes, m_deps.viewer_id);
		if(!result)
		{
			refused(result.error(), checklist_id);
			return;
		}
		// Written: the redraw draws every box as stored, carrying none over.
		for(const auto& item: b.drawn.items)
		{
			m_posted_ticks.erase(item.id);
			if(const auto r = b.rows.find(item.id); r != b.rows.end() && r->second.box != nullptr)
			{
				b.drawn_ticks[item.id] = r->second.box->isChecked();
			}
		}
		redraw_checklist(checklist_id);
		focus_save();
		if(result->gone > 0)
		{
			m_status.report(checklist_stale_sentence,
			                result->applied > 0 ? "Your other ticks were saved." : std::string_view{});
		}
		else
		{
			m_status.announce("Saved.", std::exchange(m_moved_note, {}));
		}
		m_settled.emit();
	}
	checklist_drop_bridge::checklist_drop_bridge()
	{
		setId("checklist-drop-bridge");
		if(Wt::WApplication::instance()->environment().ajax())
		{
			define_drop_function();
		}
	}

	void checklist_drop_bridge::define_drop_function()
	{
		Wt::WApplication::instance()->doJavaScript("window.ntrChecklistDrop=function(c,i,n,b){" +
		                                           m_drop.createCall({"c", "i", "n", "b"}) + "};");
	}

	void checklist_drop_bridge::enableAjax()
	{
		Wt::WContainerWidget::enableAjax();
		define_drop_function();
	}
} // namespace tasks
