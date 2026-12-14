#include <Wt/WLabel.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEvent.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "widgets/name_form.hpp"
#include "toast_capture.hpp"

// ui::name_form: the one display-name form My account, Manage and the claim
// page build. Everything here is the form's own behavior; whose name it is and
// what the rules are belong to the host's submit callback (user_db).
namespace
{
	struct fixture
	{
		Wt::Test::WTestEnvironment  env;
		Wt::WApplication            app{env};
		test_support::toast_capture toasts;

		std::vector<std::string> submitted;
		// What submit answers; unset, the typed text as it came.
		std::optional<std::expected<std::string, std::string>> answer;
		bool                                                   signed_in{true};
		// The name as stored, which the form reads at a press: a save stores
		// what submit answered, and a test sets it to rename meanwhile.
		std::string              stored{"Sam"};
		std::vector<std::string> saved;
		std::vector<std::string> refused;
		// The field's error as it read when refused() fired.
		std::string                    error_at_refusal;
		std::unique_ptr<ui::name_form> owned;
		ui::name_form*                 form{nullptr};

		explicit fixture(ui::name_form_cancel cancel = ui::name_form_cancel::close_dialog, bool with_check = true)
		{
			ui::name_form_options options{
			  .id      = "change-name",
			  .current = "Sam",
			  .submit  = [this](std::string typed) -> std::expected<std::string, std::string> {
          submitted.push_back(typed);
          auto result = answer.value_or(std::expected<std::string, std::string>{typed});
          if(result)
          {
            stored = *result;
          }
          return result;
			  },
			  .stored      = [this] { return std::optional<std::string>{stored}; },
			  .cancel      = cancel,
			  .cancel_path = "/members",
			};
			if(with_check)
			{
				options.signed_in = [this] { return signed_in; };
			}
			owned = std::make_unique<ui::name_form>(std::move(options));
			form  = owned.get();
			form->saved().connect([this](const std::string& name) { saved.push_back(name); });
			form->refused().connect([this](const std::string& sentence) {
				refused.push_back(sentence);
				error_at_refusal = error();
			});
		}

		Wt::WLineEdit* field()
		{
			auto* const found = dynamic_cast<Wt::WLineEdit*>(form->findById("change-name-field"));
			REQUIRE(found != nullptr);
			return found;
		}

		void type(const std::string& text) { field()->setText(Wt::WString::fromUTF8(text)); }

		void press(const std::string& id = "change-name-save")
		{
			auto* const button = dynamic_cast<Wt::WPushButton*>(form->findById(id));
			REQUIRE(button != nullptr);
			button->clicked().emit(Wt::WMouseEvent{});
		}

		std::string error() const
		{
			auto* const found = dynamic_cast<Wt::WText*>(form->findById("change-name-field-error"));
			REQUIRE(found != nullptr);
			return found->text().toUTF8();
		}

		std::string summary() { return form->status().summary()->text().toUTF8(); }
		bool        summary_shown() { return !form->status().summary()->isHidden(); }
	};
} // namespace

TEST_CASE("the name form holds the current name under a Display name label, with the hint, Save and Cancel")
{
	fixture f;
	CHECK(f.form->id() == "change-name-form");
	CHECK(f.form->attributeValue("data-dirty-form") == "1");
	CHECK(f.field()->text().toUTF8() == "Sam");

	auto* const hint = dynamic_cast<Wt::WText*>(f.form->findById("change-name-hint"));
	REQUIRE(hint != nullptr);
	CHECK(hint->text().toUTF8() == "Up to 40 characters. No @.");
	CHECK(hint->textFormat() == Wt::TextFormat::Plain);
	// The hint and the field's error are both read with the field.
	CHECK(f.field()->attributeValue("aria-describedby") == "change-name-hint change-name-field-error");

	// Read in order: the label, then the hint, then the field.
	auto* const group = dynamic_cast<Wt::WContainerWidget*>(f.field()->parent());
	REQUIRE(group != nullptr);
	CHECK(hint->parent() == group);
	CHECK(group->indexOf(static_cast<Wt::WWidget*>(f.field()->label())) < group->indexOf(hint));
	CHECK(group->indexOf(hint) < group->indexOf(f.field()));

	auto* const save = dynamic_cast<Wt::WPushButton*>(f.form->findById("change-name-save"));
	REQUIRE(save != nullptr);
	CHECK(save->text().toUTF8() == "Save");
	CHECK(save->hasStyleClass("button-primary"));
	// Save follows the form (dirty_form.hpp): disabled in the browser while
	// nothing is typed.
	CHECK(save->attributeValue("data-dirty-for") == "change-name-form");
	auto* const cancel = dynamic_cast<Wt::WPushButton*>(f.form->findById("change-name-cancel"));
	REQUIRE(cancel != nullptr);
	CHECK(cancel->text().toUTF8() == "Cancel");
	CHECK(f.form->findById("change-name-summary") != nullptr);
}

