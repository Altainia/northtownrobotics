#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WStringStream.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

#include "widgets/confirm_popup.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/status_region.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	std::string script_of(Wt::WWidget& widget)
	{
		std::stringstream html;
		Wt::WStringStream js;
		widget.htmlText(html, js);
		return js.str();
	}

	template<typename W>
	W* find(Wt::WWidget& root, const std::string& id)
	{
		if(root.id() == id)
		{
			return dynamic_cast<W*>(&root);
		}
		for(auto* const child: root.children())
		{
			if(auto* const found = child == nullptr ? nullptr : find<W>(*child, id); found != nullptr)
			{
				return found;
			}
		}
		return nullptr;
	}

	ui::modal_dialog* dialog_in(Wt::WWidget& root)
	{
		if(auto* const dialog = dynamic_cast<ui::modal_dialog*>(&root); dialog != nullptr)
		{
			return dialog;
		}
		for(auto* const child: root.children())
		{
			if(auto* const found = child == nullptr ? nullptr : dialog_in(*child); found != nullptr)
			{
				return found;
			}
		}
		return nullptr;
	}

	struct record
	{
		int                        confirmed{0};
		int                        cancelled{0};
		std::optional<std::string> typed;
	};

	ui::confirmation delete_bob(record& r)
	{
		return ui::confirmation{
		  .question     = "Delete Bob?",
		  .explanation  = "This cannot be undone.",
		  .safe_label   = "Cancel",
		  .action_label = "Delete account",
		  .id           = "delete-bob",
		  .on_confirm =
		    [&r](const std::string& typed) {
			    ++r.confirmed;
			    r.typed = typed;
		    },
		  .on_cancel = [&r] { ++r.cancelled; },
		};
	}

	struct fixture
	{
		Wt::Test::WTestEnvironment environment;
		Wt::WApplication           app{environment};
		Wt::WContainerWidget       root;
		ui::confirm_popup*         popup{root.addNew<ui::confirm_popup>("confirm")};
		Wt::WPushButton*           opener{root.addNew<Wt::WPushButton>("Delete…")};

		fixture() { opener->setId("opener"); }
	};

	struct plain_environment: Wt::Test::WTestEnvironment
	{
		plain_environment() { setAjax(false); }
	};

	// A page without JavaScript.
	struct plain_fixture
	{
		plain_environment    environment;
		Wt::WApplication     app{environment};
		Wt::WContainerWidget root;
	};
} // namespace

TEST_CASE("ask fills the question, explanation and both buttons, safe first", "[confirm_popup]")
{
	fixture f;
	record  r;
	CHECK_FALSE(f.popup->is_open());

	f.popup->ask(delete_bob(r), *f.opener);
	CHECK(f.popup->is_open());

	auto* const dialog = dialog_in(*f.popup);
	REQUIRE(dialog != nullptr);
	CHECK(dialog->id() == "confirm");
	CHECK(dialog->is_open());
	// The question is the popup's heading.
	CHECK(dialog->title() == "Delete Bob?");

	// Read before the markup: rendering hands the queued script out once.
	const auto script = script_of(*f.popup);
	const auto html   = render(*f.popup);
	CHECK(html.find("This cannot be undone.") != std::string::npos);

	auto* const safe   = find<Wt::WPushButton>(*f.popup, "delete-bob-safe");
	auto* const action = find<Wt::WPushButton>(*f.popup, "delete-bob-action");
	REQUIRE(safe != nullptr);
	REQUIRE(action != nullptr);
	CHECK(safe->text().toUTF8() == "Cancel");
	CHECK(action->text().toUTF8() == "Delete account");
	CHECK(action->hasStyleClass("button-destructive"));

	// Safe first, in the markup and so in the tab order.
	const auto safe_at   = html.find("id=\"delete-bob-safe\"");
	const auto action_at = html.find("id=\"delete-bob-action\"");
	REQUIRE(safe_at != std::string::npos);
	REQUIRE(action_at != std::string::npos);
	CHECK(safe_at < action_at);

	// No field when nothing must be typed.
	CHECK(find<Wt::WLineEdit>(*f.popup, "delete-bob-typed") == nullptr);

	// The safe button takes the focus on open, so Enter or a second click
	// never confirms.
	INFO(script);
	CHECK(script.find("ntrDialog.focus('delete-bob-safe')") != std::string::npos);
	const auto safe_tag = html.substr(html.rfind('<', safe_at), html.find('>', safe_at) - html.rfind('<', safe_at));
	CHECK(safe_tag.find("autofocus") != std::string::npos);
}

