#include "md_editor.hpp"

#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLabel.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WWebWidget.h>

#include <array>
#include <memory>
#include <regex>
#include <stdexcept>
#include <utility>

#include "build_version.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/icons.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace ui
{
	namespace
	{
		struct toolbar_button
		{
			const char* action; // data-md-action: what md_editor.js does
			const char* id;     // after the prefix
			icon        glyph;
			const char* name;     // the accessible name
			const char* tooltip;  // what a sighted person sees
			const char* shortcut; // aria-keyshortcuts, when it has one
		};

		constexpr std::array<toolbar_button, 8> toolbar_buttons{{
		  {"bold", "bold", icon::bold, "Bold", "Bold (Ctrl+B)", "Control+B"},
		  {"italic", "italic", icon::italic, "Italic", "Italic (Ctrl+I)", "Control+I"},
		  {"link", "link", icon::link, "Link", "Link (Ctrl+K)", "Control+K"},
		  {"heading", "heading", icon::heading, "Heading", "Heading", nullptr},
		  {"bullets", "bullets", icon::bulleted_list, "Bulleted list", "Bulleted list", nullptr},
		  {"numbers", "numbers", icon::numbered_list, "Numbered list", "Numbered list", nullptr},
		  {"quote", "quote", icon::quote, "Quote", "Quote", nullptr},
		  {"code", "code", icon::code, "Code", "Code", nullptr},
		}};

		// The words of the field's label, without the "(required)" span
		// add_form_field writes into it: the label text is always a caller's
		// literal, so stripping tags is enough.
		std::string label_words(Wt::WContainerWidget* parent, const Wt::WTextArea* field)
		{
			for(int i = 0; i < parent->count(); ++i)
			{
				const auto* const label = dynamic_cast<const Wt::WLabel*>(parent->widget(i));
				if(label != nullptr && label->buddy() == field)
				{
					static const std::regex tag{"<[^>]*>"};
					return std::string{text::trim(std::regex_replace(label->text().toUTF8(), tag, ""))};
				}
			}
			return "Text";
		}

		std::string literal(const std::string& value)
		{
			return Wt::WWebWidget::jsStringLiteral(value);
		}
	} // namespace

	md_editor::md_editor(Wt::WTextArea* field, const std::string& id_prefix, std::string site_url,
	                     std::string field_name):
	  m_field{field},
	  m_site_url{std::move(site_url)},
	  m_field_name{std::move(field_name)},
	  m_preview_requested{this, "md-preview"}
	{
		setId(id_prefix + "-editor");
		setStyleClass("md-editor");
		setAttributeValue("data-md-editor", "");
		setAttributeValue("data-md-field", field->id());

		// Write / Preview: the tab pattern. md_editor.js switches them in the
		// browser (dialog.js gives every tablist its arrow keys); the server
		// only draws the preview it is asked for.
		auto* const tabs = addNew<Wt::WContainerWidget>();
		tabs->setId(id_prefix + "-tabs");
		tabs->setStyleClass("md-editor-tabs");
		tabs->setAttributeValue("role", "tablist");
		tabs->setAttributeValue("aria-label", m_field_name);
		const auto add_tab = [&](const std::string& which, const std::string& words, bool selected) {
			auto* const tab =
			  add_family_button(tabs, words, button_family::tab_folder, id_prefix + "-" + which + "-tab");
			tab->setAttributeValue("type", "button");
			tab->setAttributeValue("role", "tab");
			tab->setAttributeValue("aria-controls", id_prefix + "-" + which);
			tab->setAttributeValue("aria-selected", selected ? "true" : "false");
			tab->setAttributeValue("tabindex", selected ? "0" : "-1");
			tab->setAttributeValue("data-md-tab", which);
			tab->toggleStyleClass("is-selected", selected);
		};
		add_tab("write", "Write", true);
		add_tab("preview", "Preview", false);

		auto* const write = addNew<Wt::WContainerWidget>();
		write->setId(id_prefix + "-write");
		write->setStyleClass("md-editor-write");
		write->setAttributeValue("role", "tabpanel");
		write->setAttributeValue("aria-labelledby", id_prefix + "-write-tab");

		// The toolbar: one Tab stop, the arrow keys reach the rest
		// (md_editor.js). Every button is an icon button whose name is its
		// words and whose tooltip adds the shortcut.
		auto* const toolbar = write->addNew<Wt::WContainerWidget>();
		toolbar->setId(id_prefix + "-toolbar");
		toolbar->setStyleClass("md-toolbar");
		toolbar->setAttributeValue("role", "toolbar");
		toolbar->setAttributeValue("aria-label", m_field_name + " formatting");
		toolbar->setAttributeValue("aria-controls", field->id());
		bool first = true;
		for(const auto& b: toolbar_buttons)
		{
			auto* const button = add_icon_button(toolbar, b.glyph, b.name, b.tooltip);
			button->setId(id_prefix + "-" + b.id);
			button->setAttributeValue("data-md-action", b.action);
			button->setAttributeValue("tabindex", first ? "0" : "-1");
			if(b.shortcut != nullptr)
			{
				button->setAttributeValue("aria-keyshortcuts", b.shortcut);
			}
			first = false;
		}

		// The field itself, now the editor's.
		field->addStyleClass("md-editor-field");

		// Without JavaScript only: a Preview button that posts the form. With
		// it, the tab asks instead, and a second Preview would be one too many.
		addNew<scripted_slot>([](Wt::WContainerWidget*) {},
		                      [this, id_prefix](Wt::WContainerWidget* slot) {
			                      slot->setStyleClass("md-editor-nojs");
			                      auto* const button = add_button(slot, "Preview", button_kind::secondary,
			                                                      id_prefix + "-preview-button", button_size::small);
			                      set_button_label(button, "Preview", m_field_name);
			                      button->clicked().connect([this] { show_preview(m_field->text().toUTF8()); });
		                      });

		m_preview = addNew<Wt::WContainerWidget>();
		m_preview->setId(id_prefix + "-preview");
		m_preview->setStyleClass("md-preview");
		m_preview->setAttributeValue("role", "tabpanel");
		m_preview->setAttributeValue("aria-labelledby", id_prefix + "-preview-tab");
		// The tab pattern's panel is a Tab stop of its own, so a keyboard
		// reaches the words after the tab.
		m_preview->setAttributeValue("tabindex", "0");

		// Connected before anything renders, so Wt accepts the browser's emit.
		m_preview_requested.connect([this](const std::string& markdown) {
			show_preview(markdown);
			// The preview is drawn: md_editor.js stops hiding the old one.
			doJavaScript("window.ntrMd&&ntrMd.previewed(" + literal(id()) + ");");
		});

		if(auto* const app = Wt::WApplication::instance())
		{
			app->require("/js/md_editor.js?v=" BUILD_VERSION);
		}
		define_preview_function();
	}

	void md_editor::define_preview_function()
	{
		// One entry per editor in a page-wide table md_editor.js calls by the
		// editor's id: a JSignal's call, never a JSlot (CLAUDE.md). Sent again
		// on the Ajax upgrade, because the first, plain-HTML render runs none;
		// ntrMd.ready then asks for a Preview pressed before it.
		doJavaScript("(window.ntrMdPreview=window.ntrMdPreview||{})[" + literal(id()) + "]=function(v){" +
		             m_preview_requested.createCall({"v"}) + "};window.ntrMd&&ntrMd.ready&&ntrMd.ready(" +
		             literal(id()) + ");");
	}

	void md_editor::enableAjax()
	{
		Wt::WContainerWidget::enableAjax();
		define_preview_function();
	}

	void md_editor::show_preview(const std::string& markdown)
	{
		// A fresh child every time, so a preview of the same text is still an
		// update the browser receives.
		m_preview->clear();
		m_preview->setAttributeValue("data-md-shown", "");
		if(text::is_blank(markdown))
		{
			add_block(m_preview, "Nothing to preview.", "md-preview-empty");
			return;
		}
		// XHTML, never UnsafeXHTML: content::markdown_to_html runs cmark
		// without CMARK_OPT_UNSAFE (raw HTML and dangerous link schemes are
		// dropped), and Wt's filter runs over it again. Format before text.
		auto* const body = m_preview->addNew<Wt::WText>();
		body->setInline(false);
		body->setStyleClass("prose md-preview-body");
		body->setTextFormat(Wt::TextFormat::XHTML);
		body->setText(Wt::WString::fromUTF8(render_markdown(markdown, m_site_url, m_own_links)));
	}

	md_editor* add_md_editor(Wt::WContainerWidget* parent, Wt::WTextArea* field, std::string id_prefix,
	                         std::string site_url)
	{
		if(parent == nullptr || field == nullptr || field->parent() != parent)
		{
			throw std::invalid_argument("add_md_editor: the field must be a child of the parent");
		}
		const auto  name   = label_words(parent, field);
		const int   index  = parent->indexOf(field);
		auto        owned  = parent->removeWidget(field);
		auto* const editor = parent->insertNew<md_editor>(index, field, id_prefix, std::move(site_url), name);
		// Into the Write panel, after the toolbar.
		auto* const write = dynamic_cast<Wt::WContainerWidget*>(editor->widget(1));
		write->addWidget(std::move(owned));
		return editor;
	}

	md_editor* add_md_editor(Wt::WTextArea* field, std::string id_prefix, std::string site_url)
	{
		auto* const parent = field != nullptr ? dynamic_cast<Wt::WContainerWidget*>(field->parent()) : nullptr;
		if(parent == nullptr)
		{
			throw std::invalid_argument("add_md_editor: the field must sit in a container");
		}
		return add_md_editor(parent, field, std::move(id_prefix), std::move(site_url));
	}
} // namespace ui
