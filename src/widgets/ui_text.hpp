#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WString.h>
#include <Wt/WText.h>

#include <initializer_list>
#include <string>
#include <string_view>

// The text-bearing widgets every screen is built out of.
//
// These lived in admin/editor_widgets.hpp, which is where they were first
// needed and where four admin screens still reach them. Nothing about them is
// admin-specific, and the namespace was the whole problem: tasks/, widgets/
// and pages/ could not see them, so they wrote the same two calls out by hand
// 82 times between them, most with their own copy of the comment explaining
// why the order matters.
//
// That order is the point. WText sanitises inside setText(), against whatever
// format is current at THAT instant, so setText()-then-setTextFormat(Plain)
// escapes nothing at all and silently stores markup a person typed. This
// branch has shipped that exact inversion five times by its own comments'
// count, in three different modules. It is not a rule anyone forgets because
// they are careless; it is a rule that is invisible at the call site, which is
// why it belongs behind a function rather than in a comment beside each pair.
//
// Header-only and inline, for the reason editor_widgets.hpp already gives:
// the top-level CMakeLists globs src/*.cpp, but tests/CMakeLists.txt writes
// each target's sources by hand, so a new translation unit would have to be
// added to dozens of test executables to buy nothing.
namespace ui
{
	// Anything Wt gives a text format and a text: WText, but also WAnchor and
	// WLabel, which are separate hierarchies (WAnchor derives from
	// WContainerWidget, WLabel from WInteractWidget) and so cannot share a
	// base-class parameter. A template rather than three overloads, because
	// the rule is about the ORDER of two calls and has nothing to say about
	// which widget receives them.
	template<class Widget>
	concept takes_plain_text = requires(Widget* w) {
		w->setTextFormat(Wt::TextFormat::Plain);
		w->setText(Wt::WString{});
	};

	// Format BEFORE text, always. See the header comment.
	template<takes_plain_text Widget>
	void set_plain_text(Widget* widget, std::string_view value)
	{
		widget->setTextFormat(Wt::TextFormat::Plain);
		widget->setText(Wt::WString::fromUTF8(std::string{value}));
	}

	namespace detail
	{
		inline Wt::WText* styled(Wt::WText* text, std::string_view style)
		{
			if(!style.empty())
			{
				text->setStyleClass(std::string{style});
			}
			return text;
		}
	} // namespace detail

	// An inline run of plain text.
	inline Wt::WText* add_text(Wt::WContainerWidget* parent, std::string_view value, std::string_view style = {})
	{
		auto* const text = detail::styled(parent->addNew<Wt::WText>(), style);
		set_plain_text(text, value);
		return text;
	}

	// A block of plain text that is NOT prose — a status line, a byline, a
	// field-help note. Renders a <div>, which is what setInline(false) alone
	// produced at the sites this replaces.
	//
	// Deliberately distinct from add_paragraph: reaching for that one here
	// would silently change the element, and a screen reader's "next
	// paragraph" command would start stopping on things that are not
	// paragraphs. When the text IS prose, use add_paragraph and get the <p>.
	inline Wt::WText* add_block(Wt::WContainerWidget* parent, std::string_view value, std::string_view style = {})
	{
		auto* const text = detail::styled(parent->addNew<Wt::WText>(), style);
		text->setInline(false);
		set_plain_text(text, value);
		return text;
	}

	// A paragraph of plain prose. Spelled out because setInline(false) alone
	// renders a <div>, not a <p>: the tag has to be named as well, and a
	// paragraph of prose emitted as a bare <div> is not what a screen
	// reader's "next paragraph" command moves to.
	inline Wt::WText* add_paragraph(Wt::WContainerWidget* parent, std::string_view value, std::string_view style = {})
	{
		auto* const text = detail::styled(parent->addNew<Wt::WText>(), style);
		text->setHtmlTagName("p");
		text->setInline(false);
		set_plain_text(text, value);
		return text;
	}

	// A block element of a named tag, carrying plain text. The general form:
	// <dt>, <dd>, <li>, <figcaption> and the headings below all go through it.
	inline Wt::WText* add_tagged(Wt::WContainerWidget* parent,
	                             std::string_view      tag,
	                             std::string_view      value,
	                             std::string_view      style = {})
	{
		auto* const text = detail::styled(parent->addNew<Wt::WText>(), style);
		text->setHtmlTagName(std::string{tag});
		text->setInline(false);
		set_plain_text(text, value);
		return text;
	}

