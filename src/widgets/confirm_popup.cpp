#include "confirm_popup.hpp"

#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WWebWidget.h>

#include <memory>
#include <string>
#include <utility>

#include "build_version.hpp"
#include "text.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/status_region.hpp"
#include "widgets/ui_text.hpp"

namespace ui
{
	namespace
	{
		void require_confirm_script()
		{
			// Idempotent per URL. The popup and the in-place form both carry
			// the must-type attributes, and either may be the first on a page.
			if(auto* const app = Wt::WApplication::instance())
			{
				app->require("/js/confirm.js?v=" BUILD_VERSION);
			}
		}

		std::string type_to_confirm(const std::string& text)
		{
			return "Type " + text + " to confirm.";
		}

		// A must-type refusal, under a field whose label already asks
		// type_to_confirm(): the error describes the field (aria-describedby),
		// so repeating the label there would be heard twice.
		constexpr const char* typed_mismatch = "What you typed does not match.";

		std::string explanation_id(const confirmation& c)
		{
			return c.id + "-explanation";
		}

		// Counts a running handler for the length of a scope (retire_fill).
		struct handling
		{
			explicit handling(int& count): m_count{count} { ++m_count; }
			~handling() { --m_count; }
			handling(const handling&)            = delete;
			handling& operator=(const handling&) = delete;

		private:
			int& m_count;
		};

		// The two answers' ids: <id>-safe and <id>-action, unless a scripted
		// question names its own.
		struct answer_ids
		{
			std::string safe;
			std::string action;
		};

		answer_ids ids_of(const confirmation& c)
		{
			return {c.id + "-safe", c.id + "-action"};
		}

		// What both forms hold below the question.
		struct parts
		{
			Wt::WLineEdit*   typed{nullptr};
			Wt::WText*       typed_error{nullptr};
			Wt::WPushButton* safe{nullptr};
			Wt::WPushButton* action{nullptr};
		};

		// The explanation, the must-type field when there is one, then the
		// buttons, safe first. `in_popup`: the action starts disabled when
		// something must be typed, for confirm.js to enable — never in place,
		// where no script may be running to enable it (confirm.js disables it
		// there itself, when it runs).
		parts add_body(Wt::WContainerWidget* box, const confirmation& c, bool in_popup, const answer_ids& ids)
		{
			parts out;
			// confirm.js looks for the action inside the nearest of these.
			box->setAttributeValue("data-confirm", "");
			if(!c.explanation.empty())
			{
				// What describes the question: the popup's aria-describedby,
				// and the in-place group's.
				add_paragraph(box, c.explanation, "confirm-explanation")->setId(explanation_id(c));
			}
			if(c.details)
			{
				c.details(box);
			}

			if(c.must_type)
			{
				const auto  typed_id = c.id + "-typed";
				auto* const field    = box->addNew<Wt::WContainerWidget>();
				field->setStyleClass("field confirm-typed");
				auto* const label = field->addNew<Wt::WLabel>();
				// Plain: the text to type is a username its owner chose.
				set_plain_text(label, type_to_confirm(*c.must_type));
				label->setWordWrap(true);
				out.typed = field->addNew<Wt::WLineEdit>();
				out.typed->setId(typed_id);
				label->setBuddy(out.typed);
				out.typed->setAttributeValue("data-confirm-must", Wt::WString::fromUTF8(*c.must_type));
				out.typed->setAttributeValue("autocomplete", "off");
				out.typed->setAttributeValue("autocapitalize", "none");
				out.typed->setAttributeValue("spellcheck", "false");
				// Typing here is not work the popup would lose: closing it
				// never asks "Discard what you've entered?" (dialog.js).
				out.typed->setAttributeValue("data-dialog-ignore", "");
				out.typed->setAttributeValue("aria-describedby", typed_id + "-error");
				out.typed_error = field->addNew<Wt::WText>();
				out.typed_error->setId(typed_id + "-error");
				out.typed_error->setInline(false);
				out.typed_error->setStyleClass("field-error");
				set_plain_text(out.typed_error, "");
			}

			auto* const actions = box->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("confirm-actions");
			out.safe   = add_button(actions, c.safe_label, button_kind::secondary, ids.safe);
			out.action = add_button(actions, c.action_label, c.action_kind, ids.action);
			out.action->setAttributeValue("data-confirm-action", "");
			// Both answers: confirm.js drops a double click's second click on
			// either, so the click that asked never answers too.
			out.safe->setAttributeValue("data-confirm-safe", "");
			if(c.must_type && in_popup)
			{
				// The attribute, not setDisabled(): Wt ignores a click on a
				// widget it holds disabled, and confirm.js enables this one in
				// the browser alone.
				out.action->setAttributeValue("disabled", "disabled");
			}
			return out;
		}

