#include "key_chooser.hpp"

#include <Wt/WComboBox.h>
#include <Wt/WLineEdit.h>

#include <memory>

#include "text.hpp"

namespace admin
{
	namespace
	{
		constexpr const char* placeholder_label = "Choose a key…";
		constexpr const char* other_label       = "Another key…";

		void show_other(const form_field& other, bool show)
		{
			// The whole .field group: label and error element go with the input.
			other.control->parent()->setHidden(!show);
		}
	} // namespace

	key_chooser::key_chooser(Wt::WContainerWidget*             parent,
	                         const std::string&                id_prefix,
	                         const std::vector<missing_image>& missing,
	                         const std::string&                prefill)
	{
		auto combo = std::make_unique<Wt::WComboBox>();
		combo->addItem(Wt::WString::fromUTF8(placeholder_label));
		for(const auto& row: missing)
		{
			m_keys.push_back(row.key);
			combo->addItem(Wt::WString::fromUTF8(row.key + " — " + describe_uses(row.uses)));
		}
		combo->addItem(Wt::WString::fromUTF8(other_label));
		auto* const combo_raw = combo.get();

		m_select = add_form_field(parent, id_prefix + "-key-select", "Key", std::move(combo), true);
		m_other  = add_form_field(parent, id_prefix + "-key-other", "New key", std::make_unique<Wt::WLineEdit>(), false);

		const auto trimmed = std::string{text::trim(prefill)};
		int        index   = 0;
		if(!trimmed.empty())
		{
			index = static_cast<int>(combo_raw->count()) - 1;
			for(std::size_t i = 0; i < m_keys.size(); ++i)
			{
				if(m_keys[i] == trimmed)
				{
					index = static_cast<int>(i) + 1;
				}
			}
			if(index == combo_raw->count() - 1)
			{
				m_other.control->setValueText(Wt::WString::fromUTF8(trimmed));
			}
		}
		combo_raw->setCurrentIndex(index);
		show_other(m_other, another_chosen());

		combo_raw->changed().connect(
		  [combo_raw, other = m_other]
		  {
			  // Pointers into the widget tree, not `this`: the chooser object
			  // may be gone while its widgets are still on the page.
			  const bool another = combo_raw->currentIndex() == combo_raw->count() - 1;
			  show_other(other, another);
			  if(another)
			  {
				  other.control->setFocus();
			  }
		  });
	}

	bool key_chooser::another_chosen() const
	{
		auto* const combo = static_cast<Wt::WComboBox*>(m_select.control);
		return combo->currentIndex() == combo->count() - 1;
	}

	std::string key_chooser::key() const
	{
		auto* const combo = static_cast<Wt::WComboBox*>(m_select.control);
		const int   index = combo->currentIndex();
		if(index <= 0)
		{
			return {};
		}
		if(another_chosen())
		{
			return text::trim_copy(m_other.control->valueText().toUTF8());
		}
		return m_keys.at(static_cast<std::size_t>(index) - 1);
	}

	Wt::WFormWidget* key_chooser::focus_target() const
	{
		return focus_field().control;
	}

	void key_chooser::clear_errors() const
	{
		clear_field_error(m_select);
		clear_field_error(m_other);
	}

	form_field key_chooser::focus_field() const
	{
		return another_chosen() ? m_other : m_select;
	}

	std::string check_adopt_fields(const key_chooser& chooser, const form_field& alt)
	{
		chooser.clear_errors();
		clear_field_error(alt);
		const bool no_key = chooser.key().empty();
		const bool no_alt = text::is_blank(alt.control->valueText().toUTF8());
		if(no_key)
		{
			set_field_error(chooser.focus_field(), "Choose a key.");
		}
		if(no_alt)
		{
			set_field_error(alt, "Give the image alt text.");
		}
		if(no_key)
		{
			return "Choose a key, or pick Another key… and type one.";
		}
		if(no_alt)
		{
			return "Every image needs alt text — a sentence describing what is in it, for anyone who cannot see it.";
		}
		return {};
	}
} // namespace admin
