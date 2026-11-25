#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>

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

	SECTION("the visible Close button closes it")
	{
		dialog.open();
		auto* const button = find_button(dialog, "review-close");
		REQUIRE(button != nullptr);
		button->clicked().emit(Wt::WMouseEvent{});
		CHECK(fired == 1);
		CHECK_FALSE(dialog.is_open());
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
