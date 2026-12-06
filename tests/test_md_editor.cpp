#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WLabel.h>
#include <Wt/WPushButton.h>
#include <Wt/WTextArea.h>

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <regex>
#include <sstream>
#include <string>

#include "widgets/form_field.hpp"
#include "widgets/md_editor.hpp"

// ui::md_editor: the toolbar, Write / Preview and the server's preview a
// Markdown field is given. The buttons' presses are md_editor.js's
// (tests/js/test_md_editor.mjs has its transforms); what is here is the
// markup they act on and the preview, which is always the server's.
namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	Wt::WWidget* find_by_id(Wt::WWidget* widget, const std::string& id)
	{
		if(widget->id() == id)
		{
			return widget;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_by_id(container->widget(i), id))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	std::size_t count_of(const std::string& haystack, const std::string& needle)
	{
		std::size_t n = 0;
		for(auto at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + 1))
		{
			++n;
		}
		return n;
	}

	struct fixture
	{
		Wt::Test::WTestEnvironment env;
		std::unique_ptr<Wt::WApplication> app;
		Wt::WContainerWidget       root;
		Wt::WTextArea*             field{nullptr};
		ui::md_editor*             editor{nullptr};

		explicit fixture(bool ajax = true)
		{
			env.setAjax(ajax);
			app       = std::make_unique<Wt::WApplication>(env);
			auto made = add_form_field(&root, "robot-description", "Description", std::make_unique<Wt::WTextArea>(),
			                           false);
			field     = dynamic_cast<Wt::WTextArea*>(made.control);
			editor    = ui::add_md_editor(dynamic_cast<Wt::WContainerWidget*>(field->parent()), field,
			                              "robot-description", "https://northtownrobotics.com");
		}

		std::string preview_html() { return render(*find_by_id(&root, "robot-description-preview")); }
	};
} // namespace

TEST_CASE("a Markdown field has a toolbar of 8 buttons in role=toolbar, and the field inside the editor",
          "[md_editor]")
{
	fixture f;
	REQUIRE(f.editor != nullptr);
	const auto html = render(f.root);

	auto* const toolbar = find_by_id(&f.root, "robot-description-toolbar");
	REQUIRE(toolbar != nullptr);
	const auto bar = render(*toolbar);
	CHECK(bar.find(R"(role="toolbar")") != std::string::npos);
	CHECK(bar.find(R"(aria-controls="robot-description")") != std::string::npos);
	CHECK(count_of(bar, "data-md-action=") == 8);
	for(const auto* name: {"Bold", "Italic", "Link", "Heading", "Bulleted list", "Numbered list", "Quote", "Code"})
	{
		INFO(name);
		CHECK(bar.find(std::string{R"(<span class="visually-hidden">)"} + name + "</span>") != std::string::npos);
	}
	// One Tab stop: the arrow keys reach the rest.
	CHECK(count_of(bar, R"(tabindex="0")") == 1);
	CHECK(count_of(bar, R"(tabindex="-1")") == 7);

	// The field is the editor's own, marked for the script.
	CHECK(f.field->parent() != nullptr);
	CHECK(html.find("data-md-editor") != std::string::npos);
	CHECK(html.find(R"(data-md-field="robot-description")") != std::string::npos);
	// Write and Preview, as tabs.
	CHECK(html.find(R"(id="robot-description-write-tab")") != std::string::npos);
	CHECK(html.find(R"(id="robot-description-preview-tab")") != std::string::npos);
	CHECK(html.find(R"(role="tablist")") != std::string::npos);
	// The label still names the field, which keeps its place after it.
	CHECK(html.find(R"(for="robot-description")") < html.find(R"(id="robot-description")"));
	CHECK(html.find(R"(for="robot-description")") != std::string::npos);
}

TEST_CASE("Preview of **b** renders <strong>b</strong>", "[md_editor]")
{
	fixture f;
	f.editor->preview_requested().emit(std::string{"**b**"});
	CHECK(f.preview_html().find("<strong>b</strong>") != std::string::npos);
}

TEST_CASE("Preview of an empty field says 'Nothing to preview.'", "[md_editor]")
{
	fixture f;
	f.editor->preview_requested().emit(std::string{"  \n "});
	const auto html = f.preview_html();
	CHECK(html.find("Nothing to preview.") != std::string::npos);
	CHECK(html.find("<p>") == std::string::npos);

	// And a second preview replaces the first.
	f.editor->preview_requested().emit(std::string{"_i_"});
	CHECK(f.preview_html().find("Nothing to preview.") == std::string::npos);
	CHECK(f.preview_html().find("<em>i</em>") != std::string::npos);
}

TEST_CASE("Preview of [x](javascript:alert(1)) has no javascript: href", "[md_editor]")
{
	fixture f;
	f.editor->preview_requested().emit(std::string{"[x](javascript:alert(1)) and [y](JaVaScRiPt:alert(2))"});
	const auto html = f.preview_html();
	INFO(html);
	CHECK(html.find("x") != std::string::npos);
	static const std::regex scripted_href{R"re(href="\s*javascript:)re", std::regex::icase};
	CHECK_FALSE(std::regex_search(html, scripted_href));
	CHECK(html.find("alert") == std::string::npos);
}

TEST_CASE("Preview marks a link to another site as opening in a new tab", "[md_editor]")
{
	fixture f;
	f.editor->preview_requested().emit(std::string{"[x](https://example.org) [home](/robots)"});
	const auto html = f.preview_html();
	CHECK(html.find(R"(href="https://example.org")") != std::string::npos);
	CHECK(html.find("external-link") != std::string::npos);
	CHECK(count_of(html, "external-link\"") <= 2);
}

TEST_CASE("without JavaScript a Preview button renders below", "[md_editor]")
{
	fixture f{false};
	auto* const button = dynamic_cast<Wt::WPushButton*>(find_by_id(&f.root, "robot-description-preview-button"));
	REQUIRE(button != nullptr);
	f.field->setText("A **bold** claim");

	const auto before = render(f.root);
	CHECK(before.find("<strong>bold</strong>") == std::string::npos);

	button->clicked().emit(Wt::WMouseEvent{});
	const auto after = render(f.root);
	CHECK(after.find("<strong>bold</strong>") != std::string::npos);
	// Below the field, and below the button.
	CHECK(after.find(R"(id="robot-description")") < after.find("<strong>bold</strong>"));
	CHECK(after.find(R"(id="robot-description-preview-button")") < after.find("<strong>bold</strong>"));
	CHECK(f.preview_html().find("data-md-shown") != std::string::npos);
	// Its name says which field.
	CHECK(render(*button).find("Description") != std::string::npos);
}

TEST_CASE("with JavaScript there is no Preview button, and the preview is asked for through the tab",
          "[md_editor]")
{
	fixture f{true};
	CHECK(find_by_id(&f.root, "robot-description-preview-button") == nullptr);
}

TEST_CASE("an editor given a field outside the parent refuses", "[md_editor]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;
	Wt::WContainerWidget       elsewhere;
	auto* const                field = elsewhere.addNew<Wt::WTextArea>();
	CHECK_THROWS(ui::add_md_editor(&root, field, "x", "https://northtownrobotics.com"));
}