TEST_CASE("ask refills the same dialog for a second confirmation", "[confirm_popup]")
{
	fixture f;
	record  r;
	f.popup->ask(delete_bob(r), *f.opener);
	f.popup->close();

	auto second         = delete_bob(r);
	second.question     = "Remove the photo?";
	second.id           = "remove-photo";
	second.action_label = "Remove";
	f.popup->ask(std::move(second), *f.opener);

	CHECK(dialog_in(*f.popup)->title() == "Remove the photo?");
	CHECK(find<Wt::WPushButton>(*f.popup, "delete-bob-safe") == nullptr);
	CHECK(find<Wt::WPushButton>(*f.popup, "remove-photo-action") != nullptr);
}

TEST_CASE("the safe button closes without calling on_confirm and calls on_cancel", "[confirm_popup]")
{
	fixture f;
	record  r;
	f.popup->ask(delete_bob(r), *f.opener);

	auto* const safe = find<Wt::WPushButton>(*f.popup, "delete-bob-safe");
	REQUIRE(safe != nullptr);
	safe->clicked().emit(Wt::WMouseEvent{});

	CHECK_FALSE(f.popup->is_open());
	CHECK(r.confirmed == 0);
	CHECK(r.cancelled == 1);
}

TEST_CASE("Escape or Close (the browser's close) calls on_cancel once", "[confirm_popup]")
{
	fixture f;
	record  r;
	f.popup->ask(delete_bob(r), *f.opener);

	auto* const dialog = dialog_in(*f.popup);
	dialog->browser_closed().emit(dialog->open_serial());
	CHECK_FALSE(f.popup->is_open());
	CHECK(r.cancelled == 1);
	CHECK(r.confirmed == 0);
}

TEST_CASE("the action calls on_confirm and closes", "[confirm_popup]")
{
	fixture f;
	record  r;
	f.popup->ask(delete_bob(r), *f.opener);

	auto* const action = find<Wt::WPushButton>(*f.popup, "delete-bob-action");
	REQUIRE(action != nullptr);
	action->clicked().emit(Wt::WMouseEvent{});

	CHECK(r.confirmed == 1);
	CHECK(r.cancelled == 0);
	CHECK_FALSE(f.popup->is_open());
}

TEST_CASE("on_confirm may ask the next question, which stays open", "[confirm_popup]")
{
	fixture f;
	record  r;
	auto    first    = delete_bob(r);
	first.on_confirm = [&f, &r](const std::string&) {
		auto next     = delete_bob(r);
		next.question = "Are you really sure?";
		next.id       = "really";
		f.popup->ask(std::move(next), *f.opener);
	};
	f.popup->ask(std::move(first), *f.opener);

	find<Wt::WPushButton>(*f.popup, "delete-bob-action")->clicked().emit(Wt::WMouseEvent{});

	CHECK(f.popup->is_open());
	CHECK(dialog_in(*f.popup)->title() == "Are you really sure?");
	CHECK(r.cancelled == 0);
}

