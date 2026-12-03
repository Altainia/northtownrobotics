#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>
#include <Wt/WStringStream.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "widgets/modal_dialog.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	Wt::WPushButton* find_button(Wt::WWidget& root, const std::string& id)
	{
		if(root.id() == id)
		{
			return dynamic_cast<Wt::WPushButton*>(&root);
		}
		for(auto* const child: root.children())
		{
			if(auto* const found = child == nullptr ? nullptr : find_button(*child, id); found != nullptr)
			{
				return found;
			}
		}
		return nullptr;
	}
} // namespace

TEST_CASE("a modal_dialog renders a dialog element labelled by its heading", "[modal_dialog]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	ui::modal_dialog dialog{"review", "Review a file"};
	const auto       html = render(dialog);

	CHECK(html.starts_with("<dialog"));
	CHECK(html.find("id=\"review\"") != std::string::npos);
	CHECK(html.find("aria-labelledby=\"review-title\"") != std::string::npos);
	CHECK(html.find("<h2 id=\"review-title\"") != std::string::npos);
	CHECK(html.find("Review a file") != std::string::npos);
	// The visible Close control: an icon button named by hidden text, no title.
	CHECK(html.find("id=\"review-close\"") != std::string::npos);
	CHECK(html.find(">Close</span>") != std::string::npos);
	CHECK(html.find("title=") == std::string::npos);
	// Closed until opened: a dialog rendered with `open` would be non-modal.
	CHECK(html.find(" open") == std::string::npos);

	dialog.set_title("Review <an> image");
	CHECK(render(dialog).find("Review &lt;an&gt; image") != std::string::npos);
}

TEST_CASE("the close question is its own dialog element", "[modal_dialog]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	ui::modal_dialog dialog{"review", "Review"};
	const auto       html = render(dialog);

	const auto question_dialog = html.find("id=\"review-confirm\"");
	REQUIRE(question_dialog != std::string::npos);
	const auto tag_start = html.rfind('<', question_dialog);
	const auto open_tag  = html.substr(tag_start, html.find('>', question_dialog) - tag_start);
	// A <dialog> of its own, opened over the popup with showModal() by
	// dialog.js: built here, on the full render, because Wt cannot create one
	// in an Ajax update.
	CHECK(open_tag.starts_with("<dialog"));
	CHECK(open_tag.find("aria-labelledby=\"review-confirm-q\"") != std::string::npos);
	CHECK(open_tag.find(" open") == std::string::npos);
	CHECK(open_tag.find("data-dialog-question") != std::string::npos);

	// Inside the popup, after its content, so the popup's own body is the
	// first one found and the question nests in the popup's DOM.
	CHECK(html.find("modal-dialog-body") < question_dialog);

	const auto question = html.find("id=\"review-confirm-q\"");
	REQUIRE(question != std::string::npos);
	CHECK(html.substr(html.rfind('<', question), 3) == "<h2");
	const auto text_at = html.find('>', question) + 1;
	CHECK(html.substr(text_at, html.find('<', text_at) - text_at) == "Discard what you've entered?");

	auto* const keep    = find_button(dialog, "review-keep");
	auto* const discard = find_button(dialog, "review-discard");
	REQUIRE(keep != nullptr);
	REQUIRE(discard != nullptr);
	CHECK(keep->text().toUTF8() == "Keep editing");
	CHECK(discard->text().toUTF8() == "Discard");
	// Keep editing first, and the one showModal() focuses.
	CHECK(html.find("id=\"review-keep\"") < html.find("id=\"review-discard\""));
	CHECK(keep->attributeValue("autofocus") == "autofocus");
	CHECK(keep->attributeValue("data-dialog-action") == "keep");
	CHECK(discard->attributeValue("data-dialog-action") == "discard");
}

TEST_CASE("mark_clean sends the clean call", "[modal_dialog]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	ui::modal_dialog dialog{"review", "Review"};
	dialog.open();
	dialog.mark_clean();

	// The script a widget queues before it is rendered goes out with it.
	std::stringstream html;
	Wt::WStringStream js;
	dialog.htmlText(html, js);
	CHECK(js.str().find("ntrDialog.clean('review')") != std::string::npos);
}

TEST_CASE("closed() fires when the dialog-closed signal arrives", "[modal_dialog]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	ui::modal_dialog dialog{"review", "Review"};
	int              fired = 0;
	dialog.closed().connect([&fired] { ++fired; });

	SECTION("an Escape the browser reports closes it, once")
	{
		dialog.open();
		REQUIRE(dialog.is_open());
		dialog.browser_closed().emit(dialog.open_serial());
		CHECK(fired == 1);
		CHECK_FALSE(dialog.is_open());
		// A second report of the same close is not a second close.
		dialog.browser_closed().emit(dialog.open_serial());
		CHECK(fired == 1);
	}

	SECTION("a server close fires at once, and the browser's report of it is ignored")
	{
		dialog.open();
		dialog.close();
		CHECK(fired == 1);
		dialog.browser_closed().emit(dialog.open_serial());
		CHECK(fired == 1);
	}

	SECTION("the Close button closes through the browser, not the server")
	{
		// Close is a close REQUEST, which the browser may answer with the
		// discard confirmation instead; so its click has no server handler
		// at all, and the close arrives, as Escape's does, as the browser's
		// report.
		dialog.open();
		auto* const button = find_button(dialog, "review-close");
		REQUIRE(button != nullptr);
		button->clicked().emit(Wt::WMouseEvent{});
		CHECK(dialog.is_open());
		CHECK(fired == 0);
		dialog.browser_closed().emit(dialog.open_serial());
		CHECK_FALSE(dialog.is_open());
		CHECK(fired == 1);
	}

	SECTION("nothing fires for a dialog that was never opened")
	{
		dialog.close();
		dialog.browser_closed().emit(dialog.open_serial());
		CHECK(fired == 0);
	}

	SECTION("each open closes once")
	{
		dialog.open();
		dialog.browser_closed().emit(dialog.open_serial());
		dialog.open();
		dialog.close();
		CHECK(fired == 2);
	}

	SECTION("on_next_close runs once, after closed(), and is then dropped")
	{
		int once = 0;
		dialog.open();
		dialog.on_next_close([&] { once += 1 + fired * 10; });
		dialog.browser_closed().emit(dialog.open_serial());
		CHECK(once == 11);
		dialog.open();
		dialog.close();
		CHECK(once == 11);
	}

	SECTION("a late report of an earlier open's close does not close the next open")
	{
		dialog.open();
		const auto first = dialog.open_serial();
		dialog.close();
		dialog.open();
		REQUIRE(dialog.open_serial() != first);
		dialog.browser_closed().emit(first);
		CHECK(dialog.is_open());
		CHECK(fired == 1);
		dialog.browser_closed().emit(dialog.open_serial());
		CHECK_FALSE(dialog.is_open());
		CHECK(fired == 2);
	}
}

TEST_CASE("set_wide adds and removes modal-dialog-wide", "[modal_dialog]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	ui::modal_dialog dialog{"quick", "Task"};
	CHECK(render(dialog).find("modal-dialog-wide") == std::string::npos);

	dialog.set_wide(true);
	CHECK(render(dialog).find("modal-dialog-wide") != std::string::npos);

	dialog.open();
	dialog.set_wide(false);
	CHECK(render(dialog).find("modal-dialog-wide") == std::string::npos);

	dialog.set_wide(true);
	CHECK(render(dialog).find("modal-dialog-wide") != std::string::npos);
	CHECK(render(dialog).find("class=\"modal-dialog ") != std::string::npos);
}
