// A task's checklists on the task page and in the quick look (spec
// 2026-12-17-checklists-copy-search-design.md, Part 1): the items, ticked,
// added, edited, deleted and moved, each written at once.

#include "checklist_panel.hpp"

#include <Wt/WApplication.h>
#include <Wt/WDateTime.h>
#include <Wt/WPushButton.h>

#include <algorithm>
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
		ui::add_heading(this, "h" + std::to_string(m_deps.heading_level), "Checklists")
		  ->setId("task-checklists-heading");
		m_status.attach(this, "task-checklists-summary");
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

		if(m_list != nullptr)
		{
			removeWidget(m_list);
		}
		m_blocks.clear();
		m_list = addNew<Wt::WContainerWidget>();
		m_list->setStyleClass("checklists");

		const auto checklists = m_db.checklists_for(m_task_id);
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
		ui::add_heading(header, "h" + std::to_string(m_deps.heading_level + 1), c.name, "checklist-name")
		  ->setId(checklist_id_of(c.id, "-heading"));
		b.count = ui::add_text(header, "", "checklist-count");
		b.count->setId(checklist_id_of(c.id, "-count"));
		set_count(b);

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
		const auto box_id = item_id_of(item.id, "-box");
		const auto by_id  = item_id_of(item.id, "-by");
		// A box drawn as a box: an item is ticked, not a setting turned on.
		auto* const box = r.li->addNew<ui::form_checkbox>();
		box->setId(box_id);
		box->setChecked(item.checked);
		box->setEnabled(m_editable);
		box->setAttributeValue("data-dialog-ignore", "");
		box->setAttributeValue("aria-describedby", by_id);
		r.box = box;
		add_label(r.li, box_id, item.text, {}, "checklist-item-text");
		r.by = ui::add_text(r.li, by_text(item), "checklist-item-by");
		r.by->setId(by_id);

		const auto item_id = item.id;
		box->changed().connect([this, item_id] {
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
		const auto allowed = may_write();
		if(!allowed || !*allowed)
		{
			return;
		}
		const auto             text = drawn->text;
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
		const auto result = m_db.move_item(item_id, static_cast<std::size_t>(to), ids);
		if(!result)
		{
			refused(result.error(), checklist_id);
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
		// The same button, or the other one at an end.
		const bool  at_top    = index == 0;
		const bool  at_bottom = index + 1 >= now.size();
		std::string target    = item_id_of(item_id, step < 0 ? "-up" : "-down");
		if(step < 0 && at_top)
		{
			target = item_id_of(item_id, at_bottom ? "-box" : "-down");
		}
		else if(step > 0 && at_bottom)
		{
			target = item_id_of(item_id, at_top ? "-box" : "-up");
		}
		focus(target);
		m_status.announce("Moved " + quoted(text) + " to position " + std::to_string(index + 1) + " of " +
		                    std::to_string(now.size()) + ".",
		                  std::exchange(m_moved_note, {}));
		m_settled.emit();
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
} // namespace tasks
