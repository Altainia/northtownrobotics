#include "placed_image_field.hpp"

#include <Wt/WApplication.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <ranges>

#include "admin/draft_checks.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/image_picker.hpp"
#include "admin/revocation.hpp"
#include "build_version.hpp"
#include "text.hpp"
#include "widgets/form_checkbox.hpp"
#include "widgets/icons.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	ui::form_checkbox* add_decorative_box(Wt::WContainerWidget* parent, const std::string& id,
	                                      const std::string& alt_id)
	{
		// part_toggle.js clears Alt text when the box is ticked, and marks it
		// aria-required while it is not; _admin.scss hides it then.
		if(auto* const app = Wt::WApplication::instance(); app != nullptr)
		{
			app->require("/js/part_toggle.js?v=" BUILD_VERSION);
		}
		auto* const row = parent->addNew<Wt::WContainerWidget>();
		row->setStyleClass("field field-checkbox place-decorative-box");
		row->setAttributeValue("data-part-clears", Wt::WString::fromUTF8(alt_id));
		row->setAttributeValue("data-part-clears-when", "checked");
		row->setAttributeValue("data-part-requires", Wt::WString::fromUTF8(alt_id));
		// The box with no text of its own and a <label for> beside it: a
		// WCheckBox given text renders as a <label> holding the <input>, and
		// carries the id and every attribute on that label, so the hint would
		// describe an element no screen reader reads it from.
		auto* const box = row->addNew<ui::form_checkbox>();
		box->setId(id);
		auto* const label = row->addNew<Wt::WLabel>();
		ui::set_plain_text(label, "Decorative only");
		label->setWordWrap(true); // Wt otherwise inlines white-space:nowrap
		label->setBuddy(box);
		ui::add_help_button(row, id, "Decorative only",
		                    "Tick this when the image is only decoration and tells a visitor nothing (a pattern, a "
		                    "divider). Screen readers then skip it.");
		// Its meaning, kept when Alt text is hidden beside it.
		ui::add_paragraph(row, "Screen readers skip this image here.", "field-help")->setId(id + "-hint");
		box->setAttributeValue("aria-describedby", Wt::WString::fromUTF8(id + "-hint " + id + "-help-text"));
		return box;
	}

	place_fields add_place_fields(Wt::WContainerWidget* parent, const std::string& prefix, const std::string& box_id)
	{
		place_fields fields;
		fields.box = parent->addNew<Wt::WContainerWidget>();
		fields.box->setId(box_id.empty() ? prefix + "-placement" : box_id);
		fields.box->setStyleClass("placement-fields");

		// Decorative only first, then what it hides (Alt text and its hint);
		// Credit after, outside that group, so ticking the box moves nothing
		// below it.
		fields.decorative = add_decorative_box(fields.box, prefix + "-decorative", prefix + "-alt");

		auto* const alt_part = fields.box->addNew<Wt::WContainerWidget>();
		alt_part->setStyleClass("place-alt-part");
		fields.alt = add_form_field(alt_part, prefix + "-alt", "Alt text", std::make_unique<Wt::WLineEdit>(), false);
		ui::add_paragraph(alt_part, "Describe what this image shows here.", "field-help")->setId(prefix + "-alt-hint");
		fields.alt.control->setAttributeValue("aria-describedby",
		                                      Wt::WString::fromUTF8(prefix + "-alt-hint " + prefix + "-alt-error"));
		ui::add_field_help(fields.alt, "Alt text",
		                   "What a blind visitor's screen reader says in place of the image. Write what a sighted "
		                   "visitor gets from seeing it: who or what is in it and why it's here, in a sentence or "
		                   "two. Don't start with \"Image of\".");

		fields.credit =
		  add_form_field(fields.box, prefix + "-credit", "Credit", std::make_unique<Wt::WLineEdit>(), false);
		ui::add_field_help(fields.credit, "Credit",
		                   "Who took or made the image, shown with it on the page. Optional.");
		return fields;
	}

	void place_fields::set(const media::place_words& words) const
	{
		alt.control->setValueText(Wt::WString::fromUTF8(words.decorative ? std::string{} : words.alt_text));
		credit.control->setValueText(Wt::WString::fromUTF8(words.credit));
		decorative->setChecked(words.decorative);
	}

	media::place_words place_fields::get() const
	{
		return media::place_words{.alt_text   = alt.control->valueText().toUTF8(),
		                          .credit     = credit.control->valueText().toUTF8(),
		                          .decorative = decorative->isChecked()}
		  .normalized();
	}

	bool place_fields::blank() const
	{
		return !decorative->isChecked() && text::is_blank(alt.control->valueText().toUTF8()) &&
		       text::is_blank(credit.control->valueText().toUTF8());
	}

	placed_image_field::placed_image_field(placed_image_words words, const render_context& ctx,
	                                       std::vector<placement>& placements):
	  m_words{std::move(words)}, m_ctx{ctx}, m_placements{placements}
	{
	}

	void placed_image_field::reset()
	{
		m_key    = {};
		m_fields = {};
		m_shown_key.clear();
	}

	bool placed_image_field::may_see(const std::string& key) const
	{
		return may_edit_content(m_ctx.session) || drafter_visible_keys(m_ctx).contains(key);
	}

	void placed_image_field::build(Wt::WContainerWidget* form, ui::modal_dialog& picker, const form_field& key,
	                               std::string title, std::function<void(const std::string&)> announce,
	                               std::function<void()> on_key_changed, std::function<void()> on_picked)
	{
		reset();
		m_key            = key;
		const auto where = m_words.where;

		// What is chosen is placed: its words as used here, kept in the
		// draft under `where` (drafts spec §4).
		add_choose_image_button(
		  form, picker, m_ctx, m_key, std::move(title), std::move(announce),
		  placement_hook{.where   = where,
		                 .current = [this, where]() -> std::optional<placement> {
			                 const auto found = std::ranges::find(m_placements, where, &placement::where);
			                 return found != m_placements.end() ? std::optional{*found} : std::nullopt;
		                 },
		                 .placed =
		                   [this, where](const placement& made, const picker_review&) {
			                   std::erase_if(m_placements, [&where](const placement& p) { return p.where == where; });
			                   m_placements.push_back(made);
			                   show(made.key, &made);
			                   return true;
		                   }},
		  std::move(on_picked));

		m_fields = add_place_fields(form, where);
		m_fields.box->hide();

		const auto current = trim(m_key.control->valueText().toUTF8());
		if(!current.empty() && may_see(current))
		{
			const auto placed = std::ranges::find_if(
			  m_placements, [&](const placement& p) { return p.where == where && p.key == current; });
			show(current, placed != m_placements.end() ? &*placed : nullptr);
		}
		m_key.control->changed().connect([this] { key_changed(); });
		m_key.control->changed().connect([on_key_changed = std::move(on_key_changed)] { on_key_changed(); });
	}

	void placed_image_field::clear_error()
	{
		clear_field_error(m_key);
		if(m_fields.box != nullptr)
		{
			clear_field_error(m_fields.alt);
		}
	}

	void placed_image_field::mark(const std::string& key, const draft_field_mark& mark)
	{
		if(!mark.needs_alt_text || m_fields.box == nullptr)
		{
			set_field_error(m_key, mark.message);
			return;
		}
		// The fields to describe it in, shown now if they were not (a key
		// typed without JavaScript).
		if(m_fields.box->isHidden() || m_shown_key != key)
		{
			show(key, nullptr);
		}
		set_field_error(m_fields.alt, mark.message);
	}

	std::vector<placement> placed_image_field::placements_for(const std::string& key) const
	{
		// The fields, when shown for the key the item has.
		const bool typed = m_fields.box != nullptr && !m_fields.box->isHidden() && !key.empty() && m_shown_key == key;
		const auto from_fields = [this](placement& p) {
			const auto words = m_fields.get();
			p.alt_text       = words.alt_text;
			p.credit         = words.credit;
			p.decorative     = words.decorative;
		};

		std::vector<placement> out;
		bool                   found = false;
		for(const auto& p: m_placements)
		{
			if(p.where != m_words.where)
			{
				out.push_back(p);
				continue;
			}
			// Only while the item shows the key it was written for.
			if(p.key != key || found)
			{
				continue;
			}
			auto kept = p;
			if(typed)
			{
				from_fields(kept);
			}
			out.push_back(std::move(kept));
			found = true;
		}
		// Words typed for a key with no placement yet (a key named without
		// the picker, or a place with no words before).
		if(!found && typed && !m_fields.blank())
		{
			placement made{.where = m_words.where, .key = key, .from_tray = m_ctx.tray.find_by_key(key).has_value()};
			from_fields(made);
			out.push_back(std::move(made));
		}
		return out;
	}

	void placed_image_field::show(const std::string& key, const placement* with)
	{
		if(m_fields.box == nullptr)
		{
			return;
		}
		m_shown_key = key;
		m_fields.set(with != nullptr ? with->words() : media::place_words{});
		m_fields.box->show();
	}

	void placed_image_field::hide()
	{
		if(m_fields.box == nullptr)
		{
			return;
		}
		m_shown_key.clear();
		m_fields.box->hide();
	}

	void placed_image_field::key_changed()
	{
		if(m_fields.box == nullptr)
		{
			return;
		}
		const auto key = trim(m_key.control->valueText().toUTF8());
		if(!key.empty() && key == m_shown_key && !m_fields.box->isHidden())
		{
			return;
		}
		if(key.empty() || !may_see(key))
		{
			hide();
			return;
		}
		// This place's own words for the image named now, or none: never
		// the words another image had here.
		const auto placed = std::ranges::find_if(
		  m_placements, [&](const placement& p) { return p.where == m_words.where && p.key == key; });
		show(key, placed != m_placements.end() ? &*placed : nullptr);
	}
} // namespace admin