TEST_CASE("with must_type the action refuses a mismatch on the server", "[confirm_popup]")
{
	fixture f;
	record  r;
	auto    c   = delete_bob(r);
	c.must_type = "alice";
	f.popup->ask(std::move(c), *f.opener);

	auto* const typed  = find<Wt::WLineEdit>(*f.popup, "delete-bob-typed");
	auto* const action = find<Wt::WPushButton>(*f.popup, "delete-bob-action");
	REQUIRE(typed != nullptr);
	REQUIRE(action != nullptr);

	const auto html = render(*f.popup);
	CHECK(html.find("data-confirm-must=\"alice\"") != std::string::npos);
	// Disabled in the browser until confirm.js sees the text typed; never
	// disabled on the server, which would then ignore the click.
	const auto action_at = html.find("id=\"delete-bob-action\"");
	const auto action_tag =
	  html.substr(html.rfind('<', action_at), html.find('>', action_at) - html.rfind('<', action_at));
	CHECK(action_tag.find("data-confirm-action") != std::string::npos);
	CHECK(action_tag.find("disabled") != std::string::npos);
	CHECK(action->isEnabled());
	CHECK(html.find("Type alice to confirm.") != std::string::npos);

	typed->setText("Alice");
	action->clicked().emit(Wt::WMouseEvent{});

	CHECK(r.confirmed == 0);
	CHECK(f.popup->is_open());
	auto* const error = find<Wt::WText>(*f.popup, "delete-bob-typed-error");
	REQUIRE(error != nullptr);
	// The field's label already asks "Type alice to confirm.", and the error
	// describes the field: the refusal says what is wrong, not the label
	// again, so the sentence is read once.
	CHECK(error->text().toUTF8() == "What you typed does not match.");
	CHECK(typed->attributeValue("aria-invalid") == "true");
	{
		const auto refused = render(*f.popup);
		const auto first   = refused.find("Type alice to confirm.");
		REQUIRE(first != std::string::npos);
		CHECK(refused.find("Type alice to confirm.", first + 1) == std::string::npos);
	}

	typed->setText(" alice ");
	action->clicked().emit(Wt::WMouseEvent{});
	CHECK(r.confirmed == 1);
	CHECK(r.typed == " alice ");
	CHECK_FALSE(f.popup->is_open());
}

TEST_CASE("must_type text is plain text, never markup", "[confirm_popup]")
{
	fixture f;
	record  r;
	auto    c   = delete_bob(r);
	c.question  = "Delete <b>x</b>?";
	c.must_type = "<b>x</b>";
	f.popup->ask(std::move(c), *f.opener);

	const auto html = render(*f.popup);
	CHECK(html.find("<b>") == std::string::npos);
}

TEST_CASE("typed_matches trims surrounding spaces only", "[confirm_popup]")
{
	CHECK(ui::typed_matches("alice", "alice"));
	CHECK(ui::typed_matches(" alice ", "alice"));
	CHECK(ui::typed_matches("\talice\n", "alice"));
	CHECK_FALSE(ui::typed_matches("Alice", "alice"));
	CHECK_FALSE(ui::typed_matches("al ice", "alice"));
	CHECK_FALSE(ui::typed_matches("", "alice"));
}

TEST_CASE("add_inline_confirmation renders the same ids", "[confirm_popup]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	record                     r;
	auto                       c = delete_bob(r);
	c.must_type                  = "bob";

	auto* const inline_form = ui::add_inline_confirmation(&root, std::move(c));
	REQUIRE(inline_form != nullptr);
	const auto html = render(root);

	CHECK(html.find("Delete Bob?") != std::string::npos);
	CHECK(html.find("This cannot be undone.") != std::string::npos);
	const auto typed_at  = html.find("id=\"delete-bob-typed\"");
	const auto safe_at   = html.find("id=\"delete-bob-safe\"");
	const auto action_at = html.find("id=\"delete-bob-action\"");
	REQUIRE(typed_at != std::string::npos);
	REQUIRE(safe_at != std::string::npos);
	REQUIRE(action_at != std::string::npos);
	CHECK(safe_at < action_at);
	// Without JavaScript nothing could enable it again: never disabled here.
	const auto action_tag =
	  html.substr(html.rfind('<', action_at), html.find('>', action_at) - html.rfind('<', action_at));
	CHECK(action_tag.find("disabled") == std::string::npos);

	auto* const typed  = find<Wt::WLineEdit>(root, "delete-bob-typed");
	auto* const action = find<Wt::WPushButton>(root, "delete-bob-action");
	auto* const safe   = find<Wt::WPushButton>(root, "delete-bob-safe");

	typed->setText("Bob");
	action->clicked().emit(Wt::WMouseEvent{});
	CHECK(r.confirmed == 0);
	CHECK(find<Wt::WText>(root, "delete-bob-typed-error")->text().toUTF8() == "What you typed does not match.");
	CHECK(typed->attributeValue("aria-invalid") == "true");

	typed->setText("bob");
	action->clicked().emit(Wt::WMouseEvent{});
	CHECK(r.confirmed == 1);
	CHECK(r.typed == "bob");
	// Cleared as "false", never an empty value, which is no ARIA token.
	CHECK(typed->attributeValue("aria-invalid") == "false");
	CHECK(find<Wt::WText>(root, "delete-bob-typed-error")->text().toUTF8().empty());

	safe->clicked().emit(Wt::WMouseEvent{});
	CHECK(r.cancelled == 1);
}

