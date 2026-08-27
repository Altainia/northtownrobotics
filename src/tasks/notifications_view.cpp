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
		// "archived", "unarchived", "assignee_purged", "blocked",
		// "unblocked", "blocker_added", "blocker_removed" — task.hpp's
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
			if(kind == "blocked")
			{
				return "blocked this task";
			}
			if(kind == "unblocked")
			{
				return "unblocked this task";
			}
			// The link edits reach this feed too — a watcher who is told a
			// task is blocked should be able to see the link that did it in
			// the same list, rather than only the state it produced.
			if(kind == "blocker_added")
			{
				return "added a blocker to this task";
			}
			if(kind == "blocker_removed")
			{
				return "removed a blocker from this task";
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

		// Rows share a task_id when a task has more than one unread thing —
		// used below to number each row's mark-read button uniquely (see
		// the id comment on that button) without pretending
		// notification_entry has an id of its own.
		std::size_t row_index = 0;
		for(const auto& entry: unread)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			// No DOM id on the <li> itself: notification_entry has no id of
			// its own (it is derived at query time, never stored —
			// task.hpp's own comment says so), and two entries can share a
			// task and a to-the-second timestamp, so nothing available at
			// this point is guaranteed unique the way comment_thread's
			// "comment-<id>" ids are.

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

			// Per-task mark-read — the spec's other half of "the full list,
			// per-task mark-read and mark-all-as-read," dropped from the
			// plan even though task_db::mark_read was already built and
			// tested. Without this, a member using an unread item as a
			// to-do marker could not clear the others without clearing it
			// too: "Mark all as read" was the only control that reached
			// mark_read at all.
			auto* const mark_one = item->addNew<Wt::WPushButton>();
			// "Mark read" alone is ambiguous to a screen reader moving
			// through several rows of this list — unlike "Mark all as
			// read", which names its own scope by being the only one of
			// its kind. Naming the task in the button's own text (not only
			// an aria-label) benefits every user, not only one using a
			// screen reader.
			mark_one->setTextFormat(Wt::TextFormat::Plain);
			mark_one->setText(Wt::WString::fromUTF8("Mark read: " + entry.task_title));
			mark_one->setStyleClass("button notification-mark-read");
			// Numbered by row, not by task_id: two rows for the same task
			// each need their own button, and task_id alone would collide.
			mark_one->setId("notification-mark-read-" + std::to_string(row_index));
			const long long task_id = entry.task_id;
			mark_one->clicked().connect([this, task_id] { mark_task_read(task_id); });

			++row_index;
		}
	}

	void notifications_view::mark_all_read()
	{
		m_db.mark_all_read(m_viewer_id);
		rebuild();
	}

	void notifications_view::mark_task_read(long long task_id)
	{
		m_db.mark_read(m_viewer_id, task_id);
		rebuild();
	}
} // namespace tasks