TEST_CASE("a saved name is the one submit stored: the field shows it and saved() carries it")
{
	fixture f;
	// The host answers what it stored; the form never works it out itself.
	f.answer = std::expected<std::string, std::string>{"Samwise Gamgee"};
	f.type("  samwise   gamgee ");
	f.press();

	REQUIRE(f.submitted.size() == 1);
	CHECK(f.submitted.front() == "  samwise   gamgee ");
	REQUIRE(f.saved.size() == 1);
	CHECK(f.saved.front() == "Samwise Gamgee");
	CHECK(f.field()->text().toUTF8() == "Samwise Gamgee");
	CHECK_FALSE(f.summary_shown());
	CHECK(f.error().empty());
}

TEST_CASE("a refused name keeps the typing and says why, on the field and in the summary")
{
	fixture f;
	f.answer = std::unexpected{std::string{"A name cannot contain @."}};
	f.type("sam@example.org");
	f.press();

	CHECK(f.submitted.size() == 1);
	CHECK(f.saved.empty());
	CHECK(f.field()->text().toUTF8() == "sam@example.org");
	CHECK(f.summary() == "A name cannot contain @.");
	CHECK(f.summary_shown());
	CHECK(f.error() == "A name cannot contain @.");
	CHECK(f.field()->attributeValue("aria-invalid") == "true");

	// The next press clears the refusal before it answers.
	f.answer.reset();
	f.type("Samwise");
	f.press();
	CHECK(f.error().empty());
	CHECK_FALSE(f.summary_shown());
	REQUIRE(f.saved.size() == 1);
	CHECK(f.saved.front() == "Samwise");
	CHECK(f.refused.size() == 1);
}

TEST_CASE("refused() carries the sentence, emitted once the form has said it")
{
	fixture f;
	f.answer = std::unexpected{std::string{"That account no longer exists."}};
	f.type("Samwise");
	f.press();
	CHECK(f.refused == std::vector<std::string>{"That account no longer exists."});
	// Last: the field already said why when it fired, so a receiver may
	// destroy the form there.
	CHECK(f.error_at_refusal == "That account no longer exists.");

	// A receiver that destroys the form: nothing of it runs after.
	f.form->refused().connect([&f](const std::string&) { f.owned.reset(); });
	f.type("Samwise");
	f.press();
	CHECK(f.owned == nullptr);
}

TEST_CASE("the drawn name sent back after someone renamed meanwhile shows the new name, and typed again saves")
{
	// A coach's form drawn with Sam; the member renames themselves Bob; the
	// coach types Sam to put it back.
	fixture f;
	f.stored = "Bob";
	f.type("Sam");
	f.press();
	CHECK(f.submitted.empty());
	CHECK(f.saved.empty());
	CHECK(f.field()->text().toUTF8() == "Bob");
	CHECK(f.summary_shown());
	CHECK(f.summary() == "This name was changed to Bob since you opened the form.");

	// Now drawn with Bob, Sam is a choice.
	f.type("Sam");
	f.press();
	CHECK(f.submitted == std::vector<std::string>{"Sam"});
	CHECK(f.saved == std::vector<std::string>{"Sam"});
	CHECK_FALSE(f.summary_shown());
}

TEST_CASE("the stored name typed is no change, whatever the form was drawn with")
{
	fixture f;
	f.stored = "Bob";
	f.type(" Bob ");
	f.press();
	CHECK(f.submitted.empty());
	CHECK_FALSE(f.summary_shown());
	CHECK(f.toasts.said() == "Nothing changed.");

	// A third name saves.
	f.type("Samwise");
	f.press();
	CHECK(f.submitted == std::vector<std::string>{"Samwise"});
}

TEST_CASE("with no stored name to read, the press goes to submit, which answers")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	std::vector<std::string>   submitted;
	ui::name_form              form{
    ui::name_form_options{.id      = "manage-name",
	                                     .current = "Sam",
	                                     .submit = [&submitted](std::string typed) -> std::expected<std::string, std::string> {
                            submitted.push_back(typed);
                            return std::unexpected{std::string{"That account no longer exists."}};
                          },
	                                     .stored = [] { return std::optional<std::string>{}; }}};
	form.submit();
	CHECK(submitted == std::vector<std::string>{"Sam"});
	CHECK(form.status().summary()->text().toUTF8() == "That account no longer exists.");
}

TEST_CASE("Enter in the field saves, as Save does")
{
	fixture f;
	f.type("Samwise");
	f.field()->enterPressed().emit();
	CHECK(f.submitted == std::vector<std::string>{"Samwise"});
	CHECK(f.saved == std::vector<std::string>{"Samwise"});
}

TEST_CASE("a press whose sign-in has ended does nothing at all")
{
	fixture f;
	f.signed_in = false;
	f.type("Samwise");
	f.press();
	CHECK(f.submitted.empty());
	CHECK(f.saved.empty());
	CHECK_FALSE(f.summary_shown());
}