TEST_CASE("a server close is not a cancel", "[confirm_popup]")
{
	fixture f;
	record  r;
	f.popup->ask(delete_bob(r), *f.opener);
	f.popup->close();

	CHECK_FALSE(f.popup->is_open());
	CHECK(r.cancelled == 0);
	CHECK(r.confirmed == 0);
}

TEST_CASE("details are drawn below the explanation and above the buttons, in both forms", "[confirm_popup]")
{
	fixture f;
	record  r;
	auto    with_list = [&r] {
    auto c    = delete_bob(r);
    c.details = [](Wt::WContainerWidget* parent) {
      auto* const list = parent->addNew<Wt::WContainerWidget>();
      list->setHtmlTagName("ul");
      list->setId("bob-uses");
    };
    return c;
	};

	f.popup->ask(with_list(), *f.opener);
	const auto popup          = render(*f.popup);
	const auto explanation_at = popup.find("This cannot be undone.");
	const auto list_at        = popup.find("id=\"bob-uses\"");
	const auto safe_at        = popup.find("id=\"delete-bob-safe\"");
	REQUIRE(explanation_at != std::string::npos);
	REQUIRE(list_at != std::string::npos);
	REQUIRE(safe_at != std::string::npos);
	CHECK(explanation_at < list_at);
	CHECK(list_at < safe_at);
	f.popup->close();

	auto* const host = f.root.addNew<Wt::WContainerWidget>();
	ui::add_inline_confirmation(host, with_list());
	const auto inline_html = render(*host);
	const auto inline_list = inline_html.find("id=\"bob-uses\"");
	REQUIRE(inline_list != std::string::npos);
	CHECK(inline_html.find("This cannot be undone.") < inline_list);
	CHECK(inline_list < inline_html.find("id=\"delete-bob-safe\""));
}

TEST_CASE("the popup is described by its explanation, and by nothing once a question has none", "[confirm_popup]")
{
	fixture f;
	record  r;
	f.popup->ask(delete_bob(r), *f.opener);
	auto* const dialog = dialog_in(*f.popup);
	// A screen reader hears "This cannot be undone." with the question.
	CHECK(dialog->attributeValue("aria-describedby").toUTF8() == "delete-bob-explanation");
	auto* const explanation = find<Wt::WText>(*f.popup, "delete-bob-explanation");
	REQUIRE(explanation != nullptr);
	CHECK(explanation->text().toUTF8() == "This cannot be undone.");
	f.popup->close();

	auto bare        = delete_bob(r);
	bare.explanation = {};
	f.popup->ask(std::move(bare), *f.opener);
	CHECK(dialog->attributeValue("aria-describedby").toUTF8().empty());

	// In place, the group is described the same way.
	auto* const host = f.root.addNew<Wt::WContainerWidget>();
	auto* const box  = ui::add_inline_confirmation(host, delete_bob(r));
	CHECK(box->attributeValue("aria-describedby").toUTF8() == "delete-bob-explanation");
}

