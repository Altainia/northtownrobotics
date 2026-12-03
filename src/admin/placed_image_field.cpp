#include "placed_image_field.hpp"

#include <Wt/WLineEdit.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <ranges>

#include "admin/editor_widgets.hpp"
#include "admin/image_picker.hpp"
#include "admin/revocation.hpp"
#include "text.hpp"

namespace admin
{
	placed_image_field::placed_image_field(placed_image_words words, const render_context& ctx,
	                                       std::vector<placement>& placements):
	  m_words{std::move(words)}, m_ctx{ctx}, m_placements{placements}
	{
	}

	void placed_image_field::reset()
	{
		m_key = m_alt = m_credit = {};
		m_box = nullptr;
		m_shown_key.clear();
	}

	bool placed_image_field::may_see(const std::string& key) const
	{
		return may_edit_content(m_ctx.session) || drafter_visible_keys(m_ctx).contains(key);
	}

	void placed_image_field::build(Wt::WContainerWidget*                   form,
	                               ui::modal_dialog&                       picker,
	                               const form_field&                       key,
	                               std::string                             title,
	                               std::function<void(const std::string&)> announce,
	                               std::function<void()>                   mark_dirty)
	{
		reset();
		m_key            = key;
		const auto where = m_words.where;

		// What is chosen is placed: its alt text as used here, kept in the
		// draft under `where` (drafts spec §4).
		add_choose_image_button(
		  form, picker, m_ctx, m_key, std::move(title), std::move(announce),
		  placement_hook{.where   = where,
		                 .current = [this, where]() -> std::optional<placement>
		                 {
			                 const auto found = std::ranges::find(m_placements, where, &placement::where);
			                 return found != m_placements.end() ? std::optional{*found} : std::nullopt;
		                 },
		                 .placed = [this, where](const placement& made, const picker_review&)
		                 {
			                 std::erase_if(m_placements, [&where](const placement& p) { return p.where == where; });
			                 m_placements.push_back(made);
			                 show(made.key, &made);
			                 return true;
		                 }});

		m_box = form->addNew<Wt::WContainerWidget>();
		m_box->setId(where + "-placement");
		m_box->setStyleClass("placement-fields");
		m_alt    = add_form_field(m_box, where + "-alt", "Alt text, as used here", std::make_unique<Wt::WLineEdit>(), false);
		m_credit = add_form_field(m_box, where + "-credit", "Credit", std::make_unique<Wt::WLineEdit>(), false);
		m_box->hide();

		const auto current = trim(m_key.control->valueText().toUTF8());
		const auto placed  = std::ranges::find_if(m_placements, [&](const placement& p)
		                                          { return p.where == where && p.key == current; });
		if(!current.empty() && may_see(current) &&
		   (placed != m_placements.end() || m_ctx.tray.find_by_key(current).has_value()))
		{
			show(current, placed != m_placements.end() ? &*placed : nullptr);
		}
		m_key.control->changed().connect([this] { key_changed(); });
		m_key.control->changed().connect([mark_dirty = std::move(mark_dirty)] { mark_dirty(); });
	}

	bool placed_image_field::valid(const std::string& key, bool kept, const std::string& refused,
	                               const std::function<void(const std::string&)>& report)
	{
		clear_field_error(m_key);
		if(key.empty())
		{
			return true;
		}
		// Not the drafter's choice: what the live item shows, or what the
		// saved draft already holds (a coach put it in), is kept as it is.
		if(!may_see(key) && !kept)
		{
			set_field_error(m_key, "That key is not one you can use here. Choose an image with Choose image….");
			report(refused + ": the " + m_words.key_noun + " is not one you can use.");
			return false;
		}
		// A photo still in the tray goes on the site only with the alt text
		// its placement carries (drafts spec §4).
		if(m_ctx.tray.find_by_key(key).has_value())
		{
			const auto placements = placements_for(key);
			const auto placed     = std::ranges::find(placements, m_words.where, &placement::where);
			if(placed == placements.end() || text::is_blank(placed->alt_text))
			{
				if(m_box != nullptr && (m_box->isHidden() || m_shown_key != key))
				{
					show(key, nullptr);
				}
				set_field_error(m_key,
				                "This photo is not on the site yet, so it needs alt text: say what it shows in "
				                "\"Alt text, as used here\".");
				report(refused + ": the " + m_words.photo_noun + " needs alt text.");
				return false;
			}
		}
		return true;
	}

	std::vector<placement> placed_image_field::placements_for(const std::string& key) const
	{
		// The fields, when shown for the key the item has.
		const bool typed = m_box != nullptr && !m_box->isHidden() && !key.empty() && m_shown_key == key;
		const auto from_fields = [this](placement& p)
		{
			p.alt_text = trim(m_alt.control->valueText().toUTF8());
			p.credit   = trim(m_credit.control->valueText().toUTF8());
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
		// Words typed for a key with no placement yet (a tray photo named
		// without the picker).
		if(!found && typed)
		{
			placement made{.where = m_words.where, .key = key, .from_tray = m_ctx.tray.find_by_key(key).has_value()};
			from_fields(made);
			out.push_back(std::move(made));
		}
		return out;
	}

	void placed_image_field::show(const std::string& key, const placement* with)
	{
		if(m_box == nullptr)
		{
			return;
		}
		m_shown_key = key;
		m_alt.control->setValueText(Wt::WString::fromUTF8(with != nullptr ? with->alt_text : ""));
		m_credit.control->setValueText(Wt::WString::fromUTF8(with != nullptr ? with->credit : ""));
		m_box->show();
	}

	void placed_image_field::hide()
	{
		if(m_box == nullptr)
		{
			return;
		}
		m_shown_key.clear();
		m_box->hide();
	}

	void placed_image_field::key_changed()
	{
		if(m_box == nullptr)
		{
			return;
		}
		const auto key = trim(m_key.control->valueText().toUTF8());
		if(!key.empty() && key == m_shown_key && !m_box->isHidden())
		{
			return;
		}
		const auto placed = std::ranges::find_if(m_placements, [&](const placement& p)
		                                         { return p.where == m_words.where && p.key == key; });
		if(key.empty())
		{
			hide();
		}
		else if(placed != m_placements.end() && may_see(key))
		{
			show(key, &*placed);
		}
		else if(m_ctx.tray.find_by_key(key).has_value())
		{
			show(key, nullptr);
		}
		else
		{
			hide();
		}
	}
} // namespace admin