		// The <dialog> a question is asked in, built on the full render.
		modal_dialog* add_question_dialog(Wt::WContainerWidget* parent, const std::string& dialog_id)
		{
			auto* const dialog = parent->addNew<modal_dialog>(dialog_id, "");
			dialog->addStyleClass("confirm-dialog");
			return dialog;
		}

		struct filled
		{
			Wt::WContainerWidget* fill{nullptr};
			parts                 body;
		};

		// The question in the popup: its heading, what describes it, and its
		// body in a .confirm-body that a refill takes out whole.
		filled fill_question(modal_dialog* dialog, const confirmation& c, const answer_ids& ids)
		{
			dialog->set_title(c.question);
			// Heard with the question. Emptied for one with no explanation: Wt
			// cannot remove an attribute, and an empty list names nothing.
			dialog->setAttributeValue("aria-describedby", c.explanation.empty() ? std::string{} : explanation_id(c));
			filled out;
			out.fill = dialog->content()->addNew<Wt::WContainerWidget>();
			out.fill->setStyleClass("confirm-body");
			out.body = add_body(out.fill, c, true, ids);
			// The safe button is what showModal() focuses, so Enter, or a
			// second click landing where the opener was, never confirms.
			out.body.safe->setAttributeValue("autofocus", "autofocus");
			return out;
		}

		// The server's own check of a must-type field: true when the press
		// may go ahead, else the refusal shown on the field and focused.
		bool typed_ok(const confirmation& c, Wt::WLineEdit* typed, Wt::WText* error)
		{
			if(!c.must_type)
			{
				return true;
			}
			if(typed_matches(typed->text().toUTF8(), *c.must_type))
			{
				set_plain_text(error, "");
				typed->removeStyleClass("has-error");
				// "false", not empty: Wt cannot remove an attribute, and an
				// empty value is no ARIA token.
				typed->setAttributeValue("aria-invalid", "false");
				return true;
			}
			set_plain_text(error, typed_mismatch);
			typed->addStyleClass("has-error");
			typed->setAttributeValue("aria-invalid", "true");
			typed->setFocus(true);
			return false;
		}

		std::string typed_text(Wt::WLineEdit* typed)
		{
			return typed == nullptr ? std::string{} : typed->text().toUTF8();
		}
	} // namespace

	bool typed_matches(std::string_view typed, std::string_view expected)
	{
		return text::trim(typed) == expected;
	}

	confirm_popup::confirm_popup(const std::string& dialog_id)
	{
		setStyleClass("confirm-popup");
		m_dialog = add_question_dialog(this, dialog_id);
		m_dialog->closed().connect(this, &confirm_popup::dialog_closed);
		require_confirm_script();
	}

	confirm_popup::~confirm_popup() = default;

	void confirm_popup::ask(confirmation c, const Wt::WWidget& opener)
	{
		// Refill, never rebuild: the <dialog> was made on the full render.
		retire_fill();
		m_current                = std::move(c);
		const auto [fill, built] = fill_question(m_dialog, m_current, ids_of(m_current));
		m_fill                   = fill;
		m_typed                  = built.typed;
		m_typed_error            = built.typed_error;
		built.safe->clicked().connect([this] {
			const handling running{m_handling};
			const auto     serial  = m_dialog->open_serial();
			auto           current = std::exchange(m_current, confirmation{});
			if(current.on_cancel)
			{
				current.on_cancel();
			}
			if(m_dialog->open_serial() == serial)
			{
				close();
			}
		});
		built.action->clicked().connect(this, &confirm_popup::confirm_pressed);

		m_dialog->open();
		// After open(), which forgets any earlier target.
		m_dialog->return_focus_to(opener);
		// showModal() focuses the autofocus button; said again in case a
		// browser focused the Close button first.
		m_dialog->doJavaScript("ntrDialog.focus(" + Wt::WWebWidget::jsStringLiteral(m_current.id + "-safe") + ");");
	}

	void confirm_popup::confirm_pressed()
	{
		if(!typed_ok(m_current, m_typed, m_typed_error))
		{
			return;
		}
		const handling running{m_handling};
		const auto     serial  = m_dialog->open_serial();
		auto           current = std::exchange(m_current, confirmation{});
		if(current.on_confirm)
		{
			current.on_confirm(typed_text(m_typed));
		}
		// Unless on_confirm asked the next question, which is showing now.
		if(m_dialog->open_serial() == serial)
		{
			close();
		}
	}