TEST_CASE("a closed popup keeps none of the last question's words, however it closed", "[confirm_popup]")
{
	const auto words_gone = [](fixture& f) {
		const auto html = render(*f.popup);
		CHECK(html.find("Delete Bob?") == std::string::npos);
		CHECK(html.find("This cannot be undone.") == std::string::npos);
		CHECK(find<Wt::WPushButton>(*f.popup, "delete-bob-action") == nullptr);
		CHECK(dialog_in(*f.popup)->title().empty());
	};

	SECTION("the action")
	{
		fixture f;
		record  r;
		f.popup->ask(delete_bob(r), *f.opener);
		find<Wt::WPushButton>(*f.popup, "delete-bob-action")->clicked().emit(Wt::WMouseEvent{});
		CHECK(r.confirmed == 1);
		words_gone(f);
	}
	SECTION("the safe button")
	{
		fixture f;
		record  r;
		f.popup->ask(delete_bob(r), *f.opener);
		find<Wt::WPushButton>(*f.popup, "delete-bob-safe")->clicked().emit(Wt::WMouseEvent{});
		CHECK(r.cancelled == 1);
		words_gone(f);
	}
	SECTION("the browser's close")
	{
		fixture f;
		record  r;
		f.popup->ask(delete_bob(r), *f.opener);
		auto* const dialog = dialog_in(*f.popup);
		dialog->browser_closed().emit(dialog->open_serial());
		CHECK(r.cancelled == 1);
		words_gone(f);
	}
	SECTION("a server close")
	{
		fixture f;
		record  r;
		f.popup->ask(delete_bob(r), *f.opener);
		f.popup->close();
		words_gone(f);
	}
}

TEST_CASE("focus_after sends the close to a showing summary, else the fallback", "[confirm_popup]")
{
	fixture       f;
	record        r;
	auto* const   screen = f.root.addNew<Wt::WContainerWidget>();
	status_region status;
	status.attach(screen, "screen-summary");
	auto* const heading = screen->addNew<Wt::WText>("Terminals");
	heading->setId("screen-heading");

	SECTION("a refusal showing: its summary")
	{
		f.popup->ask(delete_bob(r), *f.opener);
		status.report("That could not be done.");
		f.popup->focus_after(status, heading);
		f.popup->close();
		const auto script = script_of(*f.popup);
		INFO(script);
		CHECK(script.find("'screen-summary'") != std::string::npos);
		CHECK(script.find("'screen-heading'") == std::string::npos);
	}
	SECTION("nothing to report: the fallback")
	{
		f.popup->ask(delete_bob(r), *f.opener);
		status.announce("Done.");
		f.popup->focus_after(status, heading);
		f.popup->close();
		const auto script = script_of(*f.popup);
		INFO(script);
		CHECK(script.find("'screen-heading'") != std::string::npos);
		CHECK(script.find("'screen-summary'") == std::string::npos);
	}
}

TEST_CASE("an in-place question focuses its safe button when asked to, and nothing otherwise", "[confirm_popup]")
{
	fixture     f;
	record      r;
	auto* const host = f.root.addNew<Wt::WContainerWidget>();
	ui::add_inline_confirmation(host, delete_bob(r));
	CHECK_FALSE(find<Wt::WPushButton>(*host, "delete-bob-safe")->hasFocus());
	host->clear();
	ui::add_inline_confirmation(host, delete_bob(r), ui::inline_focus::safe);
	CHECK(find<Wt::WPushButton>(*host, "delete-bob-safe")->hasFocus());
}

