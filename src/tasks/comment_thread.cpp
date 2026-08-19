#include "comment_thread.hpp"

#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include "content/markdown.hpp"

namespace tasks
{
	comment_thread::comment_thread(task_db& db, long long task_id, const permissions& viewer_permissions,
	                               auth::capability_set viewer_capabilities, long long viewer_id,
	                               auth::user_db& users):
	  m_db{db},
	  m_task_id{task_id},
	  m_permissions{viewer_permissions},
	  m_viewer_capabilities{viewer_capabilities},
	  m_viewer_id{viewer_id},
	  m_users{users}
	{
		setHtmlTagName("section");
		setStyleClass("comment-thread");
		setAttributeValue("aria-labelledby", "comment-thread-heading");

		rebuild();
	}

	void comment_thread::perform_edit_for_test(long long comment_id, const std::string& body)
	{
		perform_edit(comment_id, body);
	}

	void comment_thread::perform_delete_for_test(long long comment_id) { perform_delete(comment_id); }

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
		const auto user = m_users.find_user_by_id(user_id);
		return user.has_value() ? user->display_name : std::string{"a removed member"};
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

	std::string comment_thread::byline_text(const comment_entry& c) const
	{
		return resolve_name(c.author_id) + " · " + c.created_at.toString("d MMM yyyy, HH:mm").toUTF8();
	}

	void comment_thread::rebuild()
	{
		clear();

		auto* const heading = addNew<Wt::WText>();
		heading->setInline(false);
		heading->setHtmlTagName("h2");
		heading->setId("comment-thread-heading");
		// A fixed, English heading — never person-typed — but Plain before
		// setText anyway, matching this file's own byline discipline below:
		// there is exactly one ordering to get right, everywhere.
		heading->setTextFormat(Wt::TextFormat::Plain);
		heading->setText("Comments");

		m_list = addNew<Wt::WContainerWidget>();
		m_list->setHtmlTagName("ul");

		for(const auto& c: m_db.comments_for(m_task_id))
		{
			auto* const item = m_list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setId("comment-" + std::to_string(c.id));

			build_comment_row(item, c);
		}

		build_post_form();
	}