	void confirm_popup::close()
	{
		m_server_closing = true;
		m_dialog->close();
		m_server_closing = false;
		retire_fill();
		m_current = confirmation{};
	}

	void confirm_popup::retire_fill()
	{
		if(m_handling == 0)
		{
			m_retired.clear();
		}
		if(m_fill != nullptr)
		{
			m_retired.push_back(m_dialog->content()->removeWidget(m_fill));
		}
		m_fill        = nullptr;
		m_typed       = nullptr;
		m_typed_error = nullptr;
		m_dialog->set_title("");
		m_dialog->setAttributeValue("aria-describedby", "");
	}

	bool confirm_popup::is_open() const
	{
		return m_dialog->is_open();
	}

	bool confirm_popup::is_asking(std::string_view id) const
	{
		return is_open() && m_current.id == id;
	}

	void confirm_popup::return_focus_to(const Wt::WWidget& target)
	{
		m_dialog->return_focus_to(target);
	}

	void confirm_popup::focus_after(const status_region& status, const Wt::WWidget* fallback)
	{
		if(!is_open())
		{
			return;
		}
		if(auto* const summary = status.summary(); summary != nullptr && !summary->isHidden())
		{
			return_focus_to(*summary);
		}
		else if(fallback != nullptr)
		{
			return_focus_to(*fallback);
		}
	}

	void confirm_popup::dialog_closed()
	{
		if(m_server_closing)
		{
			return;
		}
		// The browser's close: Escape, Close or an outside click. A cancel.
		const handling running{m_handling};
		auto           current = std::exchange(m_current, confirmation{});
		if(current.on_cancel)
		{
			current.on_cancel();
		}
		if(!m_dialog->is_open())
		{
			retire_fill();
		}
	}

	scripted_answers add_scripted_question(Wt::WContainerWidget* parent, const std::string& dialog_id,
	                                       const scripted_question& q)
	{
		auto* const        dialog = add_question_dialog(parent, dialog_id);
		const confirmation c{
		  .question     = q.question,
		  .safe_label   = q.safe_label,
		  .action_label = q.action_label,
		  .action_kind  = q.action_kind,
		  .id           = dialog_id,
		};
		const auto built = fill_question(dialog, c, answer_ids{q.safe_id, q.action_id}).body;
		// The double-click guard on its answers.
		require_confirm_script();
		return {built.safe, built.action};
	}

	Wt::WContainerWidget* add_inline_confirmation(Wt::WContainerWidget* parent, confirmation c, inline_focus focus)
	{
		auto* const box = parent->addNew<Wt::WContainerWidget>();
		box->setStyleClass("inline-confirmation");
		box->setAttributeValue("role", "group");
		box->setAttributeValue("aria-labelledby", c.id + "-question");
		if(!c.explanation.empty())
		{
			box->setAttributeValue("aria-describedby", explanation_id(c));
		}
		auto* const question = add_paragraph(box, c.question, "confirm-question");
		question->setId(c.id + "-question");

		const auto  built   = add_body(box, c, false, ids_of(c));
		const auto  current = std::make_shared<confirmation>(std::move(c));
		auto* const typed   = built.typed;
		auto* const error   = built.typed_error;
		// Each handler copies what it needs before calling out: the caller
		// removes this box from on_confirm or on_cancel, which destroys the
		// lambda that is running.
		built.safe->clicked().connect([current] {
			const auto held = current;
			if(held->on_cancel)
			{
				held->on_cancel();
			}
		});
		built.action->clicked().connect([current, typed, error] {
			const auto held = current;
			if(!typed_ok(*held, typed, error))
			{
				return;
			}
			const auto text = typed_text(typed);
			if(held->on_confirm)
			{
				held->on_confirm(text);
			}
		});
		if(focus == inline_focus::safe)
		{
			// Without JavaScript the page is plain HTML, where setFocus writes
			// nothing: autofocus is what the browser reads on load, and the
			// focus scrolls the button into view (clear of a sticky bar,
			// whose scroll-padding-bottom the scroll keeps).
			if(!Wt::WApplication::instance()->environment().ajax())
			{
				built.safe->setAttributeValue("autofocus", "autofocus");
			}
			built.safe->setFocus();
		}
		require_confirm_script();
		return box;
	}
} // namespace ui
