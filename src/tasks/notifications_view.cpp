#include "notifications_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

namespace tasks
{
	namespace
	{
		// entry.kind is one of a fixed set task_db itself writes ("commented",
		// "mentioned", or a task_event type: "created", "edited", "moved",
		// "archived", "unarchived", "assignee_purged" — task.hpp's
		// notification_entry comment lists them) — never person-typed — but
		// the raw token is not fit to show a member, so every one of them is
		// spelled out as a verb phrase here rather than printed as-is.
		std::string verb_phrase(const std::string& kind)
		{
			if(kind == "commented")
			{
				return "commented on this task";
			}
			if(kind == "mentioned")
			{
				return "mentioned you on this task";
			}
			if(kind == "created")
			{
				return "created this task";
			}
			if(kind == "edited")
			{
				return "edited this task";
			}
			if(kind == "moved")
			{
				return "moved this task";
			}
			if(kind == "archived")
			{
				return "archived this task";
			}
			if(kind == "unarchived")
			{
				return "restored this task from the archive";
			}
			if(kind == "assignee_purged")
			{
				return "removed a departed member from this task's assignees";
			}
			// Unreachable through the fixed set above, but a raw token is
			// still nothing a screen reader should be handed if task_db ever
			// grows a kind this switch has not caught up with yet.
			return "updated this task";
		}
	} // namespace

	notifications_view::notifications_view(task_db& db, long long viewer_id, auth::user_db& users):
	  m_db{db},
	  m_viewer_id{viewer_id},
	  m_users{users}
	{
		setHtmlTagName("section");
		setStyleClass("notifications-view");
		setAttributeValue("aria-labelledby", "notifications-heading");

		rebuild();
	}

	std::string notifications_view::resolve_name(long long actor_id) const
	{
		const auto user = m_users.find_user_by_id(actor_id);
		return user.has_value() ? user->display_name : std::string{"a removed member"};
	}

	std::string notifications_view::sentence_for(const notification_entry& entry) const
	{
		return resolve_name(entry.actor_id) + " " + verb_phrase(entry.kind) + ".";
	}

	void notifications_view::rebuild()
	{
		clear();

		auto* const heading = addNew<Wt::WText>();
		heading->setInline(false);
		heading->setHtmlTagName("h2");
		heading->setId("notifications-heading");
		// A fixed, English heading — never person-typed — but Plain before
		// setText anyway, matching comment_thread.cpp's own discipline: there
		// is exactly one ordering to get right, everywhere.
		heading->setTextFormat(Wt::TextFormat::Plain);
		heading->setText("Notifications");

		// Uncapped: this is the same computation unread_count uses (its own
		// header comment says a badge total and this list must never
		// disagree), and there is no separate paging control here to make a
		// limit meaningful.
		const auto unread = m_db.unread_for(m_viewer_id, 0);

		if(unread.empty())
		{
			// A real sentence, not a bare empty <ul> — a member with nothing
			// unread must be told so, not left staring at silence.
			auto* const empty = addNew<Wt::WText>();
			empty->setInline(false);
			empty->setHtmlTagName("p");
			empty->setId("notifications-empty");
			empty->setTextFormat(Wt::TextFormat::Plain);
			empty->setText("You have no unread notifications.");
			return;
		}

		auto* const mark_all = addNew<Wt::WPushButton>("Mark all as read");
		mark_all->setId("notifications-mark-all");
		mark_all->setStyleClass("button");
		mark_all->clicked().connect(this, &notifications_view::mark_all_read);

		auto* const list = addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		for(const auto& entry: unread)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			// No DOM id here: notification_entry has no id of its own (it is
			// derived at query time, never stored — task.hpp's own comment
			// says so), and two entries can share a task and a to-the-second
			// timestamp, so nothing available at this point is guaranteed
			// unique the way comment_thread's "comment-<id>" ids are.

			// A real link, not a click-handler <div> — it works with JS off
			// and it is middle-clickable, the same rule board_view's cards
			// follow (board_view.cpp:190's comment).
			auto* const link =
			  item->addNew<Wt::WAnchor>(Wt::WLink(Wt::LinkType::InternalPath, "/tasks/" + std::to_string(entry.task_id)));
			// Format before text: a task title is person-typed. WAnchor's
			// default TextFormat is XHTML, which would let a title
			// containing markup render as that markup instead of literal
			// text — this ordering has shipped wrong four times on this
			// branch already (form_field.hpp's own comment records it).
			link->setTextFormat(Wt::TextFormat::Plain);
			link->setText(Wt::WString::fromUTF8(entry.task_title));
			link->setStyleClass("notification-task-link");

			auto* const detail = item->addNew<Wt::WText>();
			detail->setInline(false);
			detail->setStyleClass("notification-detail");
			// sentence_for resolves a person-typed display name through
			// resolve_name — Plain before setText, same reasoning as the
			// link above.
			detail->setTextFormat(Wt::TextFormat::Plain);
			detail->setText(Wt::WString::fromUTF8(sentence_for(entry) + " " +
			                                      entry.occurred_at.toString("d MMM yyyy, HH:mm").toUTF8()));
		}
	}

	void notifications_view::mark_all_read()
	{
		m_db.mark_all_read(m_viewer_id);
		rebuild();
	}
} // namespace tasks
