#include "tasks/assignee_picker.hpp"

#include <Wt/WApplication.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WText.h>

#include <algorithm>
#include <string>
#include <utility>

#include "build_version.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/disclosure.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_checkbox.hpp"
#include "widgets/icons.hpp"
#include "widgets/outside_press.hpp"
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
			if(!style.empty())
			{
				box->setStyleClass(style);
			}
			return box;
		}

		// Anywhere in the name, ASCII case folded: "is this who I am typing".
		bool matches(const assignee_option& option, const std::string& query)
		{
			return text::to_lower(option.name).find(text::to_lower(query)) != std::string::npos;
		}

		// No more than this many matches are drawn: past it the field is
		// asking for more letters, not for a longer list.
		constexpr std::size_t max_matches = 8;
	} // namespace

	assignee_picker::assignee_picker(std::string id, std::vector<assignee_option> options,
	                                 std::vector<long long> selected):
	  m_id{std::move(id)}, m_options{std::move(options)}, m_selected{std::move(selected)}
	{
		setStyleClass("assignee-picker");
		std::ranges::sort(m_selected);
		addNew<ui::scripted_slot>([this](Wt::WContainerWidget* slot) { build_scripted(slot); },
		                          [this](Wt::WContainerWidget* slot) { build_unscripted(slot); });
	}

	assignee_picker::~assignee_picker() = default;

	bool assignee_picker::outside_armed_for_test() const
	{
		return m_outside != nullptr && m_outside->armed();
	}

	const assignee_option* assignee_picker::option_for(long long id) const
	{
		const auto found = std::ranges::find(m_options, id, &assignee_option::id);
		return found == m_options.end() ? nullptr : &*found;
	}

	void assignee_picker::build_unscripted(Wt::WContainerWidget* parent)
	{
		m_scripted       = false;
		auto* const body = ui::add_disclosure(parent, m_id, "assignee-picker-list", "Assignees", false);
		auto* const list = add_tag(body, "ul", "assignee-picker-people");
		for(const auto& option: m_options)
		{
			auto* const item = add_tag(list, "li", "assignee-picker-person");
			auto* const box  = item->addNew<ui::form_checkbox>();
			box->setId(m_id + "-" + std::to_string(option.id));
			box->setChecked(std::ranges::binary_search(m_selected, option.id));
			box->setEnabled(option.may_change);
			auto* const label = item->addNew<Wt::WLabel>();
			ui::set_plain_text(label, option.name);
			label->setBuddy(box);
			m_boxes.emplace_back(option.id, box);
		}
	}

	void assignee_picker::build_scripted(Wt::WContainerWidget* parent)
	{
		// The upgrade from the plain first response. scripted_slot has
		// already deleted the checkboxes, so they cannot be read; they still
		// held m_selected, because the upgrade follows the page load before
		// anything can be ticked (a browser without scripts never upgrades).
		m_boxes.clear();
		m_scripted = true;

		auto* const group = add_tag(parent, "div", "assignee-picker-group");
		group->setAttributeValue("role", "group");
		group->setAttributeValue("aria-labelledby", m_id + "-label");
		ui::add_text(group, "Assignees", "assignee-picker-label")->setId(m_id + "-label");

		m_chips = add_tag(group, "ul", "assignee-chips");
		m_chips->setId(m_id + "-chips");

		const bool may_add_anyone = std::ranges::any_of(m_options, &assignee_option::may_change);
		if(may_add_anyone)
		{
			// The field and its matches together: the matches float under the
			// field as a dropdown (_tasks.scss, resources/js/assignee_picker.js)
			// rather than in the flow, so a popup the picker sits in keeps its
			// size while a name is typed. Field first, then the matches, so
			// Tab still goes from the field straight to them.
			if(auto* const app = Wt::WApplication::instance())
			{
				app->require("/js/assignee_picker.js?v=" BUILD_VERSION);
			}
			auto* const field = add_tag(group, "div", "assignee-picker-field");
			m_field           = field;
			// One window key for every picker: only one list is open at a
			// time, the one whose field was typed in.
			m_outside = std::make_unique<ui::outside_press>(this, "assignee-outside", "ntrAssigneeOutside");
			m_outside->pressed().connect(this, [this] { close_matches(); });
			m_search = field->addNew<Wt::WLineEdit>();
			m_search->setId(m_id + "-search");
			m_search->setStyleClass("assignee-picker-search");
			m_search->setPlaceholderText("Add a person…");
			m_search->setAttributeValue("aria-label", "Add a person");
			m_search->setAttributeValue("autocomplete", "off");
			m_search->setAttributeValue("aria-describedby", m_id + "-match-count");
			// A filter, not work: a popup it sits in does not ask before
			// closing because something was typed here.
			m_search->setAttributeValue("data-dialog-ignore", "");
			// Nor is it a change to a tracked form (form_dirty.js): only an
			// added or removed person is, which the host hears from
			// changed() and marks itself.
			m_search->setAttributeValue("data-dirty-ignore", "");
			m_search->textInput().connect(this, [this] { refresh_matches(); });
			m_search->enterPressed().connect(this, [this] {
				if(m_match_ids.size() == 1)
				{
					add(m_match_ids.front());
				}
			});
			// assignee_picker.js prevents this Escape's default while the
			// list is open, so a popup the picker sits in neither closes
			// nor asks (dialog.js leaves a handled keypress alone).
			m_search->escapePressed().connect(this, [this] { close_matches(); });

			m_matches = add_tag(field, "ul", "assignee-matches");
			m_matches->setId(m_id + "-matches");
			// While it lists anyone, a press outside a popup the picker sits
			// in closes this list and not the popup (dialog.js).
			m_matches->setAttributeValue("data-closes-first", "");
			// Firefox puts a scrolling list in the tab order; Tab from the field
			// goes to the first match instead.
			m_matches->setAttributeValue("tabindex", "-1");
			// Escape on a match, or on the list itself (Firefox puts a list
			// that scrolls in the tab order), closes it too, and puts the
			// reader back in the field: what had focus is gone or empty.
			m_matches->escapePressed().connect(this, [this] {
				close_matches();
				ui::focus_in_place({m_id + "-search"});
			});

			// Its line is kept whether or not it has words, so the count
			// appearing does not change the size either.
			m_match_count = ui::add_text(group, "", "assignee-picker-count");
			m_match_count->setId(m_id + "-match-count");
			// Polite, and not role="status": the page's own status region is
			// the one place a screen says what happened.
			m_match_count->setAttributeValue("aria-live", "polite");
		}

		rebuild_chips();
		refresh_matches();
	}

	void assignee_picker::rebuild_chips()
	{
		if(m_chips == nullptr)
		{
			return;
		}
		m_chips->clear();
		if(m_selected.empty())
		{
			auto* const item = add_tag(m_chips, "li", "assignee-chip-none");
			ui::add_text(item, "Nobody yet.");
		}
		for(const auto id: m_selected)
		{
			const auto* const option = option_for(id);
			const std::string name   = option != nullptr ? option->name : std::string{};
			auto* const       chip   = add_tag(m_chips, "li", "assignee-chip");
			ui::add_text(chip, name, "assignee-chip-name");
			if(option != nullptr && option->may_change)
			{
				auto* const remove = ui::add_icon_button(chip, ui::icon::close, "Remove " + name);
				remove->setId(m_id + "-remove-" + std::to_string(id));
				remove->clicked().connect(this, [this, id] { this->remove(id); });
			}
		}
	}

	void assignee_picker::refresh_matches()
	{
		m_match_ids.clear();
		if(m_matches == nullptr)
		{
			return;
		}
		m_matches->clear();
		const auto query = text::trim_copy(m_search->valueText().toUTF8());
		if(query.empty())
		{
			ui::set_plain_text(m_match_count, "");
			m_outside->disarm();
			return;
		}
		std::size_t found = 0;
		for(const auto& option: m_options)
		{
			if(!option.may_change || std::ranges::binary_search(m_selected, option.id) || !matches(option, query))
			{
				continue;
			}
			++found;
			if(m_match_ids.size() == max_matches)
			{
				continue;
			}
			m_match_ids.push_back(option.id);
			auto* const item   = add_tag(m_matches, "li", "");
			auto* const button = ui::add_family_button(item, option.name, ui::button_family::option,
			                                           m_id + "-add-" + std::to_string(option.id));
			button->setAttributeValue("type", "button");
			button->setAttributeValue("aria-label", Wt::WString::fromUTF8("Add " + option.name));
			const auto id = option.id;
			button->clicked().connect(this, [this, id] { add(id); });
		}
		if(m_match_ids.empty())
		{
			m_outside->disarm();
		}
		else
		{
			// A press outside the field and its list, or focus leaving them
			// (Tab on past the last match, Shift+Tab back out of the field).
			m_outside->arm(*m_field, true);
		}
		if(found == 0)
		{
			ui::set_plain_text(m_match_count, "Nobody else matches \"" + query + "\".");
		}
		else if(found > m_match_ids.size())
		{
			// Short, so it fits the count's one line in a phone-width popup.
			ui::set_plain_text(m_match_count, std::to_string(found) + " people match; " +
			                                    std::to_string(m_match_ids.size()) + " shown. Type more.");
		}
		else
		{
			ui::set_plain_text(m_match_count,
			                   found == 1 ? std::string{"1 person matches."} : std::to_string(found) + " people match.");
		}
	}

	void assignee_picker::close_matches()
	{
		if(m_matches == nullptr)
		{
			return;
		}
		m_match_ids.clear();
		m_matches->clear();
		ui::set_plain_text(m_match_count, "");
		m_outside->disarm();
	}

	void assignee_picker::add(long long id)
	{
		const auto* const option = option_for(id);
		if(option == nullptr || !option->may_change || std::ranges::binary_search(m_selected, id))
		{
			return;
		}
		m_selected.insert(std::ranges::upper_bound(m_selected, id), id);
		rebuild_chips();
		if(m_search != nullptr)
		{
			m_search->setValueText("");
			refresh_matches();
			// The match pressed is gone: back to the field, in this update
			// (never setFocus: see ui::focus_in_place).
			ui::focus_in_place({m_id + "-search"});
		}
		mark_popup_dirty();
		m_changed.emit();
	}

	void assignee_picker::remove(long long id)
	{
		const auto* const option = option_for(id);
		const auto        found  = std::ranges::find(m_selected, id);
		if(option == nullptr || !option->may_change || found == m_selected.end())
		{
			return;
		}
		m_selected.erase(found);
		rebuild_chips();
		// The chip and its button are gone: focus goes to the field, the
		// one control here that is sure to still exist, in this update.
		// Wt's setFocus came after Wt.js had already focused the last
		// control in its own history (the title, at the top), so the page
		// jumped there and back (ui::focus_in_place).
		if(m_search != nullptr)
		{
			refresh_matches();
			ui::focus_in_place({m_id + "-search"});
		}
		mark_popup_dirty();
		m_changed.emit();
	}

	void assignee_picker::mark_popup_dirty()
	{
		// Add and Remove are buttons, which fire no input or change event, so
		// dialog.js never saw them as work: a quick look or the New task popup
		// closed on Escape without asking and the choice was lost. Only the
		// scripted picker has these buttons, and only with scripts is it ever
		// in a popup; on the task page there is no dialog and this is nothing.
		if(m_search == nullptr)
		{
			return;
		}
		doJavaScript("if(window.ntrDialog){ntrDialog.dirtyFrom(" + Wt::WWebWidget::jsStringLiteral(m_search->id()) +
		             ");}");
	}

	std::vector<long long> assignee_picker::selected() const
	{
		if(m_scripted)
		{
			return m_selected;
		}
		std::vector<long long> out;
		for(const auto& [id, box]: m_boxes)
		{
			if(box->isChecked())
			{
				out.push_back(id);
			}
		}
		std::ranges::sort(out);
		return out;
	}

	void assignee_picker::set_selected(const std::vector<long long>& ids)
	{
		m_selected = ids;
		std::ranges::sort(m_selected);
		for(auto& [id, box]: m_boxes)
		{
			box->setChecked(std::ranges::binary_search(m_selected, id));
		}
		rebuild_chips();
		refresh_matches();
	}

	bool assignee_picker::is_selected(long long id) const
	{
		return std::ranges::contains(selected(), id);
	}

	void assignee_picker::set_for_test(long long id, bool chosen)
	{
		if(m_scripted)
		{
			chosen ? add(id) : remove(id);
			return;
		}
		const auto* const option = option_for(id);
		for(auto& [box_id, box]: m_boxes)
		{
			if(box_id == id && option != nullptr && option->may_change)
			{
				box->setChecked(chosen);
			}
		}
	}

	void assignee_picker::force_for_test(long long id, bool chosen)
	{
		if(!option_for(id))
		{
			return;
		}
		const bool present = std::ranges::binary_search(m_selected, id);
		if(chosen && !present)
		{
			m_selected.insert(std::ranges::upper_bound(m_selected, id), id);
		}
		else if(!chosen && present)
		{
			m_selected.erase(std::ranges::find(m_selected, id));
		}
		for(auto& [box_id, box]: m_boxes)
		{
			if(box_id == id)
			{
				box->setChecked(chosen);
			}
		}
		rebuild_chips();
		m_changed.emit();
	}

	void assignee_picker::search_for_test(const std::string& text)
	{
		if(m_search == nullptr)
		{
			return;
		}
		m_search->setValueText(Wt::WString::fromUTF8(text));
		refresh_matches();
	}
} // namespace tasks
