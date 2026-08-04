#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <charconv>
#include <initializer_list>
#include <string>
#include <system_error>
#include <vector>

#include "admin/entity_snapshot.hpp"

namespace admin
{
	// The pieces every admin screen is built out of.
	//
	// Extracted rather than copied a fourth time. page_editor.cpp,
	// history_view.cpp and the three entity editors all render the same
	// plain-text cell, the same scoped header cell and the same
	// caption-and-thead table, and the rules those encode — format before
	// text, scope on every <th> — are ones that break silently when one copy
	// drifts. paths.hpp carries the same note about a hand-maintained list
	// that drifted twice before it was made the single source.
	//
	// Header-only and inline: these are half a dozen lines each, the top-level
	// CMakeLists globs src/*.cpp, and a new translation unit would have to be
	// added to nine test executables to buy nothing.

	// Leading and trailing whitespace off a person-typed field. A slug typed
	// with a trailing space is not the slug the coach believes they typed.
	inline std::string trim(const std::string& text)
	{
		const auto first = text.find_first_not_of(" \t\r\n");
		if(first == std::string::npos)
		{
			return {};
		}
		const auto last = text.find_last_not_of(" \t\r\n");
		return text.substr(first, last - first + 1);
	}

	// from_chars rather than stoi: a numeric field is free text a coach types,
	// and stoi throws on "" and on "abc". A malformed number must leave the
	// stored value alone, not abort the save with an exception escaping into a
	// Wt event handler — where it becomes a 500 rather than a message.
	inline int parse_int(const std::string& text, int fallback)
	{
		const auto trimmed = trim(text);
		int        value   = 0;
		const auto begin   = trimmed.data();
		const auto end     = begin + trimmed.size();
		const auto result  = std::from_chars(begin, end, value);
		if(result.ec != std::errc{} || result.ptr != end)
		{
			return fallback;
		}
		return value;
	}

	// Format BEFORE text, always. WText sanitises inside setText() against
	// whatever format is current at that instant, so the reverse order escapes
	// nothing and silently drops flagged markup from the string it stores. See
	// widgets/form_field.hpp; this branch's predecessor shipped the wrong order
	// four times, and every value passed through here is person-typed.
	inline void set_plain_text(Wt::WText* text, const std::string& value)
	{
		text->setTextFormat(Wt::TextFormat::Plain);
		text->setText(Wt::WString::fromUTF8(value));
	}

	inline Wt::WText* add_cell(Wt::WContainerWidget* row, const std::string& value, const std::string& style = {})
	{
		auto* const cell = row->addNew<Wt::WContainerWidget>();
		cell->setHtmlTagName("td");
		auto* const text = cell->addNew<Wt::WText>();
		if(!style.empty())
		{
			text->setStyleClass(style);
		}
		set_plain_text(text, value);
		return text;
	}

	inline void add_header_cell(Wt::WContainerWidget* row, const std::string& label)
	{
		auto* const cell = row->addNew<Wt::WContainerWidget>();
		cell->setHtmlTagName("th");
		// Without scope, a screen reader cannot tell a column header from a row
		// header, and axe flags the table.
		cell->setAttributeValue("scope", "col");
		auto* const text = cell->addNew<Wt::WText>();
		set_plain_text(text, label);
	}

	// A <table> with a <caption> and a header row, returning the <tbody> rows
	// go in.
	//
	// The caption is not decoration: it is what a screen reader announces when
	// the table is reached, and a table without one is announced only as "table
	// with six columns". Every admin list has one for that reason.
	inline Wt::WContainerWidget* add_table(Wt::WContainerWidget*                    parent,
	                                       const std::string&                       caption_text,
	                                       std::initializer_list<const char* const> headers)
	{
		auto* const table = parent->addNew<Wt::WContainerWidget>();
		table->setHtmlTagName("table");
		table->setStyleClass("admin-table");

		auto* const caption = table->addNew<Wt::WContainerWidget>();
		caption->setHtmlTagName("caption");
		auto* const caption_label = caption->addNew<Wt::WText>();
		set_plain_text(caption_label, caption_text);

		auto* const head = table->addNew<Wt::WContainerWidget>();
		head->setHtmlTagName("thead");
		auto* const head_row = head->addNew<Wt::WContainerWidget>();
		head_row->setHtmlTagName("tr");
		for(const auto* const label: headers)
		{
			add_header_cell(head_row, label);
		}

		auto* const rows = table->addNew<Wt::WContainerWidget>();
		rows->setHtmlTagName("tbody");
		return rows;
	}

	// An entity kind as a table cell reads it.
	//
	// Sentence case, and separate from to_string(): that one is the spelling
	// stored in the database and in a snapshot's discriminator, and it must
	// not move because a screen wanted a capital letter. Shared by the history
	// screen and the dashboard, which show the same rows — two copies of this
	// mapping would let one screen call something a "Page" while the other
	// called it a "page", which reads as two different things.
	inline std::string kind_word(entity_kind kind)
	{
		switch(kind)
		{
			case entity_kind::page:
				return "Page";
			case entity_kind::robot:
				return "Robot";
			case entity_kind::sponsor:
				return "Sponsor";
			case entity_kind::event:
				return "Event";
		}
		return "Unknown";
	}

	// A revision summary from the list of fields a save moved.
	//
	// Never empty, and that is the rule rather than an accident: a save that
	// changed nothing is worth seeing, because "someone pressed Save and
	// nothing moved" is itself the answer to "why does this still look wrong".
	// An empty history cell reads as a bug instead.
	inline std::string describe_changes(const std::vector<std::string>& changed)
	{
		if(changed.empty())
		{
			return "Saved with no changes";
		}

		std::string out = "Changed ";
		for(std::size_t i = 0; i < changed.size(); ++i)
		{
			if(i > 0)
			{
				out += i + 1 == changed.size() ? " and " : ", ";
			}
			out += changed[i];
		}
		return out;
	}

	// A paragraph of plain prose. Spelled out because setInline(false) alone
	// renders a <div>, not a <p>: the tag has to be named as well, and a
	// paragraph of prose emitted as a bare <div> is not what a screen reader's
	// "next paragraph" command moves to.
	inline Wt::WText* add_paragraph(Wt::WContainerWidget* parent, const std::string& value, const std::string& style = {})
	{
		auto* const text = parent->addNew<Wt::WText>();
		text->setHtmlTagName("p");
		text->setInline(false);
		if(!style.empty())
		{
			text->setStyleClass(style);
		}
		set_plain_text(text, value);
		return text;
	}

	// A heading at an explicit level. The shell owns the page's single <h1>, so
	// a screen's own headings start at <h2> and must never skip a level on the
	// way down — a screen reader's heading list is the document outline, and a
	// gap in it reads as a missing section.
	inline Wt::WText* add_heading(Wt::WContainerWidget* parent,
	                              const std::string&    tag,
	                              const std::string&    value,
	                              const std::string&    style = {})
	{
		auto* const text = parent->addNew<Wt::WText>();
		text->setHtmlTagName(tag);
		text->setInline(false);
		if(!style.empty())
		{
			text->setStyleClass(style);
		}
		set_plain_text(text, value);
		return text;
	}
} // namespace admin
