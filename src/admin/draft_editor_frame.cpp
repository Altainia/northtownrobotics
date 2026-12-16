#include "admin/draft_editor_frame.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WDateTime.h>
#include <Wt/WEnvironment.h>
#include <Wt/WImage.h>
#include <Wt/WLabel.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <memory>
#include <stdexcept>
#include <utility>

#include "admin/admin_routes.hpp"
#include "admin/draft_checks.hpp"
#include "attendance/team_clock.hpp"
#include "build_version.hpp"
#include "auth/user_db.hpp"
#include "text.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/date_text.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/external_links.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/render_context.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	void add_pill(Wt::WContainerWidget* parent, std::string_view words, std::string_view modifier)
	{
		ui::add_text(parent, words, "state-pill state-pill-" + std::string{modifier});
	}

	void add_state_pill(Wt::WContainerWidget* parent, bool live, const std::string& id)
	{
		auto* const pill = ui::add_text(parent, live ? "Live" : "Not on site",
		                                std::string{"state-pill state-pill-"} + (live ? "live" : "off"));
		if(!id.empty())
		{
			pill->setId(id);
		}
	}

	std::string working_note_words(const std::string& when)
	{
		return "Your changes from " + when + " aren't submitted yet.";
	}

	namespace
	{
		// A JavaScript string literal of an id (dirty_form.hpp's rule: plain
		// characters only, so nothing needs escaping).
		std::string js_literal(const std::string& id)
		{
			return "'" + id + "'";
		}

		std::string_view browser_word(store_outcome outcome)
		{
			switch(outcome)
			{
			case store_outcome::stored:
			case store_outcome::unchanged:
			case store_outcome::ended:
			case store_outcome::photo_removed:
				return "stored";
			case store_outcome::other_tab:
				return "stopped";
			case store_outcome::failed:
				break;
			}
			return "failed";
		}
	} // namespace

	working_form::working_form(): m_store{this, "workingStore"}
	{
		if(auto* const app = Wt::WApplication::instance(); app != nullptr)
		{
			app->require("/js/working_copy.js?v=" BUILD_VERSION);
		}
	}

	void working_form::define_store_function()
	{
		doJavaScript("(window.ntrWorkingStore=window.ntrWorkingStore||{})[" + js_literal(id()) + "]=function(s){" +
		             m_store.createCall({"s"}) + "};");
	}

	void working_form::enableAjax()
	{
		Wt::WContainerWidget::enableAjax();
		define_store_function();
	}

	draft_editor_frame::draft_editor_frame(working_form* form, std::string form_id, frame_words words,
	                                       ui::modal_dialog& confirm_dialog, const render_context& ctx,
	                                       working_hooks hooks):
	  m_form_id{std::move(form_id)},
	  m_words{std::move(words)},
	  m_drafts{&ctx.drafts},
	  m_hooks{std::move(hooks)},
	  m_dialog{confirm_dialog},
	  m_users{ctx.users},
	  m_session{ctx.session},
	  m_formats{ctx.formats}
	{
		ui::track_working(form, m_form_id);
		form->define_store_function();
		// Connected before anything renders, so Wt accepts the browser's emit.
		form->store_requested().connect(this, [this](int seq) { store_from_browser(seq); });
		m_dialog.closed().connect(this, [this] { m_confirm.reset(); });
	}

	void draft_editor_frame::add_banner(Wt::WContainerWidget* parent, const frame_state& state)
	{
		if(!state.draft.has_value())
		{
			return;
		}
		const auto& kind = m_words.kind_noun;

		auto* const banner = parent->addNew<Wt::WContainerWidget>();
		banner->setId("draft-banner");
		banner->setStyleClass("editor-draft-banner");
		banner->setAttributeValue("role", "status");

		std::string words;
		if(state.draft_unreadable)
		{
			words = "The saved draft could not be read, so this shows the live " + kind + ". " +
			        "Submit for review replaces it.";
		}
		else
		{
			const auto who = state.draft->saved_by == m_session.user_id
			                   ? std::string{"you"}
			                   : auth::display_name_for(m_users, state.draft->saved_by);
			const auto when =
			  ui::short_when(state.draft->saved_at, m_formats, attendance::team_zone().value_or(nullptr));
			words =
			  "Draft — " + who + " saved this " + when + ". " +
			  (state.live ? "The live " + kind + " has not changed." : "This " + kind + " is not on the site yet.");
		}
		ui::add_text(banner, words, "editor-draft-banner-text")->setId("draft-banner-text");

		// A History revert (or any other recorded change to the live row)
		// since the draft was started: the draft still holds it as it was
		// then, and its Publish replaces the current one (drafts spec §3).
		// Neutral wording, because a revert is only one way here.
		if(!state.draft_unreadable && state.draft_older)
		{
			ui::add_text(banner,
			             "The " + kind +
			               " has changed since this draft was started. Publishing the draft replaces the "
			               "current " +
			               kind + ".",
			             "editor-draft-banner-text")
			  ->setId("draft-banner-older");
		}

		// Sent back by a coach: who, and the review task where they said why.
		if(state.sent_back_by.has_value())
		{
			auto* const note = banner->addNew<Wt::WContainerWidget>();
			note->setHtmlTagName("p");
			note->setId("sent-back-note");
			note->setStyleClass("editor-draft-banner-text");
			if(state.review_task_id.has_value())
			{
				ui::add_text(note, "Sent back by " + *state.sent_back_by + " — ");
				auto* const task = note->addNew<Wt::WAnchor>(ui::page_link(tasks::task_path(*state.review_task_id)));
				task->setId("sent-back-task");
				ui::add_text(task, "see the review task");
			}
			else
			{
				ui::add_text(note, "Sent back by " + *state.sent_back_by + ".");
			}
		}

		// The shared draft's own preview, whatever this person's copy holds.
		auto* const preview = banner->addNew<Wt::WAnchor>(ui::page_link(state.preview_path + "/draft"));
		preview->setId("draft-banner-preview");
		ui::add_text(preview, "Preview the draft");

		// What the draft changes against the live site.
		if(!state.changes_path.empty())
		{
			auto* const changes = banner->addNew<Wt::WAnchor>(ui::page_link(state.changes_path));
			changes->setId("draft-changes-link");
			ui::add_text(changes, "See changes");
		}
	}

	void draft_editor_frame::add_unsaved_note(Wt::WContainerWidget* parent, const frame_state& state)
	{
		if(!state.unsaved_from.has_value())
		{
			return;
		}
		auto* const note = parent->addNew<Wt::WContainerWidget>();
		note->setId("unsaved-note");
		note->setStyleClass("editor-unsaved-note");
		const auto when = ui::short_when(*state.unsaved_from, m_formats, attendance::team_zone().value_or(nullptr));
		// What the copy holds is in the form already, and Discard my
		// changes… is the bar's.
		ui::add_paragraph(note,
		                  state.unsaved_unreadable
		                    ? "Your changes from " + when + " could not be read, so this shows what is saved."
		                    : working_note_words(when),
		                  "editor-unsaved-note-text")
		  ->setId("unsaved-note-text");
		if(state.unsaved_photo_removed && !state.unsaved_unreadable)
		{
			ui::add_paragraph(note, "A photo in your changes was removed from the site.")->setId("unsaved-note-photo");
		}
	}

	Wt::WContainerWidget* draft_editor_frame::add_confirm_host(Wt::WContainerWidget* parent)
	{
		auto* const host = parent->addNew<Wt::WContainerWidget>();
		host->setId("editor-confirm-host");
		m_confirm_host = host;
		return host;
	}

	void draft_editor_frame::add_bar(Wt::WContainerWidget* parent, const frame_state& state,
	                                 std::function<void()> on_save, std::function<void()> on_publish,
	                                 std::function<void(int)> on_discard, std::function<void()> on_preview,
	                                 std::function<void()>                       on_discard_mine,
	                                 std::function<void(const send_back_press&)> on_send_back)
	{
		m_save         = nullptr;
		m_publish      = nullptr;
		m_discard_mine = nullptr;

		auto* const bar = parent->addNew<Wt::WContainerWidget>();
		bar->setId("editor-bar");
		bar->setStyleClass("editor-bar");

		// The save status: plain text, never a live region, so a screen
		// reader is not interrupted at every store (only a failure is said,
		// through the screen's status). working_copy.js keeps it from these
		// words; the server renders the settled one, which is what a browser
		// without JavaScript keeps.
		auto* const status_box = bar->addNew<Wt::WContainerWidget>();
		status_box->setStyleClass("editor-bar-save");
		auto* const status = ui::add_text(status_box, working_saved_words, "editor-bar-status");
		status->setId("editor-bar-status");
		status->setAttributeValue("data-working-status", m_form_id);
		status->setAttributeValue("data-saving", Wt::WString::fromUTF8(std::string{working_saving_words}));
		status->setAttributeValue("data-saved", Wt::WString::fromUTF8(std::string{working_saved_words}));
		status->setAttributeValue("data-failed", Wt::WString::fromUTF8(std::string{working_failed_words}));
		status->setAttributeValue("data-stopped", Wt::WString::fromUTF8(std::string{other_tab_words}));
		// Where focus goes when the button holding it is removed.
		status->setAttributeValue("tabindex", "-1");
		// The script's alone: shown after a failed store, it asks again. No
		// server handler, so it is no submit without JavaScript, where it
		// stays hidden (a store there is a press's, said by the press).
		auto* const retry =
		  ui::add_button(status_box, "Try again", ui::button_kind::secondary, "working-retry", ui::button_size::small);
		retry->setAttributeValue("data-working-retry", m_form_id);
		retry->setAttributeValue("hidden", "hidden");

		auto* const actions = bar->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("editor-bar-actions");

		// This person's copy: shown while one is stored, the store answering
		// whether it is.
		auto* const mine =
		  ui::add_button(actions, "Discard my changes…", ui::button_kind::destructive, "discard-mine");
		m_discard_mine = mine;
		mine->setHidden(!state.has_copy);
		mine->clicked().connect([this, on_discard_mine = std::move(on_discard_mine), draft = state.draft.has_value()] {
			ask({.title         = "Discard your changes",
			     .question      = "Discard your changes? " + (draft ? std::string{"The draft is not affected."}
			                                                        : "The live " + m_words.kind_noun + " is not affected."),
			     .confirm_label = "Discard my changes",
			     .confirm_id    = "discard-mine-confirm",
			     .action        = on_discard_mine});
		});

		if(state.draft.has_value())
		{
			auto* const discard =
			  ui::add_button(actions, "Discard draft…", ui::button_kind::destructive, "discard-draft");
			const int version = state.draft->version;
			discard->clicked().connect([this, version, on_discard = std::move(on_discard)] {
				// Asked at the press: a copy begun since the bar was built
				// counts. Discarding the draft ends it too (the copy was
				// over this draft), which the question says.
				ask({.title    = "Discard draft",
				     .question = "Discard this draft? The live " + m_words.kind_noun + " is not affected." +
				                 (has_copy() ? " Your changes that aren't submitted are discarded too." : ""),
				     .confirm_label = "Discard draft",
				     .confirm_id    = "discard-draft-confirm",
				     .action        = [on_discard, version] { on_discard(version); }});
			});
		}

		auto* const preview = ui::add_button(actions, "Preview", ui::button_kind::secondary, "preview-draft");
		preview->clicked().connect(std::move(on_preview));

		// The one action a drafter's screen is for; a coach's is Publish.
		auto* const save =
		  ui::add_button(actions, "Submit for review",
		                 state.publisher ? ui::button_kind::secondary : ui::button_kind::primary, "save-draft");
		m_save = save;
		save->clicked().connect(std::move(on_save));

		if(!state.publisher)
		{
			return;
		}
		// A student's draft goes back to them with a coach's note, on the
		// task board (review spec, call 5).
		if(state.send_back_to.has_value() && state.draft.has_value() && on_send_back)
		{
			auto* const send = ui::add_button(actions, "Send back…", ui::button_kind::secondary, "send-back");
			send->clicked().connect(
			  [this, send, author = *state.send_back_to, version = state.draft->version,
			   on_send_back = std::move(on_send_back)] { ask_send_back(*send, author, version, on_send_back); });
		}
		else if(state.cannot_send_back_to.has_value() && state.draft.has_value())
		{
			// Where Send back… would be, why it is not.
			auto* const why = ui::add_text(
			  actions, *state.cannot_send_back_to + " can no longer draft, so this draft cannot be sent back.",
			  "editor-bar-note");
			why->setId("send-back-unavailable");
		}
		// With a copy it publishes the copy; with a draft, the draft; Not on
		// the site with neither, the item as it stands (how an Unpublish is
		// undone). The press says when there is nothing new.
		auto* const publish = ui::add_button(actions, state.draft.has_value() ? "Publish draft…" : "Publish…",
		                                     ui::button_kind::primary, m_words.publish_id);
		m_publish           = publish;
		publish->addStyleClass("editor-bar-publish");
		publish->clicked().connect(std::move(on_publish));
	}

	void draft_editor_frame::add_this_block(Wt::WContainerWidget* parent, const frame_state& state,
	                                        std::function<void()> on_unpublish, std::function<void()> on_delete,
	                                        std::string unpublish_question, std::string delete_question)
	{
		const auto& kind = m_words.kind_noun;

		// Only its actions: whether it is live is the title row's pill. With
		// none to offer, no block at all.
		if(!state.publisher || (!state.live && !state.may_delete))
		{
			return;
		}
		auto* const group = parent->addNew<Wt::WContainerWidget>();
		group->setStyleClass("editor-group editor-group-this-page");
		group->setId(m_words.this_id);
		ui::add_heading(group, "h3", m_words.this_heading);

		auto* const actions = group->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("admin-actions");
		if(state.live)
		{
			// Takes it off the site and keeps it, and its draft, here.
			auto* const unpublish =
			  ui::add_button(actions, "Unpublish…", ui::button_kind::destructive, "unpublish-" + kind);
			unpublish->clicked().connect(
			  [this, on_unpublish = std::move(on_unpublish), question = std::move(unpublish_question)] {
				  ask({.title         = "Unpublish " + m_words.kind_noun,
				       .question      = question,
				       .confirm_label = "Unpublish",
				       .confirm_id    = "unpublish-confirm",
				       .action        = on_unpublish});
			  });
		}
		if(!state.may_delete)
		{
			return;
		}
		auto* const remove =
		  ui::add_button(actions, m_words.delete_label, ui::button_kind::destructive, "delete-" + kind);
		remove->clicked().connect([this, on_delete = std::move(on_delete), question = std::move(delete_question)] {
			ask({.title         = "Delete " + m_words.kind_noun,
			     .question      = question,
			     .confirm_label = "Delete " + m_words.kind_noun,
			     .confirm_id    = "delete-" + m_words.kind_noun + "-confirm",
			     .action        = on_delete});
		});
	}

	// ── Confirmations ─────────────────────────────────────────────────────────

	void draft_editor_frame::ask(confirmation question)
	{
		m_confirm = std::move(question);
		// A scripted page asks in the popup; a plain one in the form, at its
		// top, where the page load after this press puts the reader. Decided
		// at the press: a page's first render is plain HTML even for a
		// browser that runs scripts.
		const bool in_popup = Wt::WApplication::instance()->environment().ajax();
		if(in_popup)
		{
			m_dialog.set_title(m_confirm->title);
			fill_confirmation(m_dialog.content(), true);
			m_dialog.open();
			return;
		}
		if(m_confirm_host)
		{
			fill_confirmation(m_confirm_host.get(), false);
		}
	}

	void draft_editor_frame::ask_send_back(const Wt::WWidget& opener, const std::string& author, int draft_version,
	                                       std::function<void(const send_back_press&)> on_send_back)
	{
		const bool in_popup = Wt::WApplication::instance()->environment().ajax() && m_send_back_popup != nullptr;
		// The note field, drawn by the question in either form; read at the
		// answer, before the question is taken down.
		auto             note = std::make_shared<Wt::WTextArea*>(nullptr);
		ui::confirmation c{.question = "Send this draft back to " + author + "?",
		                   .explanation =
		                     "The review task is assigned to them and moves to In progress. The draft stays here, and "
		                     "you can still publish it.",
		                   .safe_label   = "Cancel",
		                   .action_label = "Send back",
		                   .action_kind  = ui::button_kind::secondary,
		                   .id           = "send-back-confirm",
		                   .details      = [note, author](Wt::WContainerWidget* parent) {
                         auto* const field = parent->addNew<Wt::WContainerWidget>();
                         field->setStyleClass("field send-back-note");
                         auto* const label = field->addNew<Wt::WLabel>();
                         ui::set_plain_text(label, "Note for " + author + " (optional)");
                         label->setWordWrap(true);
                         auto* const area = field->addNew<Wt::WTextArea>();
                         area->setId("send-back-note");
                         area->setRows(3);
                         label->setBuddy(area);
                         *note = area;
		                   }};
		if(in_popup)
		{
			c.on_confirm = [this, note, author, draft_version, on_send_back](const std::string&) {
				const auto text = *note != nullptr ? (*note)->text().toUTF8() : std::string{};
				// The bar is rebuilt by what follows: the focus goes to the title.
				if(m_focus_target && m_send_back_popup != nullptr)
				{
					m_send_back_popup->return_focus_to(*m_focus_target);
				}
				on_send_back({.note = text, .author = author, .draft_version = draft_version});
			};
			m_send_back_popup->ask(std::move(c), opener);
			return;
		}
		if(!m_confirm_host)
		{
			return;
		}
		// Without JavaScript: in place, at the top of the form, where the page
		// load after this press puts the reader.
		m_confirm.reset();
		m_confirm_host->clear();
		c.on_cancel = [this] {
			if(m_confirm_host)
			{
				m_confirm_host->clear();
			}
		};
		c.on_confirm = [this, note, author, draft_version, on_send_back](const std::string&) {
			const auto text = *note != nullptr ? (*note)->text().toUTF8() : std::string{};
			if(m_confirm_host)
			{
				m_confirm_host->clear();
			}
			on_send_back({.note = text, .author = author, .draft_version = draft_version});
		};
		ui::add_inline_confirmation(m_confirm_host.get(), std::move(c), ui::inline_focus::safe);
	}

	void draft_editor_frame::set_focus_target(Wt::WWidget* target)
	{
		m_focus_target = target;
	}

	void draft_editor_frame::fill_confirmation(Wt::WContainerWidget* host, bool in_popup)
	{
		host->clear();
		auto* box = host;
		if(!in_popup)
		{
			box = host->addNew<Wt::WContainerWidget>();
			box->setId("editor-confirm");
			box->setStyleClass("editor-confirm");
			box->setAttributeValue("role", "group");
			box->setAttributeValue("aria-labelledby", "editor-confirm-question");
		}
		ui::add_paragraph(box, m_confirm->question, "editor-confirm-question")->setId("editor-confirm-question");
		if(m_confirm->details)
		{
			m_confirm->details(box);
		}

		auto* const actions = box->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("admin-actions");
		auto* const keep = ui::add_button(actions, "Keep editing", ui::button_kind::secondary, "confirm-keep");
		if(!in_popup)
		{
			// The safe answer takes the focus, as ui::inline_focus::safe has
			// it: the page is plain HTML, so autofocus, which also scrolls it
			// into view clear of the bar (_editor_bar.scss).
			keep->setAttributeValue("autofocus", "autofocus");
		}
		keep->clicked().connect([this, in_popup] {
			if(in_popup)
			{
				m_dialog.close();
				return;
			}
			m_confirm.reset();
			if(m_confirm_host)
			{
				m_confirm_host->clear();
			}
		});
		auto* const yes =
		  ui::add_button(actions, m_confirm->confirm_label, m_confirm->confirm_kind, m_confirm->confirm_id);
		yes->clicked().connect([this, in_popup] {
			if(!m_confirm.has_value())
			{
				return;
			}
			const auto action = m_confirm->action;
			m_confirm.reset();
			if(in_popup)
			{
				// The control that opened it may be rebuilt away.
				if(m_focus_target)
				{
					m_dialog.return_focus_to(*m_focus_target);
				}
				m_dialog.close();
			}
			else if(m_confirm_host)
			{
				// Asked and answered, whatever the action then says.
				m_confirm_host->clear();
			}
			action();
		});
	}

	// ── working_copy.js ───────────────────────────────────────────────────────

	void draft_editor_frame::mark_clean()
	{
		// A rebuilt form: nothing typed in it is waiting.
		if(auto* const app = Wt::WApplication::instance(); app != nullptr)
		{
			app->doJavaScript("window.ntrWorkingCopy&&ntrWorkingCopy.reset(" + js_literal(m_form_id) + ");");
		}
	}

	void draft_editor_frame::recheck_dirty()
	{
		store_now(std::nullopt, true);
	}

	void draft_editor_frame::mark_dirty()
	{
		store_now(std::nullopt, true);
	}

	void draft_editor_frame::leave_for(const std::string& path, const std::string& fragment)
	{
		auto* const app = Wt::WApplication::instance();
		if(app == nullptr)
		{
			return;
		}
		if(app->environment().ajax())
		{
			app->setInternalPath(path, true);
			return;
		}
		// Absolute: bookmarkUrl is relative to this page.
		// A fragment (an element id the caller spelled) only scrolls: the
		// path is what the server draws.
		app->redirect(app->makeAbsoluteUrl(ui::bookmark_url(path)) + (fragment.empty() ? "" : "#" + fragment));
	}

	// ── The working copy ──────────────────────────────────────────────────────

	void draft_editor_frame::loaded(draft_payload base, const std::optional<unsaved_copy>& copy)
	{
		m_store_base      = std::move(base);
		m_copy_version    = copy.has_value() ? copy->copy_version : 0;
		m_last_stored     = copy.has_value() ? copy->payload : m_store_base;
		m_loaded_revision = m_drafts != nullptr ? m_drafts->item_revision(m_hooks.kind, m_hooks.id) : 0;
		m_stopped         = false;
	}

	std::optional<store_outcome> draft_editor_frame::store_now(std::optional<draft_payload> payload, bool background,
	                                                           const std::string& verb)
	{
		if(m_drafts == nullptr)
		{
			return std::nullopt;
		}
		const int  seq = std::exchange(m_store_seq, 0);
		const auto say = [this, background](const std::string& message) {
			if(background && m_hooks.alert)
			{
				m_hooks.alert(message);
				return;
			}
			m_hooks.report(message);
		};
		// Another tab's copy was found: nothing more is stored from here, and
		// a press says so again.
		if(m_stopped)
		{
			say(std::string{other_tab_words});
			tell_browser(seq, store_outcome::other_tab);
			return store_outcome::other_tab;
		}
		// The sign-in first: signed out, the tab is already retired and
		// nothing below may run, not even a word to the browser.
		if(!m_hooks.may_store(verb))
		{
			return std::nullopt;
		}
		const auto typed = payload.has_value() ? std::move(*payload) : m_hooks.payload();
		auto       result =
		  m_drafts->store_working(m_hooks.owner, m_hooks.kind, m_hooks.id, typed, m_store_base, m_copy_version);
		switch(result.outcome)
		{
		case store_outcome::stored:
		case store_outcome::unchanged:
			m_copy_version = result.copy_version;
			m_last_stored  = m_copy_version != 0 ? typed : m_store_base;
			withdraw_failure();
			break;
		case store_outcome::ended:
			m_copy_version = 0;
			m_last_stored  = m_store_base;
			withdraw_failure();
			break;
		case store_outcome::other_tab:
			m_stopped = true;
			say(std::string{other_tab_words});
			break;
		case store_outcome::failed:
			say(std::string{working_failed_words});
			break;
		case store_outcome::photo_removed:
		{
			// A takedown took a photo out of the stored copy since this tab
			// last stored: its keys are the ones this tab held that the
			// stripped copy no longer does. They leave the typing too, the
			// rest stays, and it is stored over the stripped copy.
			const auto stored = m_drafts->find_unsaved(m_hooks.owner, m_hooks.kind, m_hooks.id);
			auto       kept   = typed;
			if(stored.has_value())
			{
				const auto had = keys_named_by(unsaved_copy{.kind = m_hooks.kind, .payload = m_last_stored});
				const auto now = keys_named_by(*stored);
				for(const auto& key: had)
				{
					if(!now.contains(key))
					{
						kept = strip_key_from_payload(m_hooks.kind, std::move(kept), key);
					}
				}
			}
			const auto again =
			  m_drafts->store_working(m_hooks.owner, m_hooks.kind, m_hooks.id, kept, m_store_base, result.copy_version);
			if(again.outcome == store_outcome::failed || again.outcome == store_outcome::other_tab ||
			   again.outcome == store_outcome::photo_removed)
			{
				m_copy_version = result.copy_version;
				say(std::string{working_failed_words});
				tell_browser(seq, store_outcome::failed);
				return store_outcome::failed;
			}
			// The form shows what is stored now: the photo gone, the rest of
			// the typing kept. Found by a store nobody pressed for, it is
			// said without taking the focus from where the person types.
			withdraw_failure();
			m_hooks.rebuilt();
			say("A photo in your changes was removed from the site, so it was taken out here too.");
			return again.outcome;
		}
		}
		show_discard_mine();
		tell_browser(seq, result.outcome);
		return result.outcome;
	}

	void draft_editor_frame::withdraw_failure()
	{
		if(m_hooks.withdraw)
		{
			m_hooks.withdraw(std::string{working_failed_words});
		}
	}

	void draft_editor_frame::store_from_browser(int seq)
	{
		m_store_seq = seq;
		store_now(std::nullopt, true);
		m_store_seq = 0;
	}

	void answer_working_store(const std::string& form_id, const int seq, const store_outcome outcome)
	{
		if(auto* const app = Wt::WApplication::instance(); app != nullptr)
		{
			app->doJavaScript("window.ntrWorkingCopy&&ntrWorkingCopy.result(" + js_literal(form_id) + "," +
			                  std::to_string(seq) + ",'" + std::string{browser_word(outcome)} + "');");
		}
	}

	void draft_editor_frame::tell_browser(int seq, store_outcome outcome)
	{
		answer_working_store(m_form_id, seq, outcome);
	}

	void draft_editor_frame::show_discard_mine()
	{
		if(m_discard_mine)
		{
			m_discard_mine->setHidden(!has_copy());
		}
	}

	std::optional<std::string> draft_editor_frame::stale_sentence()
	{
		if(m_drafts == nullptr || !has_copy())
		{
			return std::nullopt;
		}
		const auto copy = m_drafts->find_unsaved(m_hooks.owner, m_hooks.kind, m_hooks.id);
		if(!copy.has_value())
		{
			return std::nullopt;
		}
		if(auto refusal = stale_copy_refusal(*m_drafts, *copy, m_words.kind_noun); refusal.has_value())
		{
			return refusal;
		}
		// Begun after something moved the item on since this editor loaded:
		// the typing was over what it showed then.
		if(copy->base_item_revision != m_loaded_revision)
		{
			return stale_copy_sentence(m_words.kind_noun);
		}
		return std::nullopt;
	}

	std::optional<std::string> draft_editor_frame::discard_refusal()
	{
		if(m_drafts == nullptr)
		{
			return std::nullopt;
		}
		const auto copy = m_drafts->find_unsaved(m_hooks.owner, m_hooks.kind, m_hooks.id);
		if(m_stopped || (copy.has_value() && copy->copy_version != m_copy_version))
		{
			return std::string{other_tab_words};
		}
		return std::nullopt;
	}

	bool draft_editor_frame::end_copy()
	{
		if(m_drafts == nullptr)
		{
			return false;
		}
		const bool ended = m_drafts->discard_unsaved(m_hooks.owner, m_hooks.kind, m_hooks.id);
		if(ended)
		{
			m_copy_version = 0;
			m_last_stored  = m_store_base;
			show_discard_mine();
		}
		return ended;
	}

	void add_publish_details(Wt::WContainerWidget* host, const publish_preview& preview,
	                         const std::string& changes_path)
	{
		auto* const details = host->addNew<Wt::WContainerWidget>();
		details->setId("publish-details");
		details->setStyleClass("publish-details");

		ui::add_paragraph(details, preview.summary, "publish-summary")->setId("publish-summary");
		if(!changes_path.empty())
		{
			auto* const see = details->addNew<Wt::WAnchor>(ui::page_link(changes_path));
			see->setId("publish-see-changes");
			ui::mark_new_tab(see, "See all changes");
		}
		// A page going on the site: where the menu takes it, so the position
		// is approved with the content.
		if(!preview.menu_position.empty())
		{
			ui::add_paragraph(details, preview.menu_position, "publish-menu-position")->setId("publish-menu-position");
		}

		// A list under a lead sentence, each a <ul> a screen reader
		// counts; plain text, because every entry is typed text.
		const auto add_list = [details](const std::string& id, const std::string& lead,
		                                const std::vector<std::string>& entries) {
			if(entries.empty())
			{
				return;
			}
			ui::add_paragraph(details, lead, "publish-list-lead")->setId(id + "-lead");
			auto* const list = details->addNew<Wt::WContainerWidget>();
			list->setHtmlTagName("ul");
			list->setId(id);
			list->setAttributeValue("aria-labelledby", id + "-lead");
			for(const auto& entry: entries)
			{
				auto* const item = list->addNew<Wt::WContainerWidget>();
				item->setHtmlTagName("li");
				ui::add_text(item, entry);
			}
		};
		add_list("publish-needs-input", "These fields still say NEEDS-INPUT:", preview.needs_input);
		add_list("publish-other-pages", "This also changes the gallery on:", preview.other_pages_with_album);
		add_list("publish-old-links",
		         "These pages link to the robot's old address, so a visitor stops seeing that link until it is "
		         "changed to the new one:",
		         preview.pages_linking_old_address);
		add_list("publish-not-listed", "Images that will not show yet:", preview.not_listed);

		if(!preview.tray_photos.empty())
		{
			ui::add_paragraph(details, "New photos going on the site:", "publish-list-lead")
			  ->setId("publish-photos-lead");
			auto* const list = details->addNew<Wt::WContainerWidget>();
			list->setHtmlTagName("ul");
			list->setId("publish-photos");
			list->setStyleClass("publish-photos");
			list->setAttributeValue("aria-labelledby", "publish-photos-lead");
			for(const auto& photo: preview.tray_photos)
			{
				auto* const item = list->addNew<Wt::WContainerWidget>();
				item->setHtmlTagName("li");
				// Through /unlisted/tray/, which serves only someone who
				// may see the tray: the photo is not public until this
				// press publishes it.
				auto* const img =
				  item->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, "/unlisted/tray/" + photo.file},
				                           Wt::WString::fromUTF8(photo.decorative ? std::string{} : photo.alt_text));
				img->setStyleClass("publish-photo");
				img->setAttributeValue("width", "88");
				img->setAttributeValue("height", "88");
				// The words going on the site with it, as visible text: an
				// alt attribute is read by nobody who can see the picture.
				auto* const words = item->addNew<Wt::WContainerWidget>();
				words->setStyleClass("publish-photo-words");
				ui::add_paragraph(words, photo.decorative ? std::string{"Decorative"} : "Alt text: " + photo.alt_text);
				if(!text::is_blank(photo.credit))
				{
					ui::add_paragraph(words, "Credit: " + photo.credit);
				}
			}
		}
	}
} // namespace admin
