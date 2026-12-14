// ui::toast and ui::toast_area (widgets/toast.hpp): a confirmation said in the
// page's one toast area, its live region carrying the words (the same words
// twice still a change), and, without JavaScript, the toast's X clearing it.
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>
#include <vector>

#include "widgets/toast.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	bool has(const std::string& haystack, const std::string& needle)
	{
		return haystack.find(needle) != std::string::npos;
	}

	// What a person reads: trailing no-break spaces (the repeat mark) removed.
	std::string read(const Wt::WText* text)
	{
		auto       value = text->text().toUTF8();
		const auto nbsp  = std::string{" "};
		while(value.ends_with(nbsp))
		{
			value.erase(value.size() - nbsp.size());
		}
		return value;
	}

	std::string read_said(const ui::toast_area& area)
	{
		auto       value = area.said();
		const auto nbsp  = std::string{"\u00a0"};
		while(value.ends_with(nbsp))
		{
			value.erase(value.size() - nbsp.size());
		}
		return value;
	}

	void collect(Wt::WWidget* widget, const std::string& style, std::vector<Wt::WWidget*>& out)
	{
		if(widget->hasStyleClass(style))
		{
			out.push_back(widget);
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				collect(container->widget(i), style, out);
			}
		}
	}

	std::vector<Wt::WWidget*> with_class(Wt::WWidget* root, const std::string& style)
	{
		std::vector<Wt::WWidget*> out;
		collect(root, style, out);
		return out;
	}

	Wt::WPushButton* first_button(Wt::WWidget* widget)
	{
		if(auto* const button = dynamic_cast<Wt::WPushButton*>(widget))
		{
			return button;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = first_button(container->widget(i)))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	struct fixture
	{
		Wt::Test::WTestEnvironment        env;
		std::unique_ptr<Wt::WApplication> app;
		ui::toast_area*                   area{nullptr};

		explicit fixture(bool ajax)
		{
			env.setAjax(ajax);
			app  = std::make_unique<Wt::WApplication>(env);
			area = app->root()->addNew<ui::toast_area>();
		}
	};
} // namespace

TEST_CASE("a toast says its words in the area's live region and draws a toast", "[toast]")
{
	fixture f{true};
	ui::toast("Saved.");

	REQUIRE(f.area->id() == "toasts");
	REQUIRE(f.area->live() != nullptr);
	CHECK(f.area->live()->attributeValue("role") == "status");
	CHECK(read_said(*f.area) == "Saved.");

	const auto toasts = with_class(f.area, "toast");
	REQUIRE(toasts.size() == 1);
	const auto texts = with_class(toasts.front(), "toast-text");
	REQUIRE(texts.size() == 1);
	CHECK(read(dynamic_cast<Wt::WText*>(texts.front())) == "Saved.");
	// The copy for sight is hidden from a screen reader, which heard the live region.
	CHECK(texts.front()->attributeValue("aria-hidden") == "true");

	const auto dismiss = with_class(toasts.front(), "toast-dismiss");
	REQUIRE(dismiss.size() == 1);
	auto* const button = first_button(dismiss.front());
	REQUIRE(button != nullptr);
	const auto html = render(*f.area);
	CHECK(has(html, "Dismiss notification"));
	CHECK(has(html, ">Dismiss<"));
	CHECK(button->attributeValue("data-toast-action") == "dismiss");
}

TEST_CASE("the same words twice are still a change to the live region", "[toast]")
{
	fixture f{true};
	ui::toast("Saved.");
	const auto first = f.area->said();
	ui::toast("Saved.");
	const auto second = f.area->said();
	ui::toast("Saved.");
	const auto third = f.area->said();

	CHECK(first != second);
	CHECK(second != third);
	CHECK(read_said(*f.area) == "Saved.");
	// One toast for the one message: the same words again restart it.
	CHECK(with_class(f.area, "toast").size() == 1);
}