TEST_CASE("with no re-check given, a press saves")
{
	fixture f{ui::name_form_cancel::close_dialog, false};
	f.type("Samwise");
	f.press();
	CHECK(f.saved == std::vector<std::string>{"Samwise"});
}

TEST_CASE("Cancel: a close request to the popup, or a link to its page")
{
	SECTION("close_dialog")
	{
		fixture     f{ui::name_form_cancel::close_dialog};
		auto* const cancel = dynamic_cast<Wt::WPushButton*>(f.form->findById("change-name-cancel"));
		REQUIRE(cancel != nullptr);
		CHECK(cancel->attributeValue("data-dialog-action") == "request-close");
		CHECK(cancel->attributeValue("type") == "button");
	}
	SECTION("link")
	{
		fixture     f{ui::name_form_cancel::link};
		auto* const cancel = dynamic_cast<Wt::WAnchor*>(f.form->findById("change-name-cancel"));
		REQUIRE(cancel != nullptr);
		CHECK(cancel->text().toUTF8() == "Cancel");
		CHECK(cancel->link().url().find("members") != std::string::npos);
		CHECK(cancel->link().url().find("wtd=") == std::string::npos);
	}
}

TEST_CASE("the ids follow the caller's prefix")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	ui::name_form              form{ui::name_form_options{
	               .id = "manage-name", .current = "Ada", .submit = [](std::string) -> std::expected<std::string, std::string> {
      return {};
    }}};
	CHECK(form.id() == "manage-name-form");
	CHECK(form.findById("manage-name-field") != nullptr);
	CHECK(form.findById("manage-name-save") != nullptr);
	CHECK(form.findById("manage-name-cancel") != nullptr);
	CHECK(form.findById("manage-name-hint") != nullptr);
}

TEST_CASE("add_name_field is the field alone: the hint, the labelled control and its wiring, no buttons")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       parent;
	const auto                 field = ui::add_name_field(&parent, "claim-name", "Ada Lovelace");

	auto* const edit = dynamic_cast<Wt::WLineEdit*>(field.control);
	REQUIRE(edit != nullptr);
	CHECK(edit->id() == "claim-name-field");
	CHECK(edit->text().toUTF8() == "Ada Lovelace");
	CHECK(edit->attributeValue("autocomplete") == "off");
	CHECK(edit->attributeValue("spellcheck") == "false");
	CHECK(edit->attributeValue("aria-describedby") == "claim-name-hint claim-name-field-error");
	REQUIRE(field.error != nullptr);
	CHECK(field.error->id() == "claim-name-field-error");
	auto* const hint = dynamic_cast<Wt::WText*>(parent.findById("claim-name-hint"));
	REQUIRE(hint != nullptr);
	CHECK(hint->text().toUTF8() == "Up to 40 characters. No @.");
	CHECK(parent.findById("claim-name-save") == nullptr);
	CHECK(parent.findById("claim-name-cancel") == nullptr);
	CHECK(parent.findById("claim-name-form") == nullptr);
}

TEST_CASE("a Save holding the name the form was drawn with changes nothing")
{
	// Without JavaScript Save is always enabled: pressed on the untouched
	// field, or with only its spacing changed, it must not send the drawn
	// name back over one a coach saved meanwhile.
	for(const std::string typed: {"Sam", "  Sam "})
	{
		fixture f;
		f.type(typed);
		f.press();
		CHECK(f.submitted.empty());
		CHECK(f.saved.empty());
		CHECK_FALSE(f.summary_shown());
		CHECK(f.toasts.said() == "Nothing changed.");
	}

	// After a save the drawn name is the stored one: saving it again is no
	// change either, and another name still saves.
	fixture f;
	f.type("Samwise");
	f.press();
	f.type("Samwise");
	f.press();
	CHECK(f.submitted == std::vector<std::string>{"Samwise"});
	f.type("Sam");
	f.press();
	CHECK(f.submitted == std::vector<std::string>{"Samwise", "Sam"});
}

TEST_CASE("with no stored callback, the drawn name stands in for the stored one")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	std::vector<std::string>    submitted;
	ui::name_form               form{
    ui::name_form_options{.id      = "change-name",
	                                      .current = "Sam",
	                                      .submit = [&submitted](std::string typed) -> std::expected<std::string, std::string> {
                            submitted.push_back(typed);
                            return typed;
                          }}};
	auto* const field = dynamic_cast<Wt::WLineEdit*>(form.findById("change-name-field"));
	REQUIRE(field != nullptr);
	field->setText("  Sam ");
	form.submit();
	CHECK(submitted.empty());
	CHECK(toasts.said() == "Nothing changed.");

	field->setText("Samwise");
	form.submit();
	CHECK(submitted == std::vector<std::string>{"Samwise"});
}
