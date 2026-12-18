#include "comment_thread.hpp"

#include <Wt/WAnchor.h>
#include <Wt/Core/observing_ptr.hpp>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <cstdio>
#include <format>
#include <fstream>
#include <system_error>
#include <utility>

#include "media/file_types.hpp"
#include "media/request_limit.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/icons.hpp"
#include "widgets/upload_send.hpp"
#include "media/upload_guard.hpp"
#include "tasks/activity_feed.hpp"
#include "tasks/attachment_guard.hpp"
#include "tasks/attachment_limits.hpp"
#include "tasks/board_roster.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/external_links.hpp"
#include "widgets/focus.hpp"
#include "widgets/md_editor.hpp"
#include "widgets/page_link.hpp"
#include "tasks/review_link.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		// Names the rule a refusal broke — "a refused upload explains which
		// rule it broke" is one of this task's own requirements, not merely
		// a nicety. A refusal the site's image pipeline wrote keeps its own
		// sentence (the SVG cleaner's rule, an image over 40 MB, a photo
		// still over 8 MB after resizing), so an image attachment is refused
		// in the words /admin/media uses. `limit_mb` is the board's limit
		// the upload was checked against.
		std::string board_limit_sentence(std::size_t limit_mb)
		{
			return "This file is larger than the board's limit of " + std::to_string(limit_mb) + " MB.";
		}

		std::string attachment_error_message(const attachment_error& error, std::size_t limit_mb)
		{
			if(!error.sentence.empty())
			{
				return error.sentence;
			}
			switch(error.why)
			{
			case attachment_error::empty:
				return "That file is empty. Nothing was attached.";
			case attachment_error::too_large:
				return board_limit_sentence(limit_mb);
			case attachment_error::not_an_image:
				return "That file's name says it is an image (" + media::kind_list(media::image_file_kinds, " or ") +
				       "), but its contents are not one. Nothing was attached.";
			case attachment_error::disallowed_type:
				return "That file's type isn't on the allow-list for task attachments (" +
				       media::kind_list(media::file_kinds, ", ") + ", " + media::kind_list(media::image_file_kinds, ", ") +
				       "). Nothing was attached.";
			case attachment_error::bad_name:
				return "That file's name has no usable extension, so its type can't be determined. Nothing was "
				       "attached.";
			case attachment_error::image_refused:
				break;
			}
			return "That file could not be attached.";
		}

		// The board's limit right now: Board settings' value, held to what
		// this server can receive (attachment_limits.hpp). Read at each
		// upload and each build, never kept.
		std::size_t board_limit_mb(task_db& db)
		{
			return effective_attachment_limit_mb(db.settings().max_attachment_mb);
		}
	} // namespace

	namespace
	{
		// The refusals of a press by an account that no longer holds
		// use_task_board (may_use_board).
		constexpr const char* no_board_post =
		  "You no longer have access to the task board, so the comment was not posted.";
		constexpr const char* no_board_edit =
		  "You no longer have access to the task board, so your change was not saved.";
		constexpr const char* no_board_delete =
		  "You no longer have access to the task board, so the comment was not deleted.";
		constexpr const char* no_board_attach =
		  "You no longer have access to the task board, so nothing was attached.";
	} // namespace

	bool comment_thread::may_use_board() const
	{
		return auth::can(m_viewer_capabilities, auth::capability::use_task_board);
	}

	comment_thread::comment_thread(task_db& db, long long task_id, auth::capability_set viewer_capabilities,
	                               ui::actor_check check, long long viewer_id, auth::user_db& users,
	                               std::filesystem::path media_dir, std::string site_url,
	                               display::date_format formats, const std::chrono::time_zone* zone,
	                               ui::own_links own, ui::confirm_popup* confirm):
	  m_db{db},
	  m_task_id{task_id},
	  m_viewer_capabilities{viewer_capabilities},
	  m_check{std::move(check)},
	  m_viewer_id{viewer_id},
	  m_users{users},
	  m_media_dir{std::move(media_dir)},
	  m_site_url{std::move(site_url)},
	  m_own_links{own},
	  m_formats{formats},
	  m_zone{zone},
	  m_confirm{confirm}
	{
		// Not a <section> of its own: it sits inside the task page's
		// "Activity" section, under that heading.
		setStyleClass("comment-thread activity-feed");

		rebuild();
	}

	void comment_thread::refresh()
	{
		// What is typed in an open edit survives the redraw, the way the
		// box's text does by not being redrawn at all.
		if(m_editing_id.has_value() && m_edit_input != nullptr && !m_pending_edit_body.has_value())
		{
			m_pending_edit_body = m_edit_input->text().toUTF8();
		}
		rebuild_feed();
	}

	bool comment_thread::has_draft() const
	{
		if(m_body_input != nullptr && !text::is_blank(m_body_input->text().toUTF8()))
		{
			return true;
		}
		if(m_editing_id.has_value() && m_edit_input != nullptr && m_edit_input->text().toUTF8() != m_edit_stored_body)
		{
			return true;
		}
		return m_file_chosen;
	}

	void comment_thread::prefill(const std::string& text)
	{
		if(m_body_input == nullptr)
		{
			return;
		}
		// Written before the page is first drawn, so it is the box's value
		// as it arrives: no typing, and the box is data-dirty-ignore anyway.
		m_body_input->setText(Wt::WString::fromUTF8(text));
		m_prefilled = true;
		// A page load, never a rebuild under the focus: Wt's own focus is
		// the right one here (ui::focus_in_place is for a rebuilt control).
		m_body_input->setFocus(true);
	}

	std::string comment_thread::body_for_test() const
	{
		return m_body_input != nullptr ? m_body_input->text().toUTF8() : std::string{};
	}

	void comment_thread::set_body_for_test(const std::string& body)
	{
		if(m_body_input != nullptr)
		{
			m_body_input->setText(Wt::WString::fromUTF8(body));
		}
	}

	void comment_thread::open_edit_for_test(long long comment_id)
	{
		m_editing_id = comment_id;
		m_pending_edit_body.reset();
		m_pending_edit_error.reset();
		rebuild_feed();
	}

	void comment_thread::set_edit_body_for_test(const std::string& body)
	{
		if(m_edit_input != nullptr)
		{
			m_edit_input->setText(Wt::WString::fromUTF8(body));
		}
	}

	void comment_thread::perform_edit_for_test(long long comment_id, const std::string& body,
	                                           std::optional<int> expected_version)
	{
		// No version supplied: mimics an edit form that was just opened
		// against today's data, matching every existing caller of this
		// seam. A caller exercising the stale path supplies the version
		// an ALREADY-OPEN form would still be holding, exactly as
		// build_edit_form's save button does with expected_version.
		perform_edit(comment_id, body,
		             expected_version.value_or(find_comment(comment_id).value_or(comment_entry{}).version));
	}

	void comment_thread::perform_delete_for_test(long long comment_id)
	{
		perform_delete(comment_id);
	}

	std::optional<comment_entry> comment_thread::find_comment(long long comment_id)
	{
		for(auto& c: m_db.comments_for(m_task_id))
		{
			if(c.id == comment_id)
			{
				return c;
			}
		}
		return std::nullopt;
	}

	bool comment_thread::may_moderate(long long author_id) const
	{
		return author_id == m_viewer_id || auth::can(m_viewer_capabilities, auth::capability::manage_tasks);
	}

	std::string comment_thread::resolve_name(long long user_id) const
	{
		// One spelling of "this id no longer resolves", shared with every other
		// screen that renders an actor. See auth::display_name_for.
		return auth::display_name_for(m_users, user_id);
	}

	std::string comment_thread::mentioned_names(const std::vector<long long>& ids) const
	{
		std::string out;
		for(const auto id: ids)
		{
			if(!out.empty())
			{
				out += ", ";
			}
			out += resolve_name(id);
		}
		return out;
	}

	std::string comment_thread::time_text(const Wt::WDateTime& at) const
	{
		return activity_time(at, m_formats, m_zone, current_year(m_zone));
	}

	void comment_thread::rebuild()
	{
		clear();
		m_feed              = nullptr;
		m_edit_input        = nullptr;
		m_body_input        = nullptr;
		m_attachment_error  = nullptr;
		m_attachment_upload = nullptr;
		m_file_chosen       = false;
		m_summary           = add_error_summary(this, "comment-thread-summary");

		// Read fresh on every rebuild, never cached from construction: this
		// widget outlives the request that built it, and a task archived by
		// someone else between two rebuilds must not keep offering controls
		// the data layer would refuse.
		const auto task = m_db.find_task(m_task_id);
		m_archived      = task.has_value() && task->is_archived;
		m_review        = task.has_value() && task->review.has_value();

		rebuild_feed();

		// No comment box on an archived task. The list above still renders
		// in full — frozen is not hidden; the conversation is exactly what
		// someone reading an archived task most needs.
		if(m_archived)
		{
			auto* const frozen = addNew<Wt::WText>();
			frozen->setInline(false);
			frozen->setHtmlTagName("p");
			frozen->setId("comment-thread-archived-notice");
			frozen->setStyleClass("field-help");
			ui::set_plain_text(frozen, "This task is archived. Its comments and attachments are read-only.");
			return;
		}

		build_post_form();
	}

	void comment_thread::rebuild_feed()
	{
		// A refusal said by the thread's summary is about the press before
		// this redraw; one that is still true is said again after it.
		if(m_summary != nullptr)
		{
			m_summary->hide();
		}
		// A NEW container each time, not the old one cleared: a subtree under
		// a new element goes to the browser as one piece of HTML.
		m_edit_input = nullptr;
		if(m_feed != nullptr)
		{
			removeWidget(m_feed);
		}
		m_feed = insertWidget(0, std::make_unique<Wt::WContainerWidget>());
		m_feed->setStyleClass("activity-feed-list");

		const auto events      = m_db.events_for(m_task_id);
		const auto comments    = m_db.comments_for(m_task_id);
		const auto attachments = m_db.attachments_for(m_task_id);
		const auto items       = build_activity(events, comments, attachments);

		if(items.empty())
		{
			ui::add_paragraph(m_feed, "No activity yet.", "activity-empty")->setId("activity-list");
			return;
		}

		// Resolved once per draw: every type change shares today's names.
		std::map<long long, std::string> type_names;
		for(const auto& t: m_db.list_types())
		{
			type_names.emplace(t.id, t.name);
		}

		auto* const list = m_feed->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ol");
		list->setId("activity-list");
		list->setStyleClass("activity-list");

		for(const auto& item: items)
		{
			auto* const li = list->addNew<Wt::WContainerWidget>();
			li->setHtmlTagName("li");
			switch(item.kind)
			{
			case activity_item::event:
				li->setId("event-" + std::to_string(events[item.index].id));
				li->setStyleClass("activity-item activity-event");
				build_event_row(li, events[item.index], type_names);
				break;
			case activity_item::comment:
				li->setId("comment-" + std::to_string(comments[item.index].id));
				li->setStyleClass("activity-item activity-comment");
				build_comment_row(li, comments[item.index]);
				break;
			case activity_item::attachment:
				li->setId("attachment-" + std::to_string(attachments[item.index].id));
				li->setStyleClass("activity-item activity-attachment");
				build_attachment_row(li, attachments[item.index]);
				break;
			}
		}
	}

	Wt::WWidget* comment_thread::rebuild_focusing(const std::string& widget_id, bool whole)
	{
		if(whole)
		{
			rebuild();
		}
		else
		{
			rebuild_feed();
		}
		auto* target = findById(widget_id);
		if(target == nullptr)
		{
			target = findById("activity-list");
		}
		if(target == nullptr)
		{
			return nullptr;
		}
		if(dynamic_cast<Wt::WFormWidget*>(target) == nullptr)
		{
			target->setTabIndex(-1);
		}
		target->setFocus(true);
		return target;
	}

	void comment_thread::build_byline(Wt::WContainerWidget* item, long long actor_id, const std::string& what,
	                                  const Wt::WDateTime& at, long long linked_task)
	{
		auto* const line = item->addNew<Wt::WContainerWidget>();
		line->setHtmlTagName("p");
		line->setStyleClass("activity-byline");
		// Plain before text, always (ui::add_tagged): a display name is
		// person-typed, and so is a title inside `what`.
		ui::add_tagged(line, "strong", activity_actor(actor_id, [this](long long id) { return resolve_name(id); }),
		               "activity-who");
		if(linked_task != 0)
		{
			ui::add_text(line, " " + what + " ");
			const auto  label = "#" + std::to_string(linked_task);
			auto* const link  = line->addNew<Wt::WAnchor>(ui::page_link(task_path(linked_task)));
			link->setStyleClass("activity-task-link");
			if(m_own_links == ui::own_links::new_tab)
			{
				ui::mark_new_tab(link, label);
			}
			else
			{
				ui::set_plain_text(link, label);
			}
			ui::add_text(line, " \xC2\xB7 ");
		}
		else
		{
			ui::add_text(line, (what.empty() ? std::string{} : " " + what) + " \xC2\xB7 ");
		}
		auto* const when = ui::add_tagged(line, "time", time_text(at), "activity-when");
		if(at.isValid())
		{
			when->setAttributeValue("datetime", at.toString("yyyy-MM-ddThh:mm:ss").toUTF8() + "Z");
		}
	}

	void comment_thread::build_event_row(Wt::WContainerWidget* item, const task_event_entry& e,
	                                     const std::map<long long, std::string>& type_names)
	{
		const auto type_name = [&type_names](long long id) -> std::string {
			if(id == 0)
			{
				return "No type";
			}
			const auto found = type_names.find(id);
			return found == type_names.end() ? std::string{"a deleted type"} : found->second;
		};
		// A copy names its source as a link: "copied this from #12".
		if(const auto from = copied_from_of(e); from != 0)
		{
			build_byline(item, e.actor_id, "copied this from", e.occurred_at, from);
			return;
		}
		build_byline(
		  item, e.actor_id,
		  describe_event(e, [this](long long id) { return resolve_name(id); }, m_formats, type_name), e.occurred_at);
	}

	void comment_thread::build_comment_row(Wt::WContainerWidget* item, const comment_entry& c)
	{
		build_byline(item, c.author_id, {}, c.created_at);

		if(c.is_deleted)
		{
			ui::add_block(item, "Comment deleted", "comment-body comment-deleted");
			return; // no body, no Mentioned line, no Edit/Delete
		}

		if(m_editing_id.has_value() && *m_editing_id == c.id)
		{
			build_edit_form(item, c);
			return;
		}

		auto* const body = item->addNew<Wt::WText>();
		body->setInline(false);
		body->setStyleClass("comment-body");
		// XHTML here is the deliberate exception, exactly as
		// task_editor.cpp's update_preview() documents: the content comes
		// from content::markdown_to_html, which runs cmark WITHOUT
		// CMARK_OPT_UNSAFE, so raw HTML and dangerous link schemes are
		// already stripped before this line ever runs. Format is still set
		// BEFORE setText — the one ordering rule applies to every WText
		// here, not only the Plain ones.
		body->setTextFormat(Wt::TextFormat::XHTML);
		body->setText(ui::render_markdown(c.body, m_site_url, m_own_links));

		if(!c.mentioned_ids.empty())
		{
			// Its ABSENCE, not its content, is what tells the author a
			// typo'd mention resolved to nobody — never render an empty
			// one.
			ui::add_paragraph(item, "Mentioned: " + mentioned_names(c.mentioned_ids), "comment-mentions");
		}

		// The freeze outranks moderation authority: an archived task's
		// comments do not change, not even for the coach who wrote them.
		if(m_archived || !may_moderate(c.author_id))
		{
			return;
		}

		if(m_confirming_delete_id.has_value() && *m_confirming_delete_id == c.id)
		{
			build_delete_confirm(item, c);
			return;
		}

		// Small and quiet, below the comment: the comment is what the item
		// is about. Delete is the danger style, at the far end.
		auto* const actions = item->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("comment-actions");

		const long long comment_id = c.id;
		auto* const     edit_btn   = ui::add_button(actions, "Edit", ui::button_kind::secondary,
		                                            "comment-edit-" + std::to_string(c.id), ui::button_size::small);
		edit_btn->addStyleClass("activity-action");
		edit_btn->clicked().connect([this, comment_id] {
			m_editing_id = comment_id;
			m_confirming_delete_id.reset();
			// A fresh open, not a reopen after a refusal: nothing pending
			// should carry in from editing some OTHER comment.
			m_pending_edit_body.reset();
			m_pending_edit_error.reset();
			rebuild_focusing("comment-edit-input-" + std::to_string(comment_id), false);
		});

		auto* const delete_btn = ui::add_button(actions, "Delete", ui::button_kind::destructive,
		                                        "comment-delete-" + std::to_string(c.id), ui::button_size::small);
		delete_btn->addStyleClass("activity-action activity-delete");
		delete_btn->clicked().connect([this, comment_id, delete_btn] { ask_delete(comment_id, *delete_btn); });
	}

	namespace
	{
		// Delete's question, popup and in place alike: the actions are the
		// caller's.
		ui::confirmation delete_question(long long comment_id)
		{
			return ui::confirmation{
			  .question     = "Delete this comment?",
			  .explanation  = "Its text is removed for everyone, and \xE2\x80\x9C"
			                  "Comment deleted\xE2\x80\x9D stays in its place.",
			  .safe_label   = "Cancel",
			  .action_label = "Delete comment",
			  .action_kind  = ui::button_kind::destructive,
			  .id           = "comment-delete-confirm-" + std::to_string(comment_id),
			  .must_type    = std::nullopt,
			  .on_confirm   = {},
			  .on_cancel    = {},
			  .details      = {},
			};
		}
	} // namespace

	void comment_thread::ask_delete(long long comment_id, const Wt::WWidget& opener)
	{
		auto* const app = Wt::WApplication::instance();
		if(m_confirm == nullptr || app == nullptr || !app->environment().ajax())
		{
			// In place, where the list is redrawn with the question under the
			// comment (build_delete_confirm), its Cancel focused.
			m_confirming_delete_id = comment_id;
			rebuild_focusing("comment-delete-confirm-" + std::to_string(comment_id) + "-safe", false);
			return;
		}
		// Watched, not captured raw: the popup is the screen's and outlives a
		// quick look's editor.
		Wt::Core::observing_ptr<comment_thread> self{this};
		auto                                    question = delete_question(comment_id);
		question.on_confirm                              = [self, comment_id](const std::string&) {
      if(!self)
      {
        return;
      }
      // The Delete it was asked from is redrawn away: the question's
      // close sends focus to the comment's item instead. Watched again
      // after the delete: its settled() may have rebuilt the quick look
      // that held this thread.
      auto* const target = self->perform_delete(comment_id);
      if(self && target != nullptr && self->m_confirm != nullptr)
      {
        self->m_confirm->return_focus_to(*target);
      }
		};
		m_confirm->ask(std::move(question), opener);
	}

	void comment_thread::build_delete_confirm(Wt::WContainerWidget* item, const comment_entry& c)
	{
		// In place, without JavaScript (or with no popup to ask in): the same
		// question, words and ids as the popup, right under the comment.
		const long long comment_id = c.id;
		auto            question   = delete_question(comment_id);
		question.on_confirm        = [this, comment_id](const std::string&) { perform_delete(comment_id); };
		question.on_cancel         = [this, comment_id] {
      m_confirming_delete_id.reset();
      rebuild_focusing("comment-delete-" + std::to_string(comment_id), false);
		};
		ui::add_inline_confirmation(item, std::move(question))->addStyleClass("comment-delete-confirm");
	}

	void comment_thread::build_edit_form(Wt::WContainerWidget* item, const comment_entry& c)
	{
		// Its own form for form_dirty.js, inside the task page's (closer, so
		// typing here marks this one alone): Save edit follows it. Not
		// "comment-edit-<id>", which is the Edit button this form replaces
		// and which cancel_edit focuses again.
		const auto  form_id = "comment-edit-form-" + std::to_string(c.id);
		auto* const form    = item->addNew<Wt::WContainerWidget>();
		ui::track_dirty(form, form_id);

		const auto  input_id = "comment-edit-input-" + std::to_string(c.id);
		auto        field = add_form_field(form, input_id, "Edit comment", std::make_unique<Wt::WTextArea>(), false);
		auto* const input = dynamic_cast<Wt::WTextArea*>(field.control);
		m_edit_input      = input;
		ui::add_md_editor(input, input_id, m_site_url)->set_own_links(m_own_links);
		input->setAttributeValue("data-mention-roster",
		                         mention_names_json(board_roster(m_users, m_viewer_id), m_viewer_id));
		m_edit_stored_body = c.body;
		// A pending refusal (stale write, or a blank body) re-shows exactly
		// what the member typed rather than reverting to the stored body —
		// see m_pending_edit_body's own comment for why perform_edit leaves
		// this set instead of clearing it. Consumed here, immediately: a
		// later rebuild for an unrelated reason must not keep replaying it.
		input->setText(Wt::WString::fromUTF8(m_pending_edit_body.value_or(c.body)));
		if(m_pending_edit_error.has_value())
		{
			set_field_error(field, *m_pending_edit_error);
		}
		// Re-shown after a refusal, what was typed is still unsaved: the
		// new form starts dirty, so Save edit can be pressed again.
		const bool unsaved = m_pending_edit_body.has_value() && *m_pending_edit_body != c.body;
		m_pending_edit_body.reset();
		m_pending_edit_error.reset();

		// Cancel first and Save edit last, one size (ui::add_form_actions).
		auto* const     actions    = ui::add_form_actions(form);
		const long long comment_id = c.id;
		auto* const     cancel_btn =
		  ui::add_button(actions, "Cancel", ui::button_kind::secondary, "comment-cancel-" + std::to_string(c.id));
		cancel_btn->clicked().connect([this, comment_id] { cancel_edit(comment_id); });
		auto* const save_btn =
		  ui::add_button(actions, "Save edit", ui::button_kind::primary, "comment-save-" + std::to_string(c.id));
		// Disabled while the text is as stored; focus on it then goes to
		// the text (this list has no summary of its own).
		ui::follow_dirty(save_btn, form_id, "Save edit", input_id);
		if(unsaved)
		{
			ui::mark_changed(form_id);
		}
		// c.version is captured HERE, when the form is (re)built showing
		// this comment's CURRENT state -- not re-derived inside
		// perform_edit right before the write. Passing a freshly re-read
		// version at write time (the previous shape) would compare the
		// database against itself and could never detect that someone
		// else edited this comment while the form sat open, which is
		// exactly the ordinary case the stale-write recovery below exists
		// for. Mirrors task_editor's own m_loaded_version, captured once
		// when the editor loads and reused unchanged at save time.
		const int expected_version = c.version;
		save_btn->clicked().connect([this, comment_id, input, expected_version] {
			perform_edit(comment_id, input->text().toUTF8(), expected_version);
		});
	}

	void comment_thread::cancel_edit(long long comment_id)
	{
		m_editing_id.reset();
		m_pending_edit_body.reset();
		m_pending_edit_error.reset();
		rebuild_focusing("comment-edit-" + std::to_string(comment_id), false);
		m_settled.emit();
	}

	void comment_thread::build_attachment_row(Wt::WContainerWidget* item, const attachment_entry& a)
	{
		build_byline(item, a.uploader_id, "attached a file", a.created_at);

		auto* const figure = item->addNew<Wt::WContainerWidget>();
		figure->setHtmlTagName("figure");
		figure->setStyleClass("attachment");

		// "<id>.<kind>" — the URL convention Task 13/14 established
		// (attachment_resource::parse_attachment_kind parses exactly this
		// shape and rejects anything else).
		const std::string url = "/attachment/" + std::to_string(a.id) + "." + a.kind;

		if(a.is_image())
		{
			// A plain <img>, built by hand rather than through Wt::WImage:
			// WImage's own updateDom() writes SOME alt attribute
			// unconditionally regardless of what this code does, which
			// would make "remove the alt attribute" an impossible
			// mutation to express through this call site — the kill this
			// file's tests require would have nothing to kill. Building
			// the tag directly means the setAttributeValue call below is
			// this code's own, sole, observable reason the attribute is
			// ever present.
			auto* const img = figure->addNew<Wt::WContainerWidget>();
			img->setHtmlTagName("img");
			img->setAttributeValue("src", url);
			// alt="" — the correct explicit marker when the uploader
			// supplied none, NEVER a missing attribute: this call runs
			// UNCONDITIONALLY, whether or not a.alt_text is empty. axe's
			// image-alt rule accepts an explicit alt="" as a deliberate
			// statement about an image whose adjacent visible text (the
			// figcaption below) already names it, but flags a genuinely
			// ABSENT attribute outright — see task.hpp's comment on
			// task_attachment_record::alt_text for the rule this honours.
			// Required mutation-check kill: removing this call (not
			// merely emptying a.alt_text) must make "an image with no
			// alt text renders alt=\"\"" fail.
			img->setAttributeValue("alt", Wt::WString::fromUTF8(a.alt_text));
		}
		else
		{
			// A download link, never an <img> for anything attachment_guard
			// did not sniff as an image.
			auto* const link = figure->addNew<Wt::WAnchor>(Wt::WLink{url});
			// Plain BEFORE setText, always: display_name is member-supplied
			// (the client's own filename, base-name only). Constructing
			// WAnchor with a text argument builds its internal WText at
			// XHTML by default before this widget ever gets a say — the
			// two-step form below is the one this file already uses
			// everywhere person-typed text reaches a WText (see
			// build_comment_row's byline above).
			ui::set_plain_text(link, a.display_name);
		}

		auto* const caption = figure->addNew<Wt::WText>();
		caption->setHtmlTagName("figcaption");
		// NOT optional, ever — this is what makes alt="" honest rather
		// than a loophole, and what a member who cannot see the image
		// gets in its place: the file's name and size (who and when are
		// the byline above). Plain before setText: display_name is
		// member-supplied.
		ui::set_plain_text(caption, std::format("{} \u00B7 {}", a.display_name,
		                                        text::human_size(static_cast<std::uintmax_t>(a.byte_size))));

		// Only on the row just added, and only until the next rebuild.
		if(a.id == m_stored_attachment_id && !m_attachment_notice.empty())
		{
			ui::add_paragraph(item, m_attachment_notice)->setStyleClass("attachment-notice");
		}
	}

	void comment_thread::build_attachment_form(Wt::WContainerWidget* parent)
	{
		// Deliberately NOT setHtmlTagName("form"). See build_post_form()
		// just below for the two OTHER, distinct reasons a WContainerWidget
		// tagged "form" is unsafe in this file — Task 16 found and fixed
		// them there too, so all three containers now agree: plain
		// WContainerWidget only.
		// WFileUpload itself renders its OWN <form> wrapper in ajax mode
		// (the element the hidden upload iframe targets — see
		// WFileUpload.C's createDomElement), so an
		// outer <form> here would nest one <form> inside another, which
		// HTML5's parsing algorithm treats as a parse error: a second
		// <form> start tag while a form element pointer is already open is
		// DROPPED outright, not merely de-duplicated — its children still
		// parse, but the tag carrying WFileUpload's own id never becomes a
		// real element at all. That is invisible on this widget's FIRST
		// ever page load, because WFileUpload renders PLAIN (no <form>, no
		// iframe) until env.ajax() is true, and the ajax UPGRADE that
		// follows swaps its markup in via incremental DOM calls
		// (createElement/appendChild), which the "no nested <form>" rule
		// never governs — that rule is the HTML PARSER's, not the DOM
		// API's. It breaks the moment this widget is instead constructed
		// FRESH while already ajax-active and inserted via one bulk
		// innerHTML string, which is exactly what happens on every
		// internal-path navigation to a task (creating one, or opening an
		// existing one from the board) — the ordinary way this page is
		// reached, not an edge case. Confirmed directly: with the outer
		// <form>, every such navigation threw a client-side "Cannot set
		// properties of null (setting 'wtResize')" — WFileUpload's own
		// constructor-time resize hookup, targeting an id that the parser
		// had silently discarded — which aborted that response's script
		// before it could apply later effects, including this editor's own
		// "Saved." status text. media_editor.cpp's build_upload_section()
		// was never at risk of this: its form_host is a plain
		// WContainerWidget, never tagged "form", and /admin/media is always
		// reached via a full page load in this project's own e2e coverage
		// (gotoSettled, never a clicked internal link) — the ajax-active
		// bulk-insert path this bug needs never runs there.
		// "Attach a file", inside the comment box: a fieldset of its own,
		// because it has its own submit and posts nothing typed above it.
		auto* const form = parent->addNew<Wt::WContainerWidget>();
		form->setHtmlTagName("fieldset");
		form->setStyleClass("attachment-form comment-attach");
		ui::add_tagged(form, "legend", "Attach a file");

		m_attachment_error = add_error_summary(form, "attachment-error");

		// What may be attached, and how large: the File field's help, its
		// circled "?" beside the field's label (ui::add_help_button), never a
		// paragraph under the field, and in the control's aria-describedby
		// as every field's help is. The label and the "?" are a row above the
		// control; the "?" is never inside the <label> (a button in a <label>
		// would be what it labels). The label is a <label for>: clicking it
		// opens the chooser, and it is the control's one name.
		const std::string limits = "Images (" + media::kind_list(media::image_file_kinds, " or ") + ") up to " +
		                           media::request_limit_text(media::stated_upload_limit_bytes()) +
		                           ", resized and stripped of camera details. Other files (" +
		                           media::kind_list(media::file_kinds, " or ") + ") up to " +
		                           std::to_string(board_limit_mb(m_db)) + " MB.";
		auto* const file_field = form->addNew<Wt::WContainerWidget>();
		file_field->setStyleClass("field attachment-file-field");
		auto* const file_head = file_field->addNew<Wt::WContainerWidget>();
		file_head->setStyleClass("attachment-file-head");
		auto* const file_label = file_head->addNew<Wt::WContainerWidget>();
		file_label->setHtmlTagName("label");
		file_label->setId("attachment-file-label");
		file_label->addNew<Wt::WText>("File");
		ui::add_help_button(file_head, "attachment-file", "File", limits);

		// WFileUpload is a WWebWidget, not a WFormWidget, so it cannot go
		// through add_form_field's setBuddy() wiring — the same wall
		// media_editor.cpp's build_upload_section() documents at length.
		// Without JavaScript its root is the <input> itself, id
		// "attachment-file", which the label's `for` and the attribute set
		// here reach directly. Under Ajax the root is a <form> holding the
		// real <input> as "inattachment-file": the script below points the
		// label's `for` at it and gives it the description.
		auto* const file_group = file_field->addNew<Wt::WContainerWidget>();
		file_group->setStyleClass("attachment-file-box");
		m_attachment_upload = file_group->addNew<Wt::WFileUpload>();
		m_attachment_upload->setId("attachment-file");
		file_label->setAttributeValue("for", m_attachment_upload->id());
		m_attachment_upload->setAttributeValue("aria-describedby", m_attachment_upload->id() + "-help-text");

		// Below the file it describes: the file is chosen first.
		// NOT required — see attachment_entry::alt_text's comment in
		// task.hpp and this class's own header comment for the rule.
		m_attachment_alt_field =
		  add_form_field(form, "attachment-alt", "Alt text (optional)", std::make_unique<Wt::WLineEdit>(), false);

		// The accessibility exception to this project's "no custom
		// JavaScript" rule — NOT a feature that depends on JavaScript to
		// work (canUpload()/upload() below still degrade to a plain
		// full-page form submit with none). Mirrors media_editor.cpp's
		// build_upload_section(), verbatim in mechanism, for the IDENTICAL
		// widget: under Ajax, WFileUpload wraps a hidden <iframe> that
		// receives the multipart upload's response (built entirely inside
		// the Wt library — see WFileUpload.C's createDomElement), and Wt
		// exposes no signal for "this widget's Ajax markup just landed," so
		// a one-shot query at construction time runs before the upgrade has
		// swapped the iframe in at all. The MutationObserver below watches
		// file_group — the stable <label> wrapper one level up that the
		// upgrade only ever mutates a CHILD of, never replaces itself — and
		// re-queries by id inside patch() rather than trusting a cached
		// reference, for the same reason media_editor.cpp's comment gives
		// in full.
		//
		// NOT the fix for the "Cannot set properties of null (setting
		// 'wtResize')" crash e2e/specs/tasks.spec.ts's populated-board
		// fixture hit on every internal-path navigation to a task — that
		// was a SEPARATE defect (an illegal nested <form>; see
		// build_attachment_form's own opening comment) and is fixed there.
		//
		// Kept as a deliberate judgment call, not a proven requirement:
		// tested WITHOUT this patch (nested-<form> fix alone) and
		// e2e/specs/tasks.spec.ts's task-editor axe scan passed regardless
		// — unlike media_editor.cpp's own history with this identical
		// widget. The likely reason is Wt's own default stylesheet
		// (WApplication.C: "iframe.Wt-resource { width: 0px; height: 0px;
		// border: 0px; }"), which axe-core's visibility check most likely
		// excludes from scanning entirely, sidestepping frame-title here
		// regardless of whether it is named. That is an explanation for why
		// the AUTOMATED gate is silent, not a reason to believe every real
		// screen reader treats a zero-size, unnamed, still-focusable iframe
		// the same way axe's headless Chrome does — so the patch stays, at
		// the cost this project's "no custom JavaScript" rule accepts for
		// exactly this class of fix, matching media_editor.cpp's own
		// precedent for the identical widget.
		Wt::WApplication::instance()->doJavaScript(
		  "(function(){"
		  "var container=" +
		  file_group->jsRef() +
		  ";"
		  "if(!container)return;"
		  "var patch=function(){"
		  "var e=document.getElementById('" +
		  m_attachment_upload->id() +
		  "');"
		  "var i=e&&(e.tagName==='INPUT'?e:e.querySelector&&e.querySelector('input[type=file]'));"
		  "var l=document.getElementById('" +
		  file_label->id() +
		  "');"
		  "if(i&&i.id){"
		  "if(l)l.htmlFor=i.id;"
		  "i.setAttribute('aria-describedby','" +
		  m_attachment_upload->id() +
		  "-help-text');"
		  "}"
		  "var f=e&&e.querySelector&&e.querySelector('iframe');"
		  "if(!f)return false;"
		  "f.setAttribute('aria-hidden','true');"
		  "f.setAttribute('tabindex','-1');"
		  "return true;"
		  "};"
		  "if(patch())return;"
		  "var obs=new MutationObserver(function(){if(patch())obs.disconnect();});"
		  "obs.observe(container,{childList:true,subtree:true});"
		  "})();");

		auto* const submit =
		  ui::add_button(ui::add_form_actions(form), "Add attachment", ui::button_kind::primary, "attachment-submit");

		// Mirrors media_editor's identical wiring: upload() only actually
		// starts an async upload when JavaScript is present; without it,
		// the browser's own full-page form submit has already delivered
		// the file by the time this click reaches the server, and upload()
		// is a no-op either way — uploaded() fires next regardless.
		//
		// An image is made smaller in the browser first (the press waits for
		// it; any other file is sent as it is), then the bar and its status
		// follow the send. Neither exists without JavaScript.
		auto* const progress = form->addNew<ui::upload_progress>("attachment");
		progress->follow(m_attachment_upload);
		ui::shrink_before_upload(file_group, submit, progress);
		submit->clicked().connect([this, progress] {
			progress->start();
			m_attachment_upload->upload();
		});
		m_attachment_upload->changed().connect([this] { m_file_chosen = true; });
		m_attachment_upload->uploaded().connect([this, progress] {
			progress->finish();
			handle_attachment_uploaded();
		});
		m_attachment_upload->fileTooLarge().connect([this, progress](::int64_t) {
			progress->finish(false);
			// Over max-request-size: Wt refused the request before any
			// of it reached the guard (media::server_refused_sentence: the signal
			// carries a size and no name, so the server's limit is what it says).
			m_attachment_error->setText(media::server_refused_sentence("attached"));
			m_attachment_error->show();
		});
	}

	void comment_thread::handle_attachment_uploaded()
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;
		m_file_chosen         = false;
		if(!may_use_board())
		{
			m_attachment_error->setText(no_board_attach);
			m_attachment_error->show();
			m_settled.emit();
			return;
		}
		if(m_attachment_upload->empty())
		{
			m_attachment_error->setText("No file was received. Nothing was attached.");
			m_attachment_error->show();
			m_settled.emit();
			return;
		}

		const auto client_filename = m_attachment_upload->clientFileName().toUTF8();
		const auto alt_text        = m_attachment_alt_field.control->valueText().toUTF8();

		// value_or(""): an unreadable spool file is indistinguishable from an
		// empty upload here, and accept_attachment refuses both — attachment_error::empty
		// is its first check.
		const auto bytes = text::read_file(m_attachment_upload->spoolFileName()).value_or(std::string{});
		finish_attachment(client_filename, bytes, alt_text);
	}

	std::string comment_thread::finish_attachment(const std::string& client_filename, const std::string& bytes,
	                                              const std::string& alt_text)
	{
		const auto error = store_attachment(client_filename, bytes, alt_text);
		if(!error.empty())
		{
			if(m_attachment_error != nullptr)
			{
				m_attachment_error->setText(error);
				m_attachment_error->show();
			}
			m_settled.emit();
			return error;
		}

		// Tears the whole widget down and repopulates, exactly as post()
		// does for the comment form — the new attachment appears in the
		// list, and the alt-text field/file control are fresh, empty
		// controls rather than ones still holding what was typed/selected.
		// Focus goes to the new attachment's row, which is what changed.
		// A comment typed in the box above is not part of the upload, and is
		// kept.
		const auto draft = m_body_input != nullptr ? m_body_input->text() : Wt::WString{};
		rebuild_focusing("attachment-" + std::to_string(m_stored_attachment_id));
		// Drawn on that row by the rebuild just now; no later rebuild repeats it.
		m_attachment_notice.clear();
		if(m_body_input != nullptr)
		{
			m_body_input->setText(draft);
		}
		m_settled.emit();
		return {};
	}

	std::string comment_thread::store_attachment(const std::string& client_filename, const std::string& bytes,
	                                             const std::string& alt_text)
	{
		// Checked again at each upload: a coach may have changed it since
		// this form was drawn.
		const auto limit_mb = board_limit_mb(m_db);
		const auto accepted = accept_attachment(client_filename, bytes, limit_mb * 1024u * 1024u);
		if(!accepted.has_value())
		{
			return attachment_error_message(accepted.error(), limit_mb);
		}

		// Whitespace-only alt text is trimmed to "" HERE, at the write path
		// rather than at render time. Whitespace-only alt text (a stray
		// space, a pasted tab) is a PRESENT attribute either way — image-alt
		// does not flag it — but it is not the honest alt="" this project's
		// rule describes, and a screen reader announces nothing useful from
		// it. Trimming on the way in means every future read (the thread, and
		// any other consumer of attachment_entry) sees the true empty string
		// rather than each having to re-derive "blank" for itself. A
		// present-but-blank
		// attribute is not the honest alt="" this project's rule
		// describes, and never should have been stored as anything else.
		const auto id = m_db.add_attachment(m_task_id, m_viewer_id, *accepted, text::trim_copy(alt_text));
		if(id == 0)
		{
			// Archived or deleted since this rendered: add_attachment's 0
			// covers both, as post_comment's does.
			const auto task = m_db.find_task(m_task_id);
			return task.has_value() && task->is_archived ? "This task was archived, so nothing was attached."
			                                             : "This task no longer exists, so nothing was attached.";
		}

		std::error_code ec;
		std::filesystem::create_directories(m_media_dir / "tasks", ec);
		if(ec)
		{
			// The row was already written; roll it back rather than leave
			// it pointing at a file that was never created. Nothing exists
			// at m_media_dir/tasks/<stored_name> yet -- create_directories
			// itself failed, so the write below never ran -- but
			// delete_attachment's own unlink is harmless either way: a
			// missing file is not an error it reports.
			m_db.delete_attachment(id, m_viewer_id, m_media_dir);
			return "Could not create the attachment store on the server. Nothing was attached.";
		}

		// "<id>.<kind>" — matches attachment_resource::stored_name_for
		// exactly (task_db.hpp's add_attachment comment explains why this
		// is duplicated here rather than called: this file has no link to
		// attachment_resource.cpp, and the formula is one line). Built from
		// the row id THIS call just minted and `accepted->kind` — NEVER
		// from client_filename.
		const auto target = m_media_dir / "tasks" / (std::to_string(id) + "." + accepted->kind);

		std::ofstream out{target, std::ios::binary | std::ios::trunc};
		if(out)
		{
			out.write(accepted->bytes.data(), static_cast<std::streamsize>(accepted->bytes.size()));
		}
		if(!out)
		{
			out.close();
			// delete_attachment's own unlink (task_db_collab.cpp) now
			// covers this file too -- an explicit remove() here would just
			// be the same best-effort cleanup done twice.
			m_db.delete_attachment(id, m_viewer_id, m_media_dir);
			return "Could not write the file to the server. Nothing was attached.";
		}

		m_stored_attachment_id = id;
		// What the SVG cleaner removed, said on the new attachment's row
		// (where focus lands) as /admin/media says it after an upload.
		m_attachment_notice = media::notes_sentence(accepted->notes);
		return {};
	}

	std::string comment_thread::upload_attachment_for_test(const std::string& client_filename,
	                                                       const std::string& bytes, const std::string& alt_text)
	{
		// The press's own re-check first, as handle_attachment_uploaded does.
		const auto held = m_check();
		if(!held)
		{
			return {};
		}
		m_viewer_capabilities = *held;
		if(!may_use_board())
		{
			return no_board_attach;
		}
		return finish_attachment(client_filename, bytes, alt_text);
	}

	void comment_thread::cancel_edit_for_test(long long comment_id)
	{
		cancel_edit(comment_id);
	}

	void comment_thread::build_post_form()
	{
		// Deliberately NOT setHtmlTagName("form") — this container used to
		// be one, and that was wrong on its own terms: TWO separate crashes,
		// both traced to their exact mechanism (a page.on('pageerror')
		// listener plus a raw fetch of the static HTML and a post-crash DOM
		// snapshot, not inferred).
		//
		// (1) On a FRESH FULL PAGE LOAD, this container's <form> tag IS
		// nested inside another one — confirmed by fetching the server's own
		// static HTML response directly: it wraps the entire page in
		// <form id="Wt-form" method="post" ...> (progressive bootstrap's
		// no-JavaScript fallback wrapper), and this widget's own <form> sits
		// inside it, unconditionally, on every render. The browser's native
		// HTML5 parser, loading that response, hits a form-element-pointer
		// that is already set and DROPS this inner <form> START TAG
		// outright — no element is created, but its children (the "Add a
		// comment" label, the #comment-body textarea, the #comment-post
		// button) still parse normally, attaching directly to this widget's
		// own <section> instead. Wt's ajax-upgrade script (WtLoadWidgetTree)
		// has no way to know this happened: it still emits
		// Wt4_13_1.$('<this form's id>').onfocus = ...; that lookup returns
		// null, and null.onfocus = ... throws "TypeError: Cannot set
		// properties of null (setting 'onfocus')" — aborting the rest of
		// that script. Confirmed directly: reproduced on a brand-new task's
		// very first-ever load (zero comments, this widget never rendered in
		// any session before), and a DOM snapshot taken right after the
		// throw showed #comment-body and #comment-post present in the live
		// document with NO <form> element and no comment-form class
		// anywhere on the page — exactly what a dropped start tag with
		// surviving children looks like. Removing the OUTER Wt-form later
		// (which the ajax upgrade does do, elsewhere) does not undo this:
		// once the parser drops a tag, it is gone for that document.
		//
		// (2) On a LATER, IN-PLACE rebuild() of an ALREADY-rendered
		// comment_thread (a second post, an edit, a delete, or an upload,
		// all without navigating away), the same illegal tag hits a SECOND,
		// unrelated restriction: this path builds new children one at a
		// time via document.createElement(tagName) rather than serialising
		// them as one HTML string, and Wt's server-side DomElement.C checks
		// a CUSTOM tag name against its own safeElementNames_ allow-list for
		// exactly that path — "form" is not on it. Confirmed directly, both
		// sides of the wire: the server logs "DomElement::createElement():
		// Cannot create custom ('OTHER') element with tag 'form'", and the
		// client throws "InvalidCharacterError: Failed to execute
		// 'createElement' … tag name provided ('')" — again aborting the
		// rest of that response's script, which silently dropped
		// #comment-body/#comment-post from the DOM on every rebuild past
		// the first.
		//
		// The tag was never load-bearing either way: nothing in this file or
		// its SCSS (.comment-form is a plain class selector) depends on the
		// container being a real <form> element, there is no
		// Enter-key-submits-the-form or submit-button-default-navigation
		// behaviour to preserve, and the no-JavaScript fallback path is
		// carried entirely by the OUTER Wt-form wrapper above — a plain
		// WContainerWidget here costs that path nothing.
		//
		// e2e/specs/tasks.spec.ts's "two comments in a row, without
		// navigating away" test pins mechanism (2) directly, on a single
		// page load, with its own pageerror listener — the regression this
		// comment describes is the one thing standing between that test and
		// a green run.
		auto* const form = addNew<Wt::WContainerWidget>();
		form->setStyleClass("comment-form comment-box");
		// Posted on its own, never by the task page's Save changes: typing a
		// comment or choosing a file is not a change to the task's form
		// (form_dirty.js). The feed above is not ignored, because a
		// comment's edit form there is a form of its own.
		form->setAttributeValue("data-dirty-ignore", "");

		m_body_field = add_form_field(form, "comment-body", "Add a comment", std::make_unique<Wt::WTextArea>(), false);
		m_body_input = dynamic_cast<Wt::WTextArea*>(m_body_field.control);
		m_body_input->setPlaceholderText("Type @ and a name to mention someone");
		if(m_review)
		{
			// The quote "Comment on this change" puts here is the draft's
			// words, and the board is the whole team's: said where the
			// comment is written, and read with the box.
			ui::add_paragraph(form, std::string{review_comment_note}, "field-help comment-review-note")
			  ->setId("comment-review-note");
			m_body_input->setAttributeValue("aria-describedby", "comment-body-error comment-review-note");
		}
		ui::add_md_editor(m_body_input, "comment-body", m_site_url)->set_own_links(m_own_links);
		// The names mention_suggest.js offers: the roster a post is parsed
		// against, as it stands at this render, less the viewer.
		m_body_input->setAttributeValue("data-mention-roster",
		                                mention_names_json(board_roster(m_users, m_viewer_id), m_viewer_id));

		build_attachment_form(form);

		auto* const actions  = ui::add_form_actions(form);
		auto* const post_btn = ui::add_button(actions, "Post comment", ui::button_kind::primary, "comment-post");
		post_btn->clicked().connect(this, &comment_thread::post);
	}

	void comment_thread::post()
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;
		if(!may_use_board())
		{
			// The text stays in the box, as for any other refused post.
			set_field_error(m_body_field, no_board_post);
			m_settled.emit();
			return;
		}
		const auto body = m_body_input->text().toUTF8();

		const auto posted_id = m_db.post_comment(m_task_id, m_viewer_id, body, board_roster(m_users, m_viewer_id));
		if(posted_id == 0)
		{
			// post_comment returns 0 for a blank/whitespace-only body, a task
			// archived since this rendered (another tab, or a coach elsewhere)
			// or one deleted since; post_comment leaves telling them apart to
			// the caller. Refuse visibly, with the text left in the box: a
			// silent rebuild into an empty form would leave the person with no
			// idea their comment never posted, exactly the failure shape
			// task_editor::save() refuses for a blank title.
			const auto task = m_db.find_task(m_task_id);
			set_field_error(m_body_field, !task.has_value()
			                                ? "This task no longer exists, so the comment was not posted."
			                              : task->is_archived ? "This task was archived, so the comment was not posted."
			                                                  : "A comment can't be empty.");
			m_settled.emit();
			return;
		}

		// Tearing the whole widget down and repopulating is what clears the
		// form: rebuild() replaces m_body_input with a fresh, empty
		// WTextArea rather than leaving the typed text behind in a control
		// that a naive "just refresh the list" approach would have left
		// untouched. Focus goes to the new comment, so what is read next is
		// what was just posted.
		rebuild_focusing("comment-" + std::to_string(posted_id));
		if(m_prefilled)
		{
			// /tasks/<id>/comment/<n>/<change> has done its work: the task's
			// own address, in place (no navigation, no scroll), so a reload
			// shows the task rather than the quote again.
			m_prefilled = false;
			Wt::WApplication::instance()->setInternalPath(task_path(m_task_id), false);
		}
		m_settled.emit();
	}

	void comment_thread::perform_edit(long long comment_id, const std::string& body, int expected_version)
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_viewer_capabilities = *held;
		if(!may_use_board())
		{
			// Kept open with what was typed, as a stale edit is.
			m_editing_id         = comment_id;
			m_pending_edit_body  = body;
			m_pending_edit_error = no_board_edit;
			rebuild_focusing("comment-edit-input-" + std::to_string(comment_id), false);
			m_settled.emit();
			return;
		}
		// Re-fetched fresh, not trusted from whatever decided to show the
		// Save button at render time: authority is re-derived at WRITE
		// time, never render time (this rule shipped four times wrong
		// elsewhere in this project already). expected_version, in
		// contrast, is NOT re-derived here — it is the version the edit
		// form was showing when Save was clicked (build_edit_form's own
		// comment explains why), and passing it through unchanged to
		// edit_comment below is what lets a write that landed while this
		// form sat open actually be detected as stale, rather than
		// comparing the database's current version against itself.
		const auto current = find_comment(comment_id);
		if(!current.has_value() || current->is_deleted || !may_moderate(current->author_id))
		{
			m_editing_id.reset();
			m_pending_edit_body.reset();
			m_pending_edit_error.reset();
			rebuild_focusing("comment-" + std::to_string(comment_id), false);
			m_settled.emit();
			return;
		}

		const auto result =
		  m_db.edit_comment(comment_id, body, expected_version, m_viewer_id, board_roster(m_users, m_viewer_id));
		if(!result.has_value())
		{
			switch(result.error())
			{
			case task_error::blank_body:
			case task_error::stale:
				// Refused, but recoverably: keep the edit form open
				// (m_editing_id stays set), pre-filled with what the
				// member actually typed rather than the stored body,
				// and say why. Silently discarding a stale or blank
				// edit — dropping the write with no message and no
				// trace of what was typed — is exactly the "your edit
				// vanished" experience the spec's Part B amendment
				// refuses to ship; it gives comment edits "the same
				// 'keep what they typed' recovery the task editor
				// uses" for its own stale writes.
				m_pending_edit_body  = body;
				m_pending_edit_error = result.error() == task_error::blank_body
				                         ? "A comment can't be empty."
				                         : "Someone else edited this comment first. Your change was not saved — "
				                           "review what it says now and edit again if it still applies.";
				rebuild_focusing("comment-edit-input-" + std::to_string(comment_id), false);
				m_settled.emit();
				return;
			default:
				// not_found (deleted out from under this edit) or
				// nested_transaction (should not happen from a
				// top-level click handler): nothing sensible to keep
				// open, so close the form exactly as the authority
				// check above does.
				break;
			}
		}

		m_editing_id.reset();
		m_pending_edit_body.reset();
		m_pending_edit_error.reset();
		rebuild_focusing("comment-" + std::to_string(comment_id), false);
		m_settled.emit();
	}

	Wt::WWidget* comment_thread::perform_delete(long long comment_id)
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return nullptr;
		}
		m_viewer_capabilities = *held;
		m_confirming_delete_id.reset();
		if(!may_use_board())
		{
			// No field to speak through: the thread's own summary, focused
			// in place, since the Delete that held the focus goes with the
			// feed this rebuilds (setFocus would land after Wt.js's own jump).
			rebuild_feed();
			ui::set_plain_text(m_summary, no_board_delete);
			m_summary->show();
			ui::focus_in_place({m_summary->id()});
			m_settled.emit();
			return m_summary;
		}
		const auto current = find_comment(comment_id);
		if(!current.has_value() || current->is_deleted || !may_moderate(current->author_id))
		{
			auto* const target = rebuild_focusing("comment-" + std::to_string(comment_id), false);
			m_settled.emit();
			return target;
		}
		m_db.delete_comment(comment_id, m_viewer_id, board_roster(m_users, m_viewer_id));
		auto* const target = rebuild_focusing("comment-" + std::to_string(comment_id), false);
		m_settled.emit();
		return target;
	}
} // namespace tasks