// Without JavaScript the page is plain HTML, where setFocus writes nothing:
// the safe button carries autofocus, which the browser reads on load.
TEST_CASE("an in-place question's safe button is autofocused on a page without scripts", "[confirm_popup]")
{
	plain_fixture f;
	REQUIRE_FALSE(f.environment.ajax());
	record      r;
	auto* const host = f.root.addNew<Wt::WContainerWidget>();
	ui::add_inline_confirmation(host, delete_bob(r));
	CHECK(find<Wt::WPushButton>(*host, "delete-bob-safe")->attributeValue("autofocus").empty());
	host->clear();
	ui::add_inline_confirmation(host, delete_bob(r), ui::inline_focus::safe);
	CHECK(find<Wt::WPushButton>(*host, "delete-bob-safe")->attributeValue("autofocus") == "autofocus");
	CHECK(find<Wt::WPushButton>(*host, "delete-bob-action")->attributeValue("autofocus").empty());
}

// A question the browser asks alone (site_shell's #leave-dialog, which
// form_dirty.js opens and answers): built by the same code as a
// confirm_popup's question, so the two cannot drift apart, with the answer
// ids its script names. Built closed, once, on the full render.
TEST_CASE("a scripted question has a popup question's structure, under its own answer ids", "[confirm_popup]")
{
	fixture     f;
	record      r;
	auto* const host    = f.root.addNew<Wt::WContainerWidget>();
	const auto  answers = ui::add_scripted_question(host, "leave-dialog",
	                                                ui::scripted_question{
	                                                  .question     = "Discard what you've entered?",
	                                                  .safe_label   = "Keep editing",
	                                                  .safe_id      = "leave-keep",
	                                                  .action_label = "Discard",
	                                                  .action_id    = "leave-discard",
                                                 });
	REQUIRE(answers.safe != nullptr);
	REQUIRE(answers.action != nullptr);
	CHECK(answers.safe->id() == "leave-keep");
	CHECK(answers.action->id() == "leave-discard");

	auto* const dialog = dialog_in(*host);
	REQUIRE(dialog != nullptr);
	CHECK(dialog->id() == "leave-dialog");
	CHECK_FALSE(dialog->is_open());
	CHECK(dialog->title() == "Discard what you've entered?");

	// The popup's question, asked, for comparison.
	f.popup->ask(delete_bob(r), *f.opener);
	auto* const asked = dialog_in(*f.popup);
	REQUIRE(asked != nullptr);

	// Each answer as a confirm_popup draws it: the same kinds, the safe one
	// autofocused, both marked for confirm.js's double-click guard.
	const auto html   = render(*host);
	const auto tag_of = [&html](const std::string& id) {
		const auto at    = html.find("id=\"" + id + "\"");
		const auto start = html.rfind('<', at);
		return html.substr(start, html.find('>', at) - start);
	};
	const auto popup_html = render(*f.popup);
	const auto popup_tag  = [&popup_html](const std::string& id) {
    const auto at    = popup_html.find("id=\"" + id + "\"");
    const auto start = popup_html.rfind('<', at);
    return popup_html.substr(start, popup_html.find('>', at) - start);
	};
	for(const auto& [tag, theirs]: {std::pair{tag_of("leave-keep"), popup_tag("delete-bob-safe")},
	                                std::pair{tag_of("leave-discard"), popup_tag("delete-bob-action")}})
	{
		INFO(tag << "\n" << theirs);
		for(const auto* const marker:
		    {"button-secondary", "button-destructive", "autofocus", "data-confirm-safe", "data-confirm-action"})
		{
			CHECK((tag.find(marker) != std::string::npos) == (theirs.find(marker) != std::string::npos));
		}
	}
	CHECK(html.find("id=\"leave-keep\"") < html.find("id=\"leave-discard\""));

	// The same containers around them: .confirm-dialog > .confirm-body
	// [data-confirm] > .confirm-actions.
	CHECK(dialog->hasStyleClass("confirm-dialog"));
	CHECK(asked->hasStyleClass("confirm-dialog"));
	auto* const body = answers.safe->parent()->parent();
	REQUIRE(body != nullptr);
	CHECK(answers.safe->parent()->hasStyleClass("confirm-actions"));
	CHECK(body->hasStyleClass("confirm-body"));
	CHECK(html.find("data-confirm=\"\"") != std::string::npos);
}
