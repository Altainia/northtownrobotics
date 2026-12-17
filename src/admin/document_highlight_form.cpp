#include "admin/document_highlight_form.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WButtonGroup.h>
#include <Wt/WComboBox.h>
#include <Wt/WDateTime.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WRadioButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <charconv>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "attendance/team_clock.hpp"
#include "documents/highlight.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		constexpr std::string_view form_id = "documents-highlight-form";
		constexpr std::string_view prefix  = "documents-highlight-";

		std::string id_of(std::string_view part)
		{
			return std::string{prefix} + std::string{part};
		}

		// A field whose words a screen reader hears from a visually hidden
		// label: For's count and unit, and Until's date, each beside its
		// radio's visible word.
		form_field add_quiet_field(Wt::WContainerWidget* parent, std::string_view part, const std::string& label_text,
		                           std::unique_ptr<Wt::WFormWidget> control, const std::string& described_by = {})
		{
			auto* const label = parent->addNew<Wt::WLabel>();
			ui::set_plain_text(label, label_text);
			label->addStyleClass("visually-hidden");
			auto* const widget = parent->addWidget(std::move(control));
			widget->setId(id_of(part));
			label->setBuddy(widget);
			const auto error_id = id_of(part) + "-error";
			widget->setAttributeValue(
			  "aria-describedby",
			  Wt::WString::fromUTF8(described_by.empty() ? error_id : described_by + " " + error_id));
			auto* const error = parent->addNew<Wt::WText>();
			error->setTextFormat(Wt::TextFormat::Plain);
			error->setId(error_id);
			error->setInline(false);
			error->setStyleClass("field-error");
			return form_field{widget, error};
		}

		// A whole number as typed, or 0 (which highlight_end refuses) for
		// anything else: never an exception on what a visitor typed.
		int parse_count(std::string_view typed)
		{
			const auto text = text::trim(typed);
			if(text.empty() || text.size() > 4 ||
			   !std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; }))
			{
				return 0;
			}
			int        value  = 0;
			const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
			return result.ec == std::errc{} ? value : 0;
		}

		std::chrono::sys_seconds seconds_of(const Wt::WDateTime& at)
		{
			return std::chrono::time_point_cast<std::chrono::seconds>(at.toTimePoint());
		}
	} // namespace

	document_highlight_form::document_highlight_form(documents_admin_deps deps, options opts):
	  m_deps{std::move(deps)}, m_options{std::move(opts)}
	{
		const auto found = m_deps.db.find(m_options.document);
		if(!found.has_value())
		{
			m_sentence = documents::sentence_for(documents::document_error::not_found);
			return;
		}
		m_ready   = true;
		m_heading = "Highlight “" + found->title + "”";

		setId(std::string{form_id});
		setStyleClass("documents-highlight-form");
		ui::track_dirty(this, std::string{form_id});
		m_status.attach(this, m_options.summary_id, false);

		const auto now         = Wt::WDateTime::currentDateTime();
		const bool highlighted = documents::highlighted_now(*found, now);
		const bool has_end     = highlighted && found->highlight_until.isValid();

		auto* const choice = addNew<Wt::WContainerWidget>();
		choice->setHtmlTagName("fieldset");
		choice->setStyleClass("documents-highlight-choice");
		ui::add_tagged(choice, "legend", "How long", "visually-hidden");

		m_group          = std::make_shared<Wt::WButtonGroup>();
		const auto radio = [this](Wt::WContainerWidget* option, std::string_view part, const std::string& words) {
			auto* const button = option->addNew<Wt::WRadioButton>();
			button->setId(id_of(part));
			m_group->addButton(button);
			auto* const label = option->addNew<Wt::WLabel>();
			ui::set_plain_text(label, words);
			label->setBuddy(button);
			return button;
		};
		const auto option = [choice](std::string_view part) {
			auto* const row = choice->addNew<Wt::WContainerWidget>();
			row->setStyleClass("documents-highlight-option documents-highlight-option-" + std::string{part});
			return row;
		};

		m_indefinitely = radio(option("indefinitely"), "indefinitely", "Indefinitely");

		auto* const span     = option("for");
		m_for                = radio(span, "for", "For");
		auto* const for_part = span->addNew<Wt::WContainerWidget>();
		for_part->setStyleClass("documents-highlight-part");
		auto count = std::make_unique<Wt::WLineEdit>();
		count->setAttributeValue("inputmode", "numeric");
		count->setAttributeValue("autocomplete", "off");
		count->setAttributeValue("size", "4");
		count->setValueText("2");
		m_count                 = add_quiet_field(for_part, "count", "Number of days or weeks", std::move(count));
		auto        unit        = std::make_unique<Wt::WComboBox>();
		auto* const unit_select = unit.get();
		unit_select->addItem("days");
		unit_select->addItem("weeks");
		unit_select->setCurrentIndex(1);
		auto* const unit_label = for_part->addNew<Wt::WLabel>();
		ui::set_plain_text(unit_label, "Days or weeks");
		unit_label->addStyleClass("visually-hidden");
		m_unit = for_part->addWidget(std::move(unit));
		m_unit->setId(id_of("unit"));
		unit_label->setBuddy(m_unit);
		// The count's error after both controls, so the two sit on one line.
		for_part->addWidget(for_part->removeWidget(m_count.error));

		auto* const end        = option("until");
		m_until                = radio(end, "until", "Until");
		auto* const until_part = end->addNew<Wt::WContainerWidget>();
		until_part->setStyleClass("documents-highlight-part");
		auto date = std::make_unique<Wt::WLineEdit>();
		// A native attribute, so a browser without JavaScript still offers
		// its picker (the event editor's dates do the same).
		date->setAttributeValue("type", "date");
		if(has_end)
		{
			date->setValueText(Wt::WString::fromUTF8(
			  attendance::iso_day(documents::last_day_of(seconds_of(found->highlight_until), m_options.zone))));
		}
		m_date           = add_quiet_field(until_part, "date", "Last day", std::move(date), id_of("date-hint"));
		auto* const hint = ui::add_paragraph(until_part, "through the end of that day", "field-help");
		hint->setId(id_of("date-hint"));
		until_part->addWidget(until_part->removeWidget(m_date.error));

		m_group->setCheckedButton(has_end ? m_until : m_indefinitely);

		auto* const actions = ui::add_form_actions(this);
		if(highlighted)
		{
			// A removal that is not a question's answer: at the row's far left.
			auto* const stop = ui::add_button(ui::form_actions_start(actions), "Stop highlighting",
			                                  ui::button_kind::secondary, id_of("stop"));
			stop->setAttributeValue("formnovalidate", "formnovalidate");
			stop->clicked().connect([this] { press_stop(); });
		}
		if(m_options.popup)
		{
			auto* const cancel = ui::add_button(actions, "Cancel", ui::button_kind::secondary, id_of("cancel"));
			cancel->setAttributeValue("type", "button");
			cancel->setAttributeValue("data-dialog-action", "request-close");
		}
		else
		{
			auto* const cancel = actions->addNew<Wt::WAnchor>(ui::page_link("/admin/documents"));
			ui::set_plain_text(cancel, "Cancel");
			cancel->setId(id_of("cancel"));
			ui::style_as_button(cancel, ui::button_kind::secondary, ui::button_size::normal);
		}
		auto* const save = ui::add_button(actions, "Highlight", ui::button_kind::primary, id_of("save"));
		// Without JavaScript the page is one form: a browser's own check of
		// the date would stop the press before the server could say what is
		// wrong in the site's words.
		save->setAttributeValue("formnovalidate", "formnovalidate");
		save->clicked().connect([this] { press_save(); });
	}

	document_highlight_form::~document_highlight_form() = default;

	Wt::WFormWidget* document_highlight_form::chosen_radio() const
	{
		if(m_group == nullptr)
		{
			return nullptr;
		}
		return m_group->checkedButton();
	}

	void document_highlight_form::clear_errors()
	{
		m_status.clear();
		clear_field_error(m_count);
		clear_field_error(m_date);
	}

	void document_highlight_form::report_gone(const std::string& sentence)
	{
		if(m_options.gone)
		{
			// Last: the receiver may close the popup holding this form.
			m_options.gone(sentence);
			return;
		}
		m_status.report(sentence);
	}

	std::optional<documents::document_entry> document_highlight_form::recheck(const std::string& what_did_not_happen)
	{
		if(!m_ready)
		{
			return std::nullopt;
		}
		const auto refusal = documents_press_refusal(m_deps, what_did_not_happen);
		if(!refusal.has_value())
		{
			// Signed out: the screen is retired. Nothing more.
			return std::nullopt;
		}
		clear_errors();
		if(!refusal->empty())
		{
			m_status.report(*refusal);
			return std::nullopt;
		}
		auto found = m_deps.db.find(m_options.document);
		if(!found.has_value())
		{
			report_gone(documents::sentence_for(documents::document_error::not_found));
			return std::nullopt;
		}
		return found;
	}

	void document_highlight_form::press_save()
	{
		const auto found = recheck("highlighted");
		if(!found.has_value())
		{
			return;
		}

		// Only the chosen radio's fields: without scripts every field is
		// posted, the others too, and they are ignored even when invalid.
		documents::highlight_choice choice;
		auto*                       picked = m_group->checkedButton();
		if(picked == m_for)
		{
			choice.how   = documents::highlight_choice::kind::for_span;
			choice.count = parse_count(m_count.control->valueText().toUTF8());
			choice.unit  = m_unit->currentIndex() == 1 ? documents::span_unit::weeks : documents::span_unit::days;
		}
		else if(picked == m_until)
		{
			choice.how        = documents::highlight_choice::kind::until;
			choice.until_date = text::trim_copy(m_date.control->valueText().toUTF8());
		}

		const auto now = Wt::WDateTime::currentDateTime();
		const auto end = documents::highlight_end(choice, seconds_of(now), m_options.zone);
		if(!end)
		{
			const auto sentence = std::string{documents::highlight_refusal_sentence(end.error(), choice.unit)};
			// A choice outside the three kinds names no field: only the summary.
			if(end.error() == documents::highlight_refusal::bad_count)
			{
				set_field_error(m_count, sentence);
			}
			else if(end.error() != documents::highlight_refusal::unknown_choice)
			{
				set_field_error(m_date, sentence);
			}
			m_status.report(sentence);
			return;
		}
		std::optional<Wt::WDateTime> until;
		if(end->has_value())
		{
			until = Wt::WDateTime::fromTimePoint(**end);
		}
		const auto result = m_deps.db.set_highlight(m_options.document, until, m_deps.session.user_id, now);
		if(!result)
		{
			const auto sentence = documents::sentence_for(result.error());
			if(result.error() == documents::document_error::not_found)
			{
				report_gone(sentence);
				return;
			}
			m_status.report(sentence);
			return;
		}
		ui::mark_clean(std::string{form_id});
		if(m_options.saved)
		{
			// Last, as gone above.
			m_options.saved("Highlighted “" + found->title + "”.");
		}
	}

	void document_highlight_form::press_stop()
	{
		const auto found = recheck("changed");
		if(!found.has_value())
		{
			return;
		}
		const auto result = m_deps.db.stop_highlight(m_options.document);
		if(!result)
		{
			const auto sentence = documents::sentence_for(result.error());
			if(result.error() == documents::document_error::not_found)
			{
				report_gone(sentence);
				return;
			}
			m_status.report(sentence);
			return;
		}
		ui::mark_clean(std::string{form_id});
		if(m_options.saved)
		{
			m_options.saved("Stopped highlighting “" + found->title + "”.");
		}
	}
} // namespace admin