	void comment_thread::build_comment_row(Wt::WContainerWidget* item, const comment_entry& c)
	{
		auto* const byline = item->addNew<Wt::WText>();
		byline->setInline(false);
		byline->setHtmlTagName("p");
		byline->setStyleClass("comment-byline");
		// Plain BEFORE setText, always: a display name is person-typed data,
		// and the reverse order runs the composed string through Wt's XSS
		// filter while still in XHTML mode, silently dropping flagged
		// content from the STORED text, not merely the render. This branch
		// has shipped the wrong order four times already in this
		// repository.
		byline->setTextFormat(Wt::TextFormat::Plain);
		byline->setText(Wt::WString::fromUTF8(byline_text(c)));

		if(c.is_deleted)
		{
			auto* const deleted = item->addNew<Wt::WText>();
			deleted->setInline(false);
			deleted->setStyleClass("comment-body");
			deleted->setTextFormat(Wt::TextFormat::Plain);
			deleted->setText("Comment deleted");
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
		body->setText(content::markdown_to_html(c.body));

		if(!c.mentioned_ids.empty())
		{
			// Its ABSENCE, not its content, is what tells the author a
			// typo'd mention resolved to nobody — never render an empty
			// one.
			auto* const mentions = item->addNew<Wt::WText>();
			mentions->setInline(false);
			mentions->setHtmlTagName("p");
			mentions->setStyleClass("comment-mentions");
			mentions->setTextFormat(Wt::TextFormat::Plain);
			mentions->setText(Wt::WString::fromUTF8("Mentioned: " + mentioned_names(c.mentioned_ids)));
		}

		if(may_moderate(c.author_id))
		{
			auto* const edit_btn = item->addNew<Wt::WPushButton>("Edit");
			edit_btn->setId("comment-edit-" + std::to_string(c.id));
			edit_btn->setStyleClass("button");
			const long long comment_id = c.id;
			edit_btn->clicked().connect([this, comment_id] {
				m_editing_id = comment_id;
				rebuild();
			});

			auto* const delete_btn = item->addNew<Wt::WPushButton>("Delete");
			delete_btn->setId("comment-delete-" + std::to_string(c.id));
			delete_btn->setStyleClass("button button-danger");
			delete_btn->clicked().connect([this, comment_id] { perform_delete(comment_id); });
		}
	}

	void comment_thread::build_edit_form(Wt::WContainerWidget* item, const comment_entry& c)
	{
		auto field = add_form_field(item, "comment-edit-input-" + std::to_string(c.id), "Edit comment",
		                            std::make_unique<Wt::WTextArea>(), false);
		auto* const input = dynamic_cast<Wt::WTextArea*>(field.control);
		input->setText(Wt::WString::fromUTF8(c.body));

		auto* const save_btn = item->addNew<Wt::WPushButton>("Save edit");
		save_btn->setId("comment-save-" + std::to_string(c.id));
		save_btn->setStyleClass("button button-primary");
		const long long comment_id = c.id;
		save_btn->clicked().connect([this, comment_id, input] { perform_edit(comment_id, input->text().toUTF8()); });

		auto* const cancel_btn = item->addNew<Wt::WPushButton>("Cancel");
		cancel_btn->setId("comment-cancel-" + std::to_string(c.id));
		cancel_btn->setStyleClass("button");
		cancel_btn->clicked().connect([this] {
			m_editing_id.reset();
			rebuild();
		});
	}

	void comment_thread::build_post_form()
	{
		auto* const form = addNew<Wt::WContainerWidget>();
		form->setHtmlTagName("form");
		form->setStyleClass("comment-form");

		m_body_field = add_form_field(form, "comment-body", "Add a comment", std::make_unique<Wt::WTextArea>(), false);
		m_body_input = dynamic_cast<Wt::WTextArea*>(m_body_field.control);

		auto* const post_btn = form->addNew<Wt::WPushButton>("Post comment");
		post_btn->setId("comment-post");
		post_btn->setStyleClass("button button-primary");
		post_btn->clicked().connect(this, &comment_thread::post);
	}

	void comment_thread::post()
	{
		const auto body = m_body_input->text().toUTF8();

		std::vector<roster_entry> roster;
		for(const auto& holder: m_users.list_users_with_capability(m_viewer_id, auth::capability::use_task_board))
		{
			roster.push_back(roster_entry{holder.id, holder.display_name});
		}

		const auto posted_id = m_db.post_comment(m_task_id, m_viewer_id, body, roster);
		if(posted_id == 0)
		{
			// post_comment returns 0 for a blank/whitespace-only body (or a
			// task that no longer exists, which cannot happen here — this
			// widget is only ever mounted on a task task_editor already
			// found). Refuse visibly: a silent rebuild into an empty form
			// would leave the person with no idea their comment never
			// posted, exactly the failure shape task_editor::save() refuses
			// for a blank title.
			set_field_error(m_body_field, "A comment can't be empty.");
			return;
		}

		// Tearing the whole widget down and repopulating is what clears the
		// form: rebuild() replaces m_body_input with a fresh, empty
		// WTextArea rather than leaving the typed text behind in a control
		// that a naive "just refresh the list" approach would have left
		// untouched.
		rebuild();
	}

	void comment_thread::perform_edit(long long comment_id, const std::string& body)
	{
		// Re-fetched fresh, not trusted from whatever decided to show the
		// Save button at render time: authority is re-derived at WRITE
		// time, never render time (this rule shipped four times wrong
		// elsewhere in this project already).
		const auto current = find_comment(comment_id);
		if(!current.has_value() || current->is_deleted || !may_moderate(current->author_id))
		{
			m_editing_id.reset();
			rebuild();
			return;
		}

		// edit_comment itself is the version guard; a stale write is simply
		// dropped here rather than shown as a conflict — comment_thread has
		// no "what changed" panel of its own, and the rebuild that follows
		// shows the thread's current state regardless of which way this
		// went.
		m_db.edit_comment(comment_id, body, current->version, m_viewer_id);
		m_editing_id.reset();
		rebuild();
	}

	void comment_thread::perform_delete(long long comment_id)
	{
		const auto current = find_comment(comment_id);
		if(!current.has_value() || current->is_deleted || !may_moderate(current->author_id))
		{
			return;
		}
		m_db.delete_comment(comment_id, m_viewer_id);
		rebuild();
	}
} // namespace tasks
