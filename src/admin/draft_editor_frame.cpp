#include "admin/draft_editor_frame.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WDateTime.h>
#include <Wt/WEnvironment.h>
#include <Wt/WImage.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <stdexcept>
#include <utility>

#include "admin/admin_routes.hpp"
#include "admin/draft_checks.hpp"
#include "attendance/team_clock.hpp"
#include "build_version.hpp"
#include "auth/user_db.hpp"
#include "text.hpp"
#include "widgets/date_text.hpp"
#include "widgets/dirty_form.hpp"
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

	void add_state_pill(Wt::WContainerWidget* parent, bool live)
	{
		add_pill(parent, live ? "Live" : "Not on site", live ? "live" : "off");
	}

	std::string unsaved_preview_path(entity_kind kind, long long id)
	{
		screen list = screen::robots;
		switch(kind)
		{
		case entity_kind::robot:
			list = screen::robots;
			break;
		case entity_kind::sponsor:
			list = screen::sponsors;
			break;
		case entity_kind::event:
			list = screen::events;
			break;
		default:
			throw std::invalid_argument("unsaved_preview_path: a page is named by its slug");
		}
		return std::string{path_for(list)} + "/" + std::to_string(id) + "/preview/unsaved";
	}

	std::string unsaved_preview_path(const std::string& page_slug)
	{
		return std::string{path_for(screen::pages)} + "/" + page_slug + "/preview/unsaved";
	}

	std::string stale_draft_sentence(bool draft_still_there, bool from_copy, bool copy_had_draft)
	{
		if(from_copy)
		{
			const std::string what = !copy_had_draft ? (draft_still_there ? "A draft was saved"
			                                                              : "It was published, unpublished or reverted")
			                                         : std::string{"The draft was "} +
			                                             (draft_still_there ? "saved again" : "discarded");
			return what + " after you made these changes. Your changes are still here; copy anything you need, then "
			              "use Discard them to start again from what is saved now.";
		}
		return std::string{"Someone else "} + (draft_still_there ? "saved" : "discarded") +
		       " this draft since you opened it. Your changes are still here; copy anything you need, then reload.";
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

	working_form::working_form():
	  m_store{this, "workingStore"}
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

	draft_editor_frame::draft_editor_frame(working_form*         form,
	                                       std::string           form_id,
	                                       frame_words           words,
	                                       ui::modal_dialog&     confirm_dialog,
	                                       const render_context& ctx,
	                                       working_hooks         hooks):
	  m_form_id{std::move(form_id)},
	  m_words{std::move(words)},
	  m_drafts{&ctx.drafts},
	  m_working{form},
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

	draft_editor_frame::draft_editor_frame(Wt::WContainerWidget* form,
	                                       std::string           form_id,
	                                       frame_words           words,
	                                       ui::modal_dialog&     confirm_dialog,
	                                       const render_context& ctx):
	  m_form_id{std::move(form_id)},
	  m_words{std::move(words)},
	  m_dialog{confirm_dialog},
	  m_users{ctx.users},
	  m_session{ctx.session},
	  m_formats{ctx.formats}
	{
		// The form form_dirty.js watches: typing anywhere inside marks it
		// dirty, and the bar's controls follow the mark.
		ui::track_dirty(form, m_form_id);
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
			        (m_working != nullptr ? "Submit for review" : "Save draft") + " replaces it.";
		}
		else
		{
			const auto who  = state.draft->saved_by == m_session.user_id ? std::string{"you"}
			                                                             : auth::display_name_for(m_users, state.draft->saved_by);
			const auto when = ui::short_when(state.draft->saved_at, m_formats, attendance::team_zone().value_or(nullptr));
			words           = "Draft — " + who + " saved this " + when + ". " +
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
			             "The " + kind + " has changed since this draft was started. Publishing the draft replaces the "
			               "current " + kind + ".",
			             "editor-draft-banner-text")
			  ->setId("draft-banner-older");
		}

		auto* const preview = banner->addNew<Wt::WAnchor>(ui::page_link(state.preview_path));
		preview->setId("draft-banner-preview");
		ui::add_text(preview, "Preview the draft");
	}

	void draft_editor_frame::add_unsaved_note(Wt::WContainerWidget* parent,
	                                          const frame_state&    state,
	                                          std::function<void()> on_discard)
	{
		if(!state.unsaved_from.has_value())
		{
			return;
		}
		auto* const note = parent->addNew<Wt::WContainerWidget>();
		note->setId("unsaved-note");
		note->setStyleClass("editor-unsaved-note");
		const auto when = ui::short_when(*state.unsaved_from, m_formats, attendance::team_zone().value_or(nullptr));
		if(m_working != nullptr)
		{
			// The working copy: what it holds is in the form already, and
			// Discard my changes… is the bar's.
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
			return;
		}
		ui::add_paragraph(note,
		                  state.unsaved_unreadable
		                    ? "You have unsaved changes from " + when + ", but they could not be read."
		                    : "You have unsaved changes from " + when + ". They're not in the draft yet.",
		                  "editor-unsaved-note-text")
		  ->setId("unsaved-note-text");
		if(state.unsaved_photo_removed && !state.unsaved_unreadable)
		{
			ui::add_paragraph(note, "A photo in your unsaved changes was removed from the site.")
			  ->setId("unsaved-note-photo");
		}

		auto* const actions = note->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("admin-actions");
		auto* const discard = ui::add_button(actions, "Discard them", ui::button_kind::destructive, "discard-unsaved");
		discard->clicked().connect(
		  [this, on_discard = std::move(on_discard)]
		  {
			  ask({.title         = "Discard unsaved changes",
			       .question      = "Discard your unsaved changes? The draft is not affected.",
			       .confirm_label = "Discard them",
			       .confirm_id    = "discard-unsaved-confirm",
			       .action        = on_discard});
		  });
	}

	Wt::WContainerWidget* draft_editor_frame::add_confirm_host(Wt::WContainerWidget* parent)
	{
		auto* const host = parent->addNew<Wt::WContainerWidget>();
		host->setId("editor-confirm-host");
		m_confirm_host = host;
		return host;
	}

	void draft_editor_frame::add_bar(Wt::WContainerWidget*    parent,
	                                 const frame_state&       state,
	                                 std::function<void()>    on_save,
	                                 std::function<void()>    on_publish,
	                                 std::function<void(int)> on_discard,
	                                 std::function<void()>    on_preview,
	                                 std::function<void()>    on_discard_mine)
	{
		m_just_saved   = state.just_saved;
		m_save         = nullptr;
		m_publish      = nullptr;
		m_discard_mine = nullptr;
		if(m_working != nullptr)
		{
			add_working_bar(parent, state, std::move(on_save), std::move(on_publish), std::move(on_discard),
			                std::move(on_preview), std::move(on_discard_mine));
			return;
		}

		// Fixed to the bottom of the viewport while the form is on screen
		// (_editor_bar.scss; the task page's save bar is the precedent):
		// the status on the left, the actions on the right.
		auto* const bar = parent->addNew<Wt::WContainerWidget>();
		bar->setId("editor-bar");
		bar->setStyleClass("editor-bar");

		// The status, and every label below, are the server's words for
		// a clean form; form_dirty.js swaps in the dirty ones while the
		// form holds unsaved typing. Without JavaScript the clean words
		// stay, Save draft is always enabled and Publish reads "Publish…".
		std::string clean_status = "No unsaved changes";
		const auto  zone         = attendance::team_zone().value_or(nullptr);
		if(state.just_saved && state.draft.has_value())
		{
			clean_status = "Saved by you, " + ui::short_when(state.draft->saved_at, m_formats, zone);
		}
		else if(state.just_published)
		{
			clean_status = "Published by you, " + ui::short_when(Wt::WDateTime::currentDateTime(), m_formats, zone);
		}
		auto* const status = ui::add_text(bar, clean_status, "editor-bar-status");
		status->setId("editor-bar-status");
		ui::follow_dirty_label(status, m_form_id, "Unsaved changes", clean_status);
		// Where focus goes when the button holding it is disabled.
		status->setAttributeValue("tabindex", "-1");

		auto* const actions = bar->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("editor-bar-actions");

		if(state.draft.has_value())
		{
			auto* const discard = ui::add_button(actions, "Discard draft…", ui::button_kind::destructive, "discard-draft");
			// What the question asks about is the draft as this bar showed
			// it: one saved again before the confirm is kept.
			const int version = state.draft->version;
			discard->clicked().connect(
			  [this, version, on_discard = std::move(on_discard)]
			  {
				  ask({.title         = "Discard draft",
				       .question      = "Discard this draft? The live " + m_words.kind_noun + " is not affected.",
				       .confirm_label = "Discard draft",
				       .confirm_id    = "discard-draft-confirm",
				       .action        = [on_discard, version] { on_discard(version); }});
			  });
		}

		// A button, not a link (preview-unsaved spec): the press asks the
		// server whether the form holds anything unsaved, keeps it as this
		// person's copy when it does, and opens the preview of that or of
		// the draft. Without JavaScript it is a submit, so the server sees
		// the typing then too. The banner's "Preview the draft" is the link
		// that opens the draft in a new tab.
		auto* const preview = ui::add_button(actions, "Preview", ui::button_kind::secondary, "preview-draft");
		preview->clicked().connect(std::move(on_preview));

		// The one action a drafter's screen is for; a coach's is Publish.
		auto* const save = ui::add_button(actions, "Save draft",
		                                  state.publisher ? ui::button_kind::secondary : ui::button_kind::primary,
		                                  "save-draft");
		m_save = save;
		ui::follow_dirty(save, m_form_id, "Save draft", "editor-bar-status", state.just_saved);
		save->clicked().connect(std::move(on_save));

		if(!state.publisher)
		{
			return;
		}
		// Publish's label says what it does (drafts spec §7): "Publish
		// draft…" with a draft, "Save & publish…" with unsaved typing,
		// a disabled "Published ✓" right after publishing, and a disabled
		// "Publish…" with nothing new. The server renders "Publish…"
		// enabled, which is what a browser without JavaScript keeps: the
		// press then saves anything typed before it asks.
		auto* const publish = ui::add_button(actions, "Publish…", ui::button_kind::primary, m_words.publish_id);
		m_publish = publish;
		publish->addStyleClass("editor-bar-publish");
		ui::follow_dirty_label(publish, m_form_id, "Save & publish…",
		                       state.just_published      ? "Published ✓"
		                       : state.draft.has_value() ? "Publish draft…"
		                                                 : "Publish…");
		// Not on the site, with no draft, it can still be published as it
		// stands: that is how an Unpublish is undone.
		const bool publishable = state.draft.has_value() || !state.live;
		ui::disable_when_clean(publish, "editor-bar-status", !(publishable && !state.just_published));
		publish->clicked().connect(std::move(on_publish));
	}

	void draft_editor_frame::add_working_bar(Wt::WContainerWidget*    parent,
	                                         const frame_state&       state,
	                                         std::function<void()>    on_save,
	                                         std::function<void()>    on_publish,
	                                         std::function<void(int)> on_discard,
	                                         std::function<void()>    on_preview,
	                                         std::function<void()>    on_discard_mine)
	{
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
		auto* const retry = ui::add_button(status_box, "Try again", ui::button_kind::secondary, "working-retry",
		                                   ui::button_size::small);
		retry->setAttributeValue("data-working-retry", m_form_id);
		retry->setAttributeValue("hidden", "hidden");

		auto* const actions = bar->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("editor-bar-actions");

		// This person's copy: shown while one is stored, the store answering
		// whether it is.
		auto* const mine = ui::add_button(actions, "Discard my changes…", ui::button_kind::destructive, "discard-mine");
		m_discard_mine   = mine;
		mine->setHidden(!state.has_copy);
		mine->clicked().connect(
		  [this, on_discard_mine = std::move(on_discard_mine), draft = state.draft.has_value()]
		  {
			  ask({.title         = "Discard your changes",
			       .question      = "Discard your changes? " +
			                   (draft ? std::string{"The draft is not affected."}
			                          : "The live " + m_words.kind_noun + " is not affected."),
			       .confirm_label = "Discard my changes",
			       .confirm_id    = "discard-mine-confirm",
			       .action        = on_discard_mine});
		  });

		if(state.draft.has_value())
		{
			auto* const discard = ui::add_button(actions, "Discard draft…", ui::button_kind::destructive, "discard-draft");
			const int   version = state.draft->version;
			discard->clicked().connect(
			  [this, version, on_discard = std::move(on_discard)]
			  {
				  ask({.title         = "Discard draft",
				       .question      = "Discard this draft? The live " + m_words.kind_noun + " is not affected.",
				       .confirm_label = "Discard draft",
				       .confirm_id    = "discard-draft-confirm",
				       .action        = [on_discard, version] { on_discard(version); }});
			  });
		}

		auto* const preview = ui::add_button(actions, "Preview", ui::button_kind::secondary, "preview-draft");
		preview->clicked().connect(std::move(on_preview));

		// The one action a drafter's screen is for; a coach's is Publish.
		auto* const save = ui::add_button(actions, "Submit for review",
		                                  state.publisher ? ui::button_kind::secondary : ui::button_kind::primary,
		                                  "save-draft");
		m_save = save;
		save->clicked().connect(std::move(on_save));

		if(!state.publisher)
		{
			return;
		}
		// With a copy it publishes the copy; with a draft, the draft; Not on
		// the site with neither, the item as it stands (how an Unpublish is
		// undone). The press says when there is nothing new.
		auto* const publish = ui::add_button(actions, state.draft.has_value() ? "Publish draft…" : "Publish…",
		                                     ui::button_kind::primary, m_words.publish_id);
		m_publish = publish;
		publish->addStyleClass("editor-bar-publish");
		publish->clicked().connect(std::move(on_publish));
	}

	void draft_editor_frame::add_this_block(Wt::WContainerWidget* parent,
	                                        const frame_state&    state,
	                                        std::function<void()> on_unpublish,
	                                        std::function<void()> on_delete,
	                                        std::string           unpublish_question,
	                                        std::string           delete_question)
	{
		const auto& kind = m_words.kind_noun;

		auto* const group = parent->addNew<Wt::WContainerWidget>();
		group->setStyleClass("editor-group editor-group-this-page");
		group->setId(m_words.this_id);
		ui::add_heading(group, "h3", m_words.this_heading);

		auto* const line = group->addNew<Wt::WContainerWidget>();
		line->setHtmlTagName("p");
		line->setStyleClass("editor-page-state");
		add_state_pill(line, state.live);
		ui::add_text(line, state.live ? "This " + kind + " is live on the site." : "This " + kind + " is not on the site.")
		  ->setId(kind + "-state-text");

		if(!state.publisher)
		{
			return;
		}
		auto* const actions = group->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("admin-actions");
		if(state.live)
		{
			// Takes it off the site and keeps it, and its draft, here.
			auto* const unpublish = ui::add_button(actions, "Unpublish…", ui::button_kind::destructive, "unpublish-" + kind);
			unpublish->clicked().connect(
			  [this, on_unpublish = std::move(on_unpublish), question = std::move(unpublish_question)]
			  {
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
		auto* const remove = ui::add_button(actions, m_words.delete_label, ui::button_kind::destructive, "delete-" + kind);
		remove->clicked().connect(
		  [this, on_delete = std::move(on_delete), question = std::move(delete_question)]
		  {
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
		keep->clicked().connect(
		  [this, in_popup]
		  {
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
		auto* const yes = ui::add_button(actions, m_confirm->confirm_label, m_confirm->confirm_kind, m_confirm->confirm_id);
		yes->clicked().connect(
		  [this, in_popup]
		  {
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

	// ── form_dirty.js ─────────────────────────────────────────────────────────

	void draft_editor_frame::mark_clean()
	{
		if(m_working != nullptr)
		{
			// A rebuilt form: nothing typed in it is waiting.
			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->doJavaScript("window.ntrWorkingCopy&&ntrWorkingCopy.reset(" + js_literal(m_form_id) + ");");
			}
			return;
		}
		// After a Save draft the bar was rebuilt reading "Saved ✓"
		// (just_saved); mark_saved says the same of the new button.
		if(m_just_saved)
		{
			ui::mark_saved(m_save.get(), m_form_id);
			return;
		}
		ui::mark_clean(m_form_id);
	}

	void draft_editor_frame::recheck_dirty()
	{
		if(m_working != nullptr)
		{
			store_now(std::nullopt, true);
			return;
		}
		ui::recheck_dirty(m_form_id);
	}

	void draft_editor_frame::mark_dirty()
	{
		if(m_working != nullptr)
		{
			store_now(std::nullopt, true);
			return;
		}
		ui::mark_changed(m_form_id);
	}

	void draft_editor_frame::mark_restored()
	{
		if(m_working != nullptr)
		{
			return;
		}
		ui::mark_restored(m_form_id);
	}

	void draft_editor_frame::leave_for(const std::string& path)
	{
		auto* const app = Wt::WApplication::instance();
		if(app == nullptr)
		{
			return;
		}
		if(m_working == nullptr)
		{
			ui::mark_clean(m_form_id);
		}
		if(app->environment().ajax())
		{
			app->setInternalPath(path, true);
			return;
		}
		// Absolute: bookmarkUrl is relative to this page.
		app->redirect(app->makeAbsoluteUrl(ui::bookmark_url(path)));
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

	std::optional<store_outcome> draft_editor_frame::store_now(std::optional<draft_payload> payload, bool background)
	{
		if(m_working == nullptr || m_drafts == nullptr)
		{
			return std::nullopt;
		}
		const int  seq = std::exchange(m_store_seq, 0);
		const auto say = [this, background](const std::string& message)
		{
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
		if(!m_hooks.may_store())
		{
			return std::nullopt;
		}
		const auto typed = payload.has_value() ? std::move(*payload) : m_hooks.payload();
		auto result =
		  m_drafts->store_working(m_hooks.owner, m_hooks.kind, m_hooks.id, typed, m_store_base, m_copy_version);
		switch(result.outcome)
		{
		case store_outcome::stored:
		case store_outcome::unchanged:
			m_copy_version = result.copy_version;
			m_last_stored  = m_copy_version != 0 ? typed : m_store_base;
			break;
		case store_outcome::ended:
			m_copy_version = 0;
			m_last_stored  = m_store_base;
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
				const auto had = image_keys_of(unsaved_copy{.kind = m_hooks.kind, .payload = m_last_stored});
				const auto now = image_keys_of(*stored);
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
			// the typing kept.
			m_hooks.rebuilt();
			m_hooks.report("A photo in your changes was removed from the site, so it was taken out here too.");
			return again.outcome;
		}
		}
		show_discard_mine();
		tell_browser(seq, result.outcome);
		return result.outcome;
	}

	void draft_editor_frame::store_from_browser(int seq)
	{
		m_store_seq = seq;
		store_now(std::nullopt, true);
		m_store_seq = 0;
	}

	void draft_editor_frame::tell_browser(int seq, store_outcome outcome)
	{
		if(auto* const app = Wt::WApplication::instance(); app != nullptr)
		{
			app->doJavaScript("window.ntrWorkingCopy&&ntrWorkingCopy.result(" + js_literal(m_form_id) + "," +
			                  std::to_string(seq) + ",'" + std::string{browser_word(outcome)} + "');");
		}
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

	void add_publish_details(Wt::WContainerWidget* host, const publish_preview& preview)
	{
		auto* const details = host->addNew<Wt::WContainerWidget>();
		details->setId("publish-details");
		details->setStyleClass("publish-details");

		ui::add_paragraph(details, preview.summary, "publish-summary")->setId("publish-summary");

		// A list under a lead sentence, each a <ul> a screen reader
		// counts; plain text, because every entry is typed text.
		const auto add_list = [details](const std::string& id, const std::string& lead,
		                                const std::vector<std::string>& entries)
		{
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
			ui::add_paragraph(details, "New photos going on the site:", "publish-list-lead")->setId("publish-photos-lead");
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
				auto* const img = item->addNew<Wt::WImage>(
				  Wt::WLink{Wt::LinkType::Url, "/unlisted/tray/" + photo.file},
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