TEST_CASE("at most three toasts, the oldest leaving first", "[toast]")
{
	fixture f{true};
	ui::toast("One.");
	ui::toast("Two.");
	ui::toast("Three.");
	ui::toast("Four.");

	const auto toasts = with_class(f.area, "toast");
	REQUIRE(toasts.size() == 3);
	std::vector<std::string> words;
	for(auto* const t: toasts)
	{
		words.push_back(read(dynamic_cast<Wt::WText*>(with_class(t, "toast-text").front())));
	}
	CHECK(words == std::vector<std::string>{"Two.", "Three.", "Four."});
}

TEST_CASE("without JavaScript, the X clears its toast", "[toast]")
{
	fixture f{false};
	ui::toast("Saved.");
	ui::toast("Added Sam.");
	REQUIRE(with_class(f.area, "toast").size() == 2);

	auto* const first  = with_class(f.area, "toast").front();
	auto* const button = first_button(with_class(first, "toast-dismiss").front());
	REQUIRE(button != nullptr);
	button->clicked().emit(Wt::WMouseEvent{});

	const auto left = with_class(f.area, "toast");
	REQUIRE(left.size() == 1);
	CHECK(read(dynamic_cast<Wt::WText*>(with_class(left.front(), "toast-text").front())) == "Added Sam.");
}

TEST_CASE("clear removes every toast", "[toast]")
{
	fixture f{true};
	ui::toast("One.");
	ui::toast("Two.");
	f.area->clear();
	CHECK(with_class(f.area, "toast").empty());
}

TEST_CASE("a toast with no area is no toast and no failure", "[toast]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	ui::toast("Saved.");
	CHECK(app.findWidget("toasts") == nullptr);
}

TEST_CASE("a navigation takes the toasts raised before it, not one raised on arrival", "[toast]")
{
	fixture f{false};
	f.app->setInternalPath("/one", true);
	ui::toast("Saved.");
	REQUIRE(with_class(f.area, "toast").size() == 1);

	f.app->setInternalPath("/two", true);
	CHECK(with_class(f.area, "toast").empty());

	// A notice carried to the page it lands on is raised there, after the change.
	ui::toast("Added Sam.");
	f.app->setInternalPath("/two", true);
	CHECK(with_class(f.area, "toast").size() == 1);
}

TEST_CASE("a toast's X is described by the toast's words", "[toast]")
{
	fixture f{true};
	f.area->show_message("Saved.");
	const auto toasts = with_class(f.area, "toast");
	REQUIRE(toasts.size() == 1);
	auto* const button = first_button(toasts.front());
	REQUIRE(button != nullptr);
	const auto texts = with_class(toasts.front(), "toast-text");
	REQUIRE(texts.size() == 1);
	CHECK(button->attributeValue("aria-describedby").toUTF8() == texts.front()->id());
	CHECK(has(render(*toasts.front()), "id=\"" + texts.front()->id() + "\""));
}

TEST_CASE("a toast's X posts past the page's required fields", "[toast]")
{
	// Without JavaScript the whole page is one form: an X that is a plain
	// submit is blocked by any empty required field on the page (the contact
	// form after it sent), and the toast could never be dismissed.
	fixture f{false};
	f.area->show_message("Thank you.");
	const auto toasts = with_class(f.area, "toast");
	REQUIRE(toasts.size() == 1);
	auto* const button = first_button(toasts.front());
	REQUIRE(button != nullptr);
	CHECK(button->attributeValue("formnovalidate") == "formnovalidate");
}

TEST_CASE("with JavaScript, Wt's update never writes the live region: toast.js says the words", "[toast]")
{
	// Wt's update runs while the area may be at its home behind an open modal
	// popup (bring_home), a page the popup has made inert; words written there
	// are not heard, and the region would re-enter the popup holding them.
	fixture f{true};
	f.area->show_message("Saved.");
	CHECK(f.area->said() == "Saved.");
	CHECK(f.area->live()->text().empty());
	f.area->withdraw("Saved.");
	CHECK(f.area->said().empty());
	CHECK(f.area->live()->text().empty());
}

TEST_CASE("without JavaScript, the live region is drawn holding the words", "[toast]")
{
	fixture f{false};
	f.area->show_message("Saved.");
	CHECK(read(f.area->live()) == "Saved.");
	CHECK(has(render(*f.area), "Saved."));
	f.area->clear();
	CHECK(f.area->live()->text().empty());
}
