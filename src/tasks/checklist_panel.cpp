// A task's checklists on the task page and in the quick look (spec
// 2026-12-17-checklists-copy-search-design.md, Part 1): the items, ticked,
// edited, deleted and moved, each written at once, and added as pending items
// that the task's Save changes writes (2026-12-19-checklist-polish-design.md,
// decision 1).

#include "checklist_panel.hpp"

#include <Wt/WApplication.h>
#include <Wt/WDateTime.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>

#include <algorithm>
#include <charconv>
#include <tuple>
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
		m_editable = m_permissions.edit_details && !task->is_archived;
		// Drawn whole even with no checklist and nothing the viewer may add,
		// and hidden then (draw_list), so a tick can show a checklist added
		// elsewhere: the <section> cannot be made in an Ajax update with the
		// panel's own element.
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

		auto        owner     = std::make_unique<Wt::WObject>();
		auto* const owner_ptr = owner.get();
		addChild(std::move(owner));
		m_menu_outside =
		  std::make_unique<ui::outside_press>(owner_ptr, "checklistMenuOutside", "ntChecklistMoreOutside");
		m_menu_outside->pressed().connect([this] { close_menu(); });
		m_status.attach(this, "task-checklists-summary");
		// What a grip does, named by each grip's aria-describedby: with scripts
		// only, as the grips are, on the task page and in the quick look
		// (checklist.js is drag_gesture.js's one inDialog configuration). Built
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
		m_drop_bridge = addNew<checklist_drop_bridge>();
		m_drop_bridge->dropped().connect(
		  this, [this](const std::string& checklist, const std::string& item, int index, const std::string& build) {
			  drop_item(checklist, item, index, build);
		  });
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
		if(m_editable &&
		   (std::ranges::any_of(
		      add_texts, [&](const auto& entry) { return gone(entry.first) && !text::is_blank(entry.second); }) ||
		    (m_edit && gone(m_edit->checklist_id) && edit_text && *edit_text != m_edit->opened_with)))
		{
			note_deleted_typing();
		}
		if(m_rename && gone(m_rename->checklist_id))
		{
			m_rename.reset();
		}
		if(m_inline && gone(m_inline->checklist_id))
		{
			m_inline.reset();
		}
		// Pending items go with their checklist (said, as typing is) and with
		// the panel's editing: read-only now, their words are kept in the
		// note, for whatever made it so to say with its own sentence.
		{
			bool                     dropped = false;
			std::vector<std::string> lost;
			for(auto it = m_pending.begin(); it != m_pending.end();)
			{
				if(m_editable && !gone(it->first))
				{
					++it;
					continue;
				}
				if(m_editable)
				{
					note_deleted_typing();
				}
				else
				{
					for(const auto& item: it->second)
					{
						lost.push_back(item.text);
					}
				}
				it      = m_pending.erase(it);
				dropped = true;
			}
			note_lost_pending(lost);
			if(dropped)
			{
				m_pending_changed.emit();
			}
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
		update_hidden();
	}

	void checklist_panel::update_hidden()
	{
		setHidden(m_order.empty() && !m_editable);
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
		// Typing the checklist's going takes with it: said, never dropped silently.
		if(!fresh && m_editable &&
		   (!text::is_blank(kept_add) ||
		    (m_edit && m_edit->checklist_id == checklist_id && edit_text && *edit_text != m_edit->opened_with)))
		{
			note_deleted_typing();
		}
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
			if(drop_pending(checklist_id) && m_editable)
			{
				note_deleted_typing();
			}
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

		fill_header(b, container->addNew<Wt::WContainerWidget>(), c);
		if(m_editable && m_inline && m_inline->checklist_id == c.id)
		{
			draw_question(container.get(), c, m_inline->kind);
		}

		auto* const list = container->addNew<Wt::WContainerWidget>();
		b.items          = list;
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
		// The pending items, after the stored ones (a tick redraws only the
		// stored rows, inserted before these, so they stay last).
		if(const auto pending = m_pending.find(c.id); m_editable && pending != m_pending.end())
		{
			for(const auto& item: pending->second)
			{
				list->addWidget(make_pending_row(b, c.id, item));
			}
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
			b.add_label         = add_label(add, field_id, "Add an item", " to " + c.name);
			b.add_field         = add->addNew<Wt::WTextArea>();
			b.add_field->setId(field_id);
			b.add_field->setRows(1);
			b.add_field->setAttributeValue("data-checklist-add", "");
			b.add_field->setText(Wt::WString::fromUTF8(add_text));
			auto* const actions = ui::add_form_actions(add);
			auto* const press =
			  ui::add_button(actions, "Add", ui::button_kind::secondary, checklist_id_of(c.id, "-add"));
			ui::set_button_label(press, "Add", "item to " + c.name);
			b.add_button            = press;
			const auto checklist_id = c.id;
			press->clicked().connect([this, checklist_id] { add_items(checklist_id); });
		}
		return container;
	}

	void checklist_panel::fill_header(block& b, Wt::WContainerWidget* header, const checklist_entry& c)
	{
		b.header       = header;
		b.more         = nullptr;
		b.more_wrap    = nullptr;
		b.menu         = nullptr;
		b.uncheck_item = nullptr;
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
	}

	void checklist_panel::draw_row(block& b, Wt::WContainerWidget* list, const checklist_item_entry& item,
	                               std::size_t index, const std::optional<std::string>& edit_text)
	{
		list->addWidget(make_row(b, item, index, edit_text));
	}

	std::unique_ptr<Wt::WContainerWidget> checklist_panel::make_row(block& b, const checklist_item_entry& item,
	                                                                std::size_t                       index,
	                                                                const std::optional<std::string>& edit_text)
	{
		auto  li = std::make_unique<Wt::WContainerWidget>();
		auto& r  = b.rows[item.id];
		r        = row{};
		r.li     = li.get();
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
			return li;
		}
		draw_item_words(r, item, index, b.drawn.items.size());
		return li;
	}

	void checklist_panel::draw_item_words(row& r, const checklist_item_entry& item, std::size_t index,
	                                      std::size_t count)
	{
		if(m_editable && count >= 2)
		{
			// The grip, first: with scripts only (drag_gesture.js), and only
			// where there is somewhere to go.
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
		// Move up over Move down, a stack of two small icon buttons at the
		// right, drawn as a team document's are on /admin/documents
		// (.checklist-move-stack shares .documents-move-stack's rules). A row
		// without one (first, last) holds an empty gap of its size, so every
		// row's buttons line up.
		auto* const stack = actions->addNew<Wt::WContainerWidget>();
		stack->setStyleClass("checklist-move-stack");
		const auto empty_gap = [stack] {
			auto* const gap = stack->addNew<Wt::WContainerWidget>();
			gap->setStyleClass("checklist-move-gap");
			gap->setAttributeValue("aria-hidden", "true");
		};
		if(index > 0)
		{
			auto* const up = ui::add_icon_button(stack, ui::icon::chevron_up, "Move " + item.text + " up", "Move up");
			up->setId(item_id_of(item.id, "-up"));
			up->clicked().connect([this, item_id] { move_item(item_id, -1); });
		}
		else
		{
			empty_gap();
		}
		if(index + 1 < count)
		{
			auto* const down =
			  ui::add_icon_button(stack, ui::icon::chevron_down, "Move " + item.text + " down", "Move down");
			down->setId(item_id_of(item.id, "-down"));
			down->clicked().connect([this, item_id] { move_item(item_id, +1); });
		}
		else
		{
			empty_gap();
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

	void checklist_panel::add_moved_note(std::string_view sentence)
	{
		if(m_moved_note.find(sentence) == std::string::npos)
		{
			m_moved_note = m_moved_note.empty() ? std::string{sentence} : m_moved_note + " " + std::string{sentence};
		}
	}

	void checklist_panel::note_deleted_typing()
	{
		add_moved_note("That checklist was deleted elsewhere; your text was not added.");
	}

	void checklist_panel::note_lost_pending(const std::vector<std::string>& texts)
	{
		if(texts.empty())
		{
			return;
		}
		std::vector<std::string> shown;
		for(const auto& t: texts)
		{
			shown.push_back(quoted(t));
		}
		add_moved_note((texts.size() == 1 ? "This item wasn't added: " : "These items weren't added: ") +
		               text::join(shown, ", ") + ".");
	}

	void checklist_panel::say_moved_note()
	{
		if(!m_moved_note.empty())
		{
			m_status.note_only(std::exchange(m_moved_note, {}));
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
			m_status.report(no_longer_permitted, std::exchange(m_moved_note, {}));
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
		// The checklist as stored now: gone, the typing is said not added; its
		// items, with those already pending, are what the limit counts.
		std::optional<checklist_entry> stored;
		for(auto& c: m_db.checklists_for(m_task_id))
		{
			if(c.id == checklist_id)
			{
				stored = std::move(c);
				break;
			}
		}
		if(!stored)
		{
			refused(checklist_error::stale, checklist_id);
			return;
		}
		const auto               pasted = pasted_lines(typed);
		std::vector<std::string> clean;
		if(pasted.size() > 1)
		{
			// A paste: the line at fault is named as typed, and nothing is added.
			for(const auto& line: pasted)
			{
				auto item = checklist_item_from(line.text);
				if(!item)
				{
					m_status.report("Line " + std::to_string(line.line) + ": " + checklist_refusal(item.error()));
					m_settled.emit();
					return;
				}
				clean.push_back(std::move(*item));
			}
		}
		else
		{
			auto item = checklist_item_from(pasted.empty() ? typed : pasted.front().text);
			if(!item)
			{
				m_status.report(checklist_refusal(item.error()));
				m_settled.emit();
				return;
			}
			clean.push_back(std::move(*item));
		}
		const auto held  = m_pending.contains(checklist_id) ? m_pending.at(checklist_id).size() : std::size_t{0};
		const auto taken = stored->items.size() + held;
		if(taken + clean.size() > items_per_checklist_max)
		{
			const auto room = taken < items_per_checklist_max ? items_per_checklist_max - taken : std::size_t{0};
			m_status.report(checklist_refusal(checklist_error::too_many_items, room));
			m_settled.emit();
			return;
		}
		auto& pending = m_pending[checklist_id];
		for(auto& text: clean)
		{
			pending.push_back(pending_item{.n = m_next_pending++, .text = std::move(text)});
		}
		const auto added = clean.size();
		if(!redraw_checklist(checklist_id, std::string{}))
		{
			m_pending_changed.emit();
			m_settled.emit();
			return;
		}
		focus(checklist_id_of(checklist_id, "-new"));
		// The instruction is a note, kept in place (as are the "Not saved"
		// pill and the save bar's words), never only in the toast.
		std::string note = added == 1 ? "Save changes to keep it." : "Save changes to keep them.";
		if(!m_moved_note.empty())
		{
			note += " " + std::exchange(m_moved_note, {});
		}
		m_status.announce(added == 1 ? std::string{"Added."} : "Added " + std::to_string(added) + " items.", note);
		m_pending_changed.emit();
		m_settled.emit();
	}

	std::unique_ptr<Wt::WContainerWidget> checklist_panel::make_pending_row(block& b, long long checklist_id,
	                                                                        const pending_item& item)
	{
		const auto id = "checklist-pending-" + std::to_string(item.n);
		auto       li = std::make_unique<Wt::WContainerWidget>();
		li->setHtmlTagName("li");
		li->setId(id);
		// No box, no Edit, no moves: not an item yet. No data-checklist-item,
		// so a drag (checklist.js) never counts it.
		li->setStyleClass("checklist-item checklist-item-pending-row");
		ui::add_text(li.get(), item.text, "checklist-item-text")->setId(id + "-text");
		// Read as "Spare bolts, Not saved", never run together.
		ui::add_text(li.get(), ", ", "visually-hidden");
		ui::add_text(li.get(), "Not saved", "state-pill state-pill-draft checklist-item-pending");
		auto* const actions = li->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("checklist-item-actions");
		auto* const remove =
		  ui::add_button(actions, "Remove", ui::button_kind::destructive, id + "-remove", ui::button_size::small);
		ui::set_button_label(remove, "Remove", item.text);
		const auto n = item.n;
		remove->clicked().connect([this, checklist_id, n] { remove_pending(checklist_id, n); });
		b.pending_rows[item.n] = li.get();
		return li;
	}

	void checklist_panel::remove_pending(long long checklist_id, int n)
	{
		// Nothing is written, but a signed-out tab is retired as for any press.
		if(!m_deps.check())
		{
			return;
		}
		const auto list = m_pending.find(checklist_id);
		if(list == m_pending.end())
		{
			return;
		}
		auto&      items = list->second;
		const auto at    = std::ranges::find_if(items, [n](const pending_item& p) { return p.n == n; });
		if(at == items.end())
		{
			return;
		}
		// The focus goes to the next pending item's Remove, else the one
		// before, else the add field.
		std::string next;
		if(at + 1 != items.end())
		{
			next = "checklist-pending-" + std::to_string((at + 1)->n) + "-remove";
		}
		else if(at != items.begin())
		{
			next = "checklist-pending-" + std::to_string((at - 1)->n) + "-remove";
		}
		items.erase(at);
		if(items.empty())
		{
			m_pending.erase(list);
		}
		if(const auto b = m_blocks.find(checklist_id); b != m_blocks.end())
		{
			if(const auto row = b->second.pending_rows.find(n); row != b->second.pending_rows.end())
			{
				if(b->second.items != nullptr)
				{
					b->second.items->removeWidget(row->second);
				}
				b->second.pending_rows.erase(row);
			}
		}
		focus_or_fallback(next, checklist_id);
		m_status.announce("Removed.");
		m_pending_changed.emit();
		m_settled.emit();
	}

	bool checklist_panel::drop_pending(long long checklist_id)
	{
		if(m_pending.erase(checklist_id) == 0)
		{
			return false;
		}
		m_pending_changed.emit();
		return true;
	}

	std::size_t checklist_panel::pending_count() const
	{
		std::size_t count = 0;
		for(const auto& [id, items]: m_pending)
		{
			count += items.size();
		}
		return count;
	}

	std::map<long long, std::vector<std::string>> checklist_panel::pending_by_checklist() const
	{
		std::map<long long, std::vector<std::string>> out;
		for(const auto& [id, items]: m_pending)
		{
			for(const auto& item: items)
			{
				out[id].push_back(item.text);
			}
		}
		return out;
	}

	void checklist_panel::discard_pending()
	{
		if(m_pending.empty())
		{
			return;
		}
		m_pending.clear();
		for(auto& [id, b]: m_blocks)
		{
			for(const auto& [n, row]: b.pending_rows)
			{
				if(b.items != nullptr)
				{
					b.items->removeWidget(row);
				}
			}
			b.pending_rows.clear();
		}
		m_pending_changed.emit();
	}

	pending_commit checklist_panel::commit_pending()
	{
		pending_commit out;
		if(m_pending.empty())
		{
			return out;
		}
		// In the order the checklists are drawn, then any other.
		std::vector<long long> ids;
		for(const auto id: m_order)
		{
			if(m_pending.contains(id))
			{
				ids.push_back(id);
			}
		}
		for(const auto& [id, items]: m_pending)
		{
			if(!std::ranges::contains(ids, id))
			{
				ids.push_back(id);
			}
		}
		bool changed = false;
		for(const auto id: ids)
		{
			std::vector<std::string> texts;
			for(const auto& item: m_pending.at(id))
			{
				texts.push_back(item.text);
			}
			const auto result = m_db.add_items(id, texts);
			if(result)
			{
				out.added += static_cast<int>(result->size());
				m_pending.erase(id);
				changed = true;
				redraw_checklist(id);
				continue;
			}
			switch(result.error())
			{
			case checklist_error::stale:
			{
				// The checklist is gone: its block stays drawn with them until a
				// press redraws it, so the words can still be read.
				const auto b    = m_blocks.find(id);
				const auto name = b == m_blocks.end() ? std::string{} : b->second.drawn.name;
				out.refusals.push_back("These items weren't added: the checklist " + quoted(name) + " was deleted.");
				break;
			}
			case checklist_error::too_many_items:
			{
				std::size_t room = 0;
				for(const auto& c: m_db.checklists_for(m_task_id))
				{
					if(c.id == id && c.items.size() < items_per_checklist_max)
					{
						room = items_per_checklist_max - c.items.size();
					}
				}
				out.refusals.push_back(checklist_refusal(checklist_error::too_many_items, room));
				break;
			}
			case checklist_error::archived:
			case checklist_error::review_locked:
			case checklist_error::not_found:
				// The task itself is closed to edits: nothing more can be
				// written, so the panel turns read-only as refused() turns it,
				// and every pending item's words go to `lost`.
				out.closed = result.error();
				break;
			default:
				out.refusals.push_back(checklist_refusal(result.error()));
				break;
			}
			if(out.closed)
			{
				break;
			}
		}
		if(out.closed)
		{
			m_editable = false;
			m_edit.reset();
			draw_list(); // drops the pending items, emitting pending_changed
			out.lost = std::exchange(m_moved_note, {});
			out.refusals.clear();
			return out;
		}
		if(changed)
		{
			m_pending_changed.emit();
		}
		return out;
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
		say_moved_note();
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
		say_moved_note();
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
		if(!checklist_id || !item_id || !drawn || index < 0)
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

	// ---- Live updates ----

	// A tick (the task page's every 5 s, the board's quick look's): what is
	// drawn is brought up to the database with one read of the checklists,
	// in place. Nothing typed is touched: the add fields, an open edit's row
	// and an open rename keep their widgets (a later Save of what went or
	// changed since is refused as a press finds it), and a checklist whose
	// "⋯" menu is open or whose question is being asked waits for the first
	// tick after it closes. A block or row is redrawn into a new container
	// only when it differs; a tick elsewhere sets the box, its words and the
	// count in place. Nothing is said, and the focus moves only when a
	// redrawn element held it (ui::focus_in_place_if_lost).
	void checklist_panel::live_update(const ui::live_facts& facts)
	{
		// Not drawn (a review task, or nothing to show to a reader): stays so.
		if(!m_drawn || m_list == nullptr)
		{
			return;
		}
		const auto task = m_db.find_task(m_task_id);
		if(!task || task->review.has_value())
		{
			return;
		}
		// Read-only on an archived task: nothing can change its checklists.
		if(!m_editable && task->is_archived)
		{
			return;
		}
		const bool any_held = std::ranges::any_of(m_order, [this](long long id) { return live_held(id); });
		if(m_editable)
		{
			bool still = !task->is_archived;
			if(still)
			{
				const auto held = m_deps.check();
				if(!held)
				{
					return;
				}
				still = permissions_for(*held, m_db.settings()).edit_details;
			}
			if(!still)
			{
				// Read-only from here, as a press would find it; never under an
				// open menu or question.
				if(!any_held)
				{
					live_read_only(facts.focused_id);
				}
				return;
			}
		}

		const auto               fresh   = m_db.checklists_for(m_task_id);
		const auto&              focused = facts.focused_id;
		bool                     lost    = false;
		std::optional<long long> lost_in;

		const auto note_lost = [&](long long checklist_id) {
			lost = true;
			if(!lost_in)
			{
				lost_in = checklist_id;
			}
		};

		// Where each checklist goes: the stored order, with a gone block
		// still holding typing (or held) kept after the one drawn before it.
		std::vector<long long> target;
		for(const auto& c: fresh)
		{
			target.push_back(c.id);
		}
		const bool structure_changed = target != m_order;
		if(structure_changed && any_held)
		{
			// Blocks are not added, removed or moved under an open menu or
			// question; only what changed inside the others is drawn.
			target = m_order;
		}
		else if(structure_changed)
		{
			std::vector<long long> kept;
			for(std::size_t i = 0; i < m_order.size(); ++i)
			{
				const auto id = m_order[i];
				if(std::ranges::contains(target, id))
				{
					continue;
				}
				if(holds_typing(id))
				{
					// After the nearest one drawn before it that is still there.
					auto at = target.begin();
					for(std::size_t j = i; j-- > 0;)
					{
						if(const auto found = std::ranges::find(target, m_order[j]); found != target.end())
						{
							at = found + 1;
							break;
						}
					}
					target.insert(at, id);
					continue;
				}
				// Gone elsewhere: its block goes.
				const auto found = m_blocks.find(id);
				if(found != m_blocks.end())
				{
					if(!focused.empty() && find_id(*found->second.container, focused))
					{
						lost = true;
					}
					m_list->removeWidget(found->second.container);
					m_blocks.erase(found);
				}
				if(m_rename && m_rename->checklist_id == id)
				{
					m_rename.reset();
				}
				if(m_inline && m_inline->checklist_id == id)
				{
					m_inline.reset();
				}
				if(m_edit && m_edit->checklist_id == id)
				{
					m_edit.reset();
				}
			}
		}

		// Each block brought up to date, or made.
		const auto place_of = [](const std::vector<long long>& order, long long id) {
			const auto at = std::ranges::find(order, id);
			return std::pair{at == order.begin(), at != order.end() && at + 1 == order.end()};
		};
		// The menus drawn below place their Move up and Move down by it.
		const auto old_order = std::exchange(m_order, target);

		std::map<long long, std::unique_ptr<Wt::WContainerWidget>> made;
		for(const auto& c: fresh)
		{
			if(!std::ranges::contains(target, c.id))
			{
				continue;
			}
			const auto found = m_blocks.find(c.id);
			if(found == m_blocks.end())
			{
				made.emplace(c.id, make_block(c, {}, std::nullopt));
				continue;
			}
			if(live_held(c.id))
			{
				continue;
			}
			const bool place_changed = place_of(old_order, c.id) != place_of(target, c.id);
			if(live_block(found->second, c, place_changed, focused))
			{
				note_lost(c.id);
			}
		}

		// The blocks in `target`'s order, before "+ Add checklist", moving as
		// few as the walk needs; a block moved with the focus in it is lost.
		for(std::size_t i = 0; i < target.size(); ++i)
		{
			const auto id = target[i];
			if(const auto fresh_block = made.find(id); fresh_block != made.end())
			{
				m_list->insertWidget(static_cast<int>(i), std::move(fresh_block->second));
				continue;
			}
			const auto found = m_blocks.find(id);
			if(found == m_blocks.end())
			{
				continue;
			}
			auto* const container = found->second.container;
			if(m_list->count() > static_cast<int>(i) && m_list->widget(static_cast<int>(i)) == container)
			{
				continue;
			}
			if(!focused.empty() && find_id(*container, focused))
			{
				note_lost(id);
			}
			m_list->insertWidget(static_cast<int>(i), m_list->removeWidget(container));
		}

		if(lost)
		{
			// The element's own id when it was drawn again, else its
			// checklist's heading, else the section's.
			const auto heading = lost_in && m_blocks.contains(*lost_in) ? checklist_id_of(*lost_in, "-heading")
			                                                            : std::string{"task-checklists-heading"};
			ui::focus_in_place_if_lost({focused, heading, "task-checklists-heading"});
		}
		// A reader's panel shows once it has a checklist, and hides again
		// when it has none.
		update_hidden();
	}

	bool checklist_panel::live_held(long long checklist_id) const
	{
		if(m_menu_open == checklist_id)
		{
			return true;
		}
		if(m_inline && m_inline->checklist_id == checklist_id)
		{
			return true;
		}
		return m_deps.confirm != nullptr && m_asked == checklist_id &&
		       (m_deps.confirm->is_asking("checklist-uncheck") || m_deps.confirm->is_asking("checklist-delete"));
	}

	bool checklist_panel::holds_typing(long long checklist_id) const
	{
		if(live_held(checklist_id))
		{
			return true;
		}
		if(m_edit && m_edit->checklist_id == checklist_id)
		{
			return true;
		}
		if(m_rename && m_rename->checklist_id == checklist_id)
		{
			return true;
		}
		if(m_pending.contains(checklist_id))
		{
			return true;
		}
		const auto found = m_blocks.find(checklist_id);
		return found != m_blocks.end() && found->second.add_field != nullptr &&
		       !text::is_blank(found->second.add_field->text().toUTF8());
	}

	bool checklist_panel::live_block(block& b, const checklist_entry& fresh, bool place_changed,
	                                 const std::string& focused)
	{
		const auto same_item = [](const checklist_item_entry& x, const checklist_item_entry& y) {
			return x.id == y.id && x.text == y.text && x.checked == y.checked && x.checked_by == y.checked_by &&
			       x.checked_at == y.checked_at;
		};
		const auto& before       = b.drawn.items;
		const bool  same_items   = std::ranges::equal(before, fresh.items, same_item);
		const bool  name_changed = b.drawn.name != fresh.name;
		if(same_items && !name_changed && !place_changed)
		{
			return false;
		}
		const auto holds_focus = [&](Wt::WWidget* widget) {
			return widget != nullptr && !focused.empty() && find_id(*widget, focused);
		};
		bool       lost     = false;
		const auto old      = b.drawn;
		b.drawn             = fresh;
		const bool renaming = m_rename && m_rename->checklist_id == fresh.id;

		// The header: drawn again for a new name or place (the menu's Move up
		// and Move down follow it), never under an open rename.
		if((name_changed || place_changed) && !renaming && b.header != nullptr)
		{
			lost                  = lost || holds_focus(b.header);
			auto* const container = b.container;
			const int   index     = container->indexOf(b.header);
			container->removeWidget(b.header);
			auto header = std::make_unique<Wt::WContainerWidget>();
			fill_header(b, header.get(), fresh);
			container->insertWidget(index, std::move(header));
		}
		else
		{
			set_count(b);
		}
		if(name_changed)
		{
			// The add row keeps its widgets: only its names follow.
			if(b.add_label != nullptr)
			{
				b.add_label->clear();
				ui::add_text(b.add_label, "Add an item");
				ui::add_text(b.add_label, " to " + fresh.name, "visually-hidden");
			}
			if(b.add_button != nullptr)
			{
				ui::set_button_label(b.add_button, "Add", "item to " + fresh.name);
			}
		}
		if(same_items || b.items == nullptr)
		{
			return lost;
		}

		// The rows: each that differs drawn again, a tick set in place, the
		// row being edited left as it is, even when its item went.
		const auto editing   = m_editable && m_edit && m_edit->checklist_id == fresh.id ? m_edit->item_id : 0;
		const auto old_index = [&](long long id) -> std::optional<std::size_t> {
			const auto at = std::ranges::find_if(old.items, [&](const auto& i) { return i.id == id; });
			return at == old.items.end() ? std::nullopt
			                             : std::optional{static_cast<std::size_t>(at - old.items.begin())};
		};
		std::vector<long long> ids;
		for(const auto& item: fresh.items)
		{
			ids.push_back(item.id);
		}
		b.items->setAttributeValue("data-checklist-build", list_order::list_stamp(ids));

		// Gone elsewhere: their rows go (but the one being edited).
		for(auto it = b.rows.begin(); it != b.rows.end();)
		{
			if(it->first == editing || std::ranges::contains(ids, it->first))
			{
				++it;
				continue;
			}
			lost = lost || holds_focus(it->second.li);
			b.items->removeWidget(it->second.li);
			b.drawn_ticks.erase(it->first);
			it = b.rows.erase(it);
		}

		std::vector<Wt::WWidget*>                                     order;
		std::map<Wt::WWidget*, std::unique_ptr<Wt::WContainerWidget>> made;
		const auto                                                    count_before = old.items.size();
		const auto                                                    count_now    = fresh.items.size();
		const auto shape = [](std::size_t index, std::size_t count) {
			return std::tuple{index == 0, index + 1 >= count, count >= 2};
		};
		for(std::size_t i = 0; i < fresh.items.size(); ++i)
		{
			const auto& item  = fresh.items[i];
			const auto  found = b.rows.find(item.id);
			if(found != b.rows.end() && item.id == editing)
			{
				order.push_back(found->second.li);
				continue;
			}
			const auto was = old_index(item.id);
			if(found != b.rows.end() && was)
			{
				const auto& prior = old.items[*was];
				if(same_item(prior, item) && shape(*was, count_before) == shape(i, count_now))
				{
					order.push_back(found->second.li);
					continue;
				}
				if(prior.text == item.text && shape(*was, count_before) == shape(i, count_now) &&
				   found->second.box != nullptr)
				{
					// Ticked or unticked elsewhere: in place.
					found->second.box->setChecked(item.checked);
					b.drawn_ticks[item.id] = item.checked;
					if(found->second.by != nullptr)
					{
						ui::set_plain_text(found->second.by, by_text(item));
					}
					order.push_back(found->second.li);
					continue;
				}
				// Drawn again in its place.
				lost = lost || holds_focus(found->second.li);
				b.items->removeWidget(found->second.li);
			}
			auto row = make_row(b, item, i, std::nullopt);
			order.push_back(row.get());
			made.emplace(row.get(), std::move(row));
		}
		// The row being edited, its item gone: kept after the row drawn
		// before it, so the typing stays until its Save says so.
		if(editing != 0 && !std::ranges::contains(ids, editing))
		{
			if(const auto found = b.rows.find(editing); found != b.rows.end())
			{
				auto at = order.begin();
				if(const auto was = old_index(editing))
				{
					for(std::size_t j = *was; j-- > 0;)
					{
						const auto prior = b.rows.find(old.items[j].id);
						if(prior == b.rows.end())
						{
							continue;
						}
						if(const auto placed = std::ranges::find(order, static_cast<Wt::WWidget*>(prior->second.li));
						   placed != order.end())
						{
							at = placed + 1;
							break;
						}
					}
				}
				order.insert(at, found->second.li);
			}
		}
		for(std::size_t i = 0; i < order.size(); ++i)
		{
			const int at = static_cast<int>(i);
			if(const auto fresh_row = made.find(order[i]); fresh_row != made.end())
			{
				b.items->insertWidget(at, std::move(fresh_row->second));
				continue;
			}
			if(b.items->count() > at && b.items->widget(at) == order[i])
			{
				continue;
			}
			lost = lost || holds_focus(order[i]);
			b.items->insertWidget(at, b.items->removeWidget(order[i]));
		}
		set_count(b);
		return lost;
	}

	void checklist_panel::live_read_only(const std::string& focused)
	{
		const bool lost = !focused.empty() && find_id(*this, focused);
		// Typing goes with the controls, as a press finding the same would
		// leave it; nothing is moved into another field, so nothing is said.
		m_editable = false;
		m_edit.reset();
		m_rename.reset();
		m_inline.reset();
		m_add_open = false;
		m_add_text.clear();
		m_add_field = nullptr;
		draw_list();
		// Pending items' words, when any were dropped (note_lost_pending):
		// kept in place where they can be copied, though a tick says nothing
		// else.
		say_moved_note();
		if(lost)
		{
			ui::focus_in_place_if_lost({focused, "task-checklists-heading"});
		}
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

	void checklist_panel::remove_pending_for_test(int n)
	{
		for(const auto& [id, items]: m_pending)
		{
			if(std::ranges::any_of(items, [n](const pending_item& p) { return p.n == n; }))
			{
				remove_pending(id, n);
				return;
			}
		}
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
		m_menu_outside->arm(*found->second.more_wrap, true); // Tab out of it closes it too
		m_menu_open = checklist_id;
	}

	void checklist_panel::close_menu()
	{
		m_menu_outside->disarm();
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
			say_moved_note();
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
		say_moved_note();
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
		say_moved_note();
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
		const auto count   = c.items.size();
		const auto pending = m_pending.contains(checklist_id) ? m_pending.at(checklist_id).size() : std::size_t{0};
		const auto items = [](std::size_t n) { return n == 1 ? std::string{"1 item"} : std::to_string(n) + " items"; };
		// One sentence for what it holds and one for what becomes of it.
		std::string explanation;
		if(count == 0 && pending == 0)
		{
			explanation = "It holds no items.";
		}
		else if(pending == 0)
		{
			explanation = "It holds " + items(count) +
			              (count == 1 ? ". The item is deleted with it." : ". They are deleted with it.");
		}
		else if(count == 0)
		{
			explanation = "It holds " + items(pending) +
			              (pending == 1 ? " not saved yet, which goes with it." : " not saved yet, which go with it.");
		}
		else
		{
			explanation =
			  "It holds " + items(count) + " and " + items(pending) + " not saved yet. They are deleted with it.";
		}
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
			m_asked = checklist_id;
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
		say_moved_note();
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
      say_moved_note();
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

	void checklist_panel::refused_in_question(checklist_error e, long long checklist_id, bool asked_in_place)
	{
		// A question drawn in place goes with any refusal: refused() redraws
		// the checklist only for some, and leaves it as drawn for the rest.
		const bool redrawn = e == checklist_error::stale || e == checklist_error::archived ||
		                     e == checklist_error::review_locked || e == checklist_error::not_found;
		if(asked_in_place && !redrawn)
		{
			redraw_checklist(checklist_id);
		}
		refused(e, checklist_id);
		focus_after_question();
	}

	void checklist_panel::uncheck_all(long long checklist_id)
	{
		const bool asked_in_place = m_inline && m_inline->checklist_id == checklist_id;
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
			refused_in_question(result.error(), checklist_id, asked_in_place);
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
		const bool asked_in_place = m_inline && m_inline->checklist_id == checklist_id;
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
			refused_in_question(result.error(), checklist_id, asked_in_place);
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
		// Its pending items go with it, as the question said: never "deleted
		// elsewhere".
		drop_pending(checklist_id);
		// Its add field's typing goes with it, as the question said.
		if(const auto own = m_blocks.find(checklist_id); own != m_blocks.end() && own->second.add_field != nullptr)
		{
			own->second.add_field->setText({});
		}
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
		// No fixed id: its JSignal is exposed under "<id>.checklistDrop", and
		// the application keeps the first signal exposed under a name. A quick
		// look's Reload builds a new editor while the old one is retired, still
		// alive: with one id for both, the old bridge's signal would keep the
		// name and every drop would go to it. checklist.js finds the bridge
		// only through window.ntrChecklistDrop, never by id.
		setStyleClass("checklist-drop-bridge");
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