	// A heading at an explicit level. The shell owns the page's single <h1>,
	// so a screen's own headings start at <h2> and must never skip a level on
	// the way down — a screen reader's heading list is the document outline,
	// and a gap in it reads as a missing section.
	//
	// Same mechanics as add_tagged; a separate name because "which heading
	// level is this" is a question worth being asked at the call site.
	inline Wt::WText* add_heading(Wt::WContainerWidget* parent,
	                              std::string_view      tag,
	                              std::string_view      value,
	                              std::string_view      style = {})
	{
		return add_tagged(parent, tag, value, style);
	}

	// ── Tables ────────────────────────────────────────────────────────────

	// The <td> itself, for a cell that carries attributes (colspan, a custom
	// property) rather than only text. add_cell is this plus the text.
	inline Wt::WContainerWidget* add_data_cell(Wt::WContainerWidget* row, std::string_view style = {})
	{
		auto* const cell = row->addNew<Wt::WContainerWidget>();
		cell->setHtmlTagName("td");
		if(!style.empty())
		{
			cell->setStyleClass(std::string{style});
		}
		return cell;
	}

	inline Wt::WText* add_cell(Wt::WContainerWidget* row, std::string_view value, std::string_view style = {})
	{
		auto* const text = detail::styled(add_data_cell(row)->addNew<Wt::WText>(), style);
		set_plain_text(text, value);
		return text;
	}

	// Without scope, a screen reader cannot tell a column header from a row
	// header, and axe flags the table.
	inline Wt::WText* add_header_cell(Wt::WContainerWidget* row, std::string_view label)
	{
		auto* const cell = row->addNew<Wt::WContainerWidget>();
		cell->setHtmlTagName("th");
		cell->setAttributeValue("scope", "col");
		auto* const text = cell->addNew<Wt::WText>();
		set_plain_text(text, label);
		return text;
	}

	// The counterpart to add_header_cell, for a table whose first cell in
	// each row names that row rather than holding data. Written out by hand
	// at three sites before this existed (the inbox's fact list, the
	// dashboard's counts, the timeline's task column) — the same scope
	// attribute, the same failure without it.
	inline Wt::WText* add_row_header(Wt::WContainerWidget* row, std::string_view label)
	{
		auto* const cell = row->addNew<Wt::WContainerWidget>();
		cell->setHtmlTagName("th");
		cell->setAttributeValue("scope", "row");
		auto* const text = cell->addNew<Wt::WText>();
		set_plain_text(text, label);
		return text;
	}

	inline Wt::WContainerWidget* add_row(Wt::WContainerWidget* body)
	{
		auto* const row = body->addNew<Wt::WContainerWidget>();
		row->setHtmlTagName("tr");
		return row;
	}

	// A <table> with a <caption> and an empty header row, returning the <tbody>
	// rows go in and handing back the header row through `header_row_out`.
	//
	// The caption is not decoration: it is what a screen reader announces when
	// the table is reached, and a table without one is announced only as "table
	// with six columns". Taking it as a required parameter is what makes it
	// impossible to build one of these tables without answering the question —
	// tasks/settings_view.cpp built its change log by hand and shipped without
	// a caption, which is exactly the omission this shape prevents.
	//
	// This out-parameter form exists for the one caller whose column COUNT is
	// only known at render time (the timeline draws one column per day in a
	// window the viewer chooses). Every fixed-column table wants the overload
	// below instead.
	inline Wt::WContainerWidget* add_table(Wt::WContainerWidget*  parent,
	                                       std::string_view       caption_text,
	                                       Wt::WContainerWidget** header_row_out,
	                                       std::string_view       style = "admin-table")
	{
		auto* const table = parent->addNew<Wt::WContainerWidget>();
		table->setHtmlTagName("table");
		if(!style.empty())
		{
			table->setStyleClass(std::string{style});
		}

		auto* const caption = table->addNew<Wt::WContainerWidget>();
		caption->setHtmlTagName("caption");
		set_plain_text(caption->addNew<Wt::WText>(), caption_text);

		auto* const head = table->addNew<Wt::WContainerWidget>();
		head->setHtmlTagName("thead");
		*header_row_out = add_row(head);

		auto* const rows = table->addNew<Wt::WContainerWidget>();
		rows->setHtmlTagName("tbody");
		return rows;
	}

	// The form nearly every table wants: fixed columns, named here.
	inline Wt::WContainerWidget* add_table(Wt::WContainerWidget*                    parent,
	                                       std::string_view                         caption_text,
	                                       std::initializer_list<const char* const> headers,
	                                       std::string_view                         style = "admin-table")
	{
		Wt::WContainerWidget* header_row = nullptr;
		auto* const           rows       = add_table(parent, caption_text, &header_row, style);
		for(const auto* const label: headers)
		{
			add_header_cell(header_row, label);
		}
		return rows;
	}
} // namespace ui
