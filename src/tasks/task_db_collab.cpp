// Part B's tables, on task_db's OWN session.
//
// A second translation unit, deliberately NOT a second class. task_db.cpp is
// already the largest file in src/tasks/ and Part B's seven tables would
// roughly double it — but a separate collab_db would mean a second
// Wt::Dbo::Session, and therefore a second connection to the one SQLite file
// every class in this application shares in production (src/main.cpp). The
// second connection could read, but its first write would need to promote a
// SHARED lock to RESERVED while the first connection held one, and SQLite
// refuses that promotion immediately rather than waiting out the busy
// timeout, because it is a guaranteed deadlock rather than a delay. See
// task_db::purge_assignments_for_user's header comment for the full
// mechanism. Splitting the file keeps every tasks write on one connection.

#include "task_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/WDateTime.h>

#include <algorithm>
#include <ranges>
#include <memory>
#include <string>
#include <tuple>

#include "text.hpp"

#include "db/collect.hpp"
#include "db/immediate_transaction.hpp"

namespace tasks
{
	long long task_db::record_comment_event_locked(long long comment_id, long long actor_id,
	                                               const std::string& event_type, const std::string& old_body,
	                                               const std::string& new_body)
	{
		auto event         = std::make_unique<task_comment_event_record>();
		event->comment_id  = comment_id;
		event->actor_id    = actor_id;
		event->event_type  = event_type;
		event->old_body    = old_body;
		event->new_body    = new_body;
		event->occurred_at = Wt::WDateTime::currentDateTime();
		const auto p       = dbo().add(std::move(event));
		dbo().flush(); // the id is read next
		return p.id();
	}

	comment_entry task_db::comment_from_locked(const Wt::Dbo::ptr<task_comment_record>& row)
	{
		comment_entry e;
		e.id         = row.id();
		e.task_id    = row->task_id;
		e.author_id  = row->author_id;
		e.body       = row->body;
		e.is_deleted = row->is_deleted;
		e.created_at = row->created_at;
		e.version    = row.version();

		// orderBy("id"), matching mentioned_in() below: this and that
		// function are the same lookup at two call sites, and a
		// multi-mention comment must report mentioned_ids in the same order
		// from both — comment_thread is about to render this list.
		auto mentions =
		  dbo().find<task_mention_record>().where("comment_id = ?").bind(row.id()).orderBy("id").resultList();
		for(const auto& m: mentions)
		{
			e.mentioned_ids.push_back(m->user_id);
		}
		return e;
	}

	bool task_db::task_is_archived_locked(long long task_id)
	{
		auto task = dbo().find<task_record>().where("id = ?").bind(task_id).resultValue();
		return task && task->is_archived;
	}

	task_db::posted_comment task_db::post_comment_locked(long long task_id, long long author_id,
	                                                     const std::string&               body,
	                                                     const std::vector<roster_entry>& roster)
	{
		if(text::is_blank(body))
		{
			return {};
		}

		// The task must exist. A comment on nothing is a row nothing can
		// ever render, and comments_for() would never return it.
		auto task = dbo().find<task_record>().where("id = ?").bind(task_id).resultValue();
		if(!task)
		{
			return {};
		}
		// An archived task is frozen — see task_error::archived. A zero id is
		// this function's "refused" value; it carries no reason code, so a
		// caller that needs to explain the refusal must check is_archived
		// itself rather than infer it from the zero.
		//
		// set_archived's own note passes this check because it writes the
		// note BEFORE flipping the flag — see that function.
		if(task->is_archived)
		{
			return {};
		}

		auto comment        = std::make_unique<task_comment_record>();
		comment->task_id    = task_id;
		comment->author_id  = author_id;
		comment->body       = body;
		comment->created_at = Wt::WDateTime::currentDateTime();
		// Captured before the move below, for the notification rows written
		// below — reading a field off `comment` once it has been moved
		// from would be wrong regardless of whether it happens to work.
		posted_comment posted;
		posted.created_at = comment->created_at;
		auto added        = dbo().add(std::move(comment));
		dbo().flush();
		posted.id = added.id();

		record_comment_event_locked(posted.id, author_id, "posted", "", body);

		// Mentions resolve HERE, inside the comment's own transaction, so a
		// comment and its mention rows are one atomic fact. The ids are
		// stored rather than the text re-parsed later, so a rename does not
		// rewrite history.
		posted.mentioned = parse_mentions(body, roster, author_id);
		for(const long long user_id: posted.mentioned)
		{
			auto row        = std::make_unique<task_mention_record>();
			row->comment_id = posted.id;
			row->user_id    = user_id;
			dbo().add(std::move(row));
		}

		// Inside the comment's transaction, so the comment and its
		// notifications are one fact. A mentioned member gets "mentioned"
		// and never "commented" as well, whether or not they watch; every
		// other watcher gets "commented". The mention's watch engagement
		// still follows the commit (engage_watches_for_comment), but the row
		// no longer depends on it. notify_locked leaves out the author.
		notify_locked(task_id, author_id, "mentioned", 0, posted.id, posted.created_at, posted.mentioned);
		std::vector<long long> watchers;
		for(const auto user_id: watchers_locked(task_id))
		{
			if(!std::ranges::contains(posted.mentioned, user_id))
			{
				watchers.push_back(user_id);
			}
		}
		notify_locked(task_id, author_id, "commented", 0, posted.id, posted.created_at, watchers);

		// Deliberately NOT touching `task` — see post_comment's header
		// comment.
		return posted;
	}

	void task_db::engage_watches_for_comment(long long task_id, long long author_id, const posted_comment& posted)
	{
		if(posted.id == 0)
		{
			return;
		}

		// Both of these are deliberate re-engagement, so both use
		// engage_watch and overturn a stored false — unlike
		// consider_auto_watch, which respects one. A mention that could not
		// reach an unwatched member would be a control that silently does
		// nothing.
		//
		// Called after the commit, because engage_watch opens its own
		// transaction. The mentioning comment's own "mentioned" row was
		// already written inside that transaction (post_comment_locked), so
		// the watch only decides who hears about what comes next.
		engage_watch(author_id, task_id);
		for(const long long user_id: posted.mentioned)
		{
			engage_watch(user_id, task_id);
		}
	}

	long long task_db::post_comment(long long task_id, long long author_id, const std::string& body,
	                                const std::vector<roster_entry>& roster)
	{
		// Declared above the transaction so it is still in scope after
		// t.commit() closes it, for the engagement below.
		posted_comment   posted;
		check_then_write t{conn(), dbo()}; // the write lock first: see check_then_write

		posted = post_comment_locked(task_id, author_id, body, roster);
		if(posted.id == 0)
		{
			return 0;
		}

		t.commit();

		engage_watches_for_comment(task_id, author_id, posted);
		return posted.id;
	}

	std::vector<long long> task_db::mentioned_in(long long comment_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto                 rows =
		  dbo().find<task_mention_record>().where("comment_id = ?").bind(comment_id).orderBy("id").resultList();
		std::vector<long long> out;
		for(const auto& row: rows)
		{
			out.push_back(row->user_id);
		}
		t.commit();
		return out;
	}

	std::vector<comment_entry> task_db::comments_for(long long task_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto rows = dbo().find<task_comment_record>().where("task_id = ?").bind(task_id).orderBy("id").resultList();
		std::vector<comment_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(comment_from_locked(row));
		}
		t.commit();
		return out;
	}

	std::expected<comment_entry, task_error> task_db::edit_comment(long long comment_id, const std::string& body,
	                                                               int expected_version, long long actor_id,
	                                                               const std::vector<roster_entry>& roster)
	{
		if(text::is_blank(body))
		{
			return std::unexpected{task_error::blank_body};
		}
		// The write lock before the version read, as update_task does.
		auto guard = db::begin_immediate(conn(), dbo());
		if(!guard)
		{
			return std::unexpected{task_error::nested_transaction};
		}

		auto row = dbo().find<task_comment_record>().where("id = ?").bind(comment_id).resultValue();
		if(!row || row->is_deleted)
		{
			return std::unexpected{task_error::not_found};
		}
		// Before the version check, for the reason update_task's own
		// archived branch gives.
		if(task_is_archived_locked(row->task_id))
		{
			return std::unexpected{task_error::archived};
		}
		if(row.version() != expected_version)
		{
			// Nothing written. The transaction commits when t goes out of
			// scope (Wt::Dbo commits unless an exception is in flight), which
			// is harmless with nothing written.
			return std::unexpected{task_error::stale};
		}

		const std::string old_body = row->body;
		if(old_body == body)
		{
			// Same discipline as update_task after Task 1: nothing differs,
			// so write nothing — not the body, not an event, and therefore
			// not the version.
			auto unchanged = comment_from_locked(row);
			guard->commit();
			unchanged.version = row.version();
			return unchanged;
		}

		// Temporary form only. Never bind row.modify() to a named local:
		// its mutator marks the row dirty in its destructor, and one
		// outliving commit() re-runs the UPDATE on the next query.
		row.modify()->body    = body;
		const auto edit_event = record_comment_event_locked(comment_id, actor_id, "edited", old_body, body);

		// Names the edit adds are mentioned now, in this transaction, by the
		// rules a post uses (resolved against the caller's fresh roster, the
		// editor left out). Already-stored mentions are neither notified
		// again nor removed when the text drops them: history is not
		// rewritten.
		std::vector<long long> added;
		{
			const auto stored = dbo().find<task_mention_record>().where("comment_id = ?").bind(comment_id).resultList();
			std::vector<long long> kept;
			for(const auto& m: stored)
			{
				kept.push_back(m->user_id);
			}
			for(const long long user_id: parse_mentions(body, roster, actor_id))
			{
				if(!std::ranges::contains(kept, user_id))
				{
					added.push_back(user_id);
				}
			}
		}
		for(const long long user_id: added)
		{
			auto mention        = std::make_unique<task_mention_record>();
			mention->comment_id = comment_id;
			mention->user_id    = user_id;
			dbo().add(std::move(mention));
		}
		// One row per person per edit, the most specific kind winning: the
		// author of someone else's edited comment gets "comment_edited",
		// even when the edit also names them (their mention row is still
		// stored), and everyone else the edit adds gets "mentioned". The
		// author is told only while they still hold use_task_board, which is
		// the roster's own test; the editor is never told (notify_locked).
		const auto             author_id = row->author_id;
		const auto             at        = Wt::WDateTime::currentDateTime();
		std::vector<long long> mentioned_only;
		for(const long long user_id: added)
		{
			if(user_id != author_id)
			{
				mentioned_only.push_back(user_id);
			}
		}
		notify_locked(row->task_id, actor_id, "mentioned", 0, comment_id, at, mentioned_only);
		if(author_id != actor_id &&
		   std::ranges::any_of(roster, [author_id](const roster_entry& e) { return e.id == author_id; }))
		{
			// The comment event's id keeps one row per edit: the unique
			// index would otherwise swallow a second edit's.
			notify_locked(row->task_id, actor_id, "comment_edited", edit_event, comment_id, at, {author_id});
		}

		dbo().flush();
		auto after = comment_from_locked(row);
		guard->commit();
		after.version = row.version();

		// Everyone the edit names for the first time starts watching, as a
		// post's mentions do (engage_watches_for_comment): deliberate, so a
		// stored unwatch is overturned. After the commit, because
		// engage_watch opens its own transaction. A name the comment
		// already had is not named anew, so it engages nothing.
		for(const long long user_id: added)
		{
			engage_watch(user_id, after.task_id);
		}
		return after;
	}

	bool task_db::delete_comment(long long comment_id, long long actor_id, const std::vector<roster_entry>& roster)
	{
		check_then_write t{conn(), dbo()}; // the write lock first: see check_then_write
		auto             row = dbo().find<task_comment_record>().where("id = ?").bind(comment_id).resultValue();
		if(!row || row->is_deleted)
		{
			return false;
		}
		if(task_is_archived_locked(row->task_id))
		{
			return false;
		}
		const std::string old_body = row->body;
		row.modify()->is_deleted   = true;
		row.modify()->body         = "";
		const auto delete_event    = record_comment_event_locked(comment_id, actor_id, "deleted", old_body, "");
		// The author of someone else's deleted comment is told, while they
		// still hold use_task_board (the roster's own test). The row names
		// the actor and the task, never the text. A delete gives watchers
		// nothing, so this is the event's only row for the author.
		const auto author_id = row->author_id;
		if(author_id != actor_id &&
		   std::ranges::any_of(roster, [author_id](const roster_entry& e) { return e.id == author_id; }))
		{
			notify_locked(row->task_id, actor_id, "comment_deleted", delete_event, comment_id,
			              Wt::WDateTime::currentDateTime(), {author_id});
		}
		t.commit();
		return true;
	}

	std::vector<task_db::comment_event_entry> task_db::comment_events(long long comment_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto                 rows =
		  dbo().find<task_comment_event_record>().where("comment_id = ?").bind(comment_id).orderBy("id").resultList();
		std::vector<comment_event_entry> out;
		for(const auto& row: rows)
		{
			out.push_back(
			  comment_event_entry{row->actor_id, row->event_type, row->old_body, row->new_body, row->occurred_at});
		}
		t.commit();
		return out;
	}

	long long task_db::add_attachment(long long task_id, long long uploader_id, const accepted_attachment& accepted,
	                                  const std::string& alt_text)
	{
		check_then_write t{conn(), dbo()}; // the write lock first: see check_then_write

		// Same existence check post_comment makes, for the same reason: an
		// attachment on nothing is a row attachments_for() would never
		// return.
		auto task = dbo().find<task_record>().where("id = ?").bind(task_id).resultValue();
		if(!task)
		{
			return 0;
		}
		if(task->is_archived)
		{
			return 0;
		}

		auto row          = std::make_unique<task_attachment_record>();
		row->task_id      = task_id;
		row->uploader_id  = uploader_id;
		row->display_name = accepted.display_name;
		row->byte_size    = static_cast<long long>(accepted.bytes.size());
		row->kind         = accepted.kind;
		row->alt_text     = alt_text;
		row->created_at   = Wt::WDateTime::currentDateTime();
		auto added        = dbo().add(std::move(row));
		dbo().flush();
		const long long id = added.id();

		// stored_name depends on the id just minted above, so it can only
		// be set after the insert. "<id>.<kind>" -- matches
		// attachment_resource::stored_name_for exactly, duplicated here
		// rather than called: this class has no link to
		// attachment_resource.cpp, and the formula is one line. A single
		// expression statement, never bound to a named local: modify()'s
		// returned proxy marks the row dirty in its OWN destructor, which
		// must run at the end of this statement, not survive to re-run the
		// UPDATE after t.commit() below.
		added.modify()->stored_name = std::to_string(id) + "." + accepted.kind;

		t.commit();
		return id;
	}

	std::vector<attachment_entry> task_db::attachments_for(long long task_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto rows = dbo().find<task_attachment_record>().where("task_id = ?").bind(task_id).orderBy("id").resultList();
		std::vector<attachment_entry> out;
		for(const auto& row: rows)
		{
			attachment_entry e;
			e.id           = row.id();
			e.task_id      = row->task_id;
			e.uploader_id  = row->uploader_id;
			e.stored_name  = row->stored_name;
			e.display_name = row->display_name;
			e.byte_size    = row->byte_size;
			e.kind         = row->kind;
			e.alt_text     = row->alt_text;
			e.created_at   = row->created_at;
			out.push_back(std::move(e));
		}
		t.commit();
		return out;
	}

	std::vector<attachment_review_entry> task_db::all_attachments()
	{
		Wt::Dbo::Transaction t{dbo()};

		// NEWEST first -- the opposite of attachments_for's oldest-first,
		// which matches a thread's reading order. A review screen wants
		// the most recent uploads at the top. Ordered by created_at then
		// id, matching contact_db's and revision_db's own "desc, id desc"
		// idiom for a same-second tiebreak (WDateTime here is second
		// resolution, and two uploads landing in the same second is not
		// unusual in a test, or in a burst of real uploads).
		auto rows = dbo().find<task_attachment_record>().orderBy("created_at desc, id desc").resultList();

		// A per-row task_record lookup, not a join. The board is small (fifty people,
		// hundreds of tasks, and attachments fewer still), and a readable
		// loop matters more here than a query plan: only two columns
		// (title, is_archived) are needed off task_record, and a join
		// alias would exist only to save this one lookup.
		std::vector<attachment_review_entry> out;
		out.reserve(rows.size());
		for(const auto& row: rows)
		{
			attachment_review_entry e;
			e.id           = row.id();
			e.task_id      = row->task_id;
			e.uploader_id  = row->uploader_id;
			e.display_name = row->display_name;
			e.byte_size    = row->byte_size;
			e.kind         = row->kind;
			e.alt_text     = row->alt_text;
			e.created_at   = row->created_at;

			auto task = dbo().find<task_record>().where("id = ?").bind(e.task_id).resultValue();
			if(task)
			{
				e.task_title    = task->title;
				e.task_archived = task->is_archived;
			}
			// A missing task never happens today -- tasks are archived,
			// never deleted -- but leaving the row out entirely if it ever
			// did would hide exactly the attachment a takedown request is
			// looking for; the empty title says "look this one up" rather
			// than disappearing it.
			out.push_back(std::move(e));
		}
		t.commit();
		return out;
	}

	bool task_db::delete_attachment(long long id, long long /*actor_id*/, const std::filesystem::path& media_dir)
	{
		check_then_write t{conn(), dbo()}; // the write lock first: see check_then_write
		auto             row = dbo().find<task_attachment_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return false;
		}
		if(task_is_archived_locked(row->task_id))
		{
			return false;
		}
		// Captured before remove(): row is gone after this transaction
		// commits, and stored_name is what names the file on disk --
		// "<id>.<kind>", matching add_attachment's own comment on the
		// formula and attachment_resource::stored_name_for exactly.
		const std::string stored_name = row->stored_name;
		row.remove();
		t.commit();

		// Best-effort, after the row is safely gone: an empty media_dir
		// (tests that only care about the row) resolves to a path this
		// unlink harmlessly fails to find, and a real media_dir whose file
		// is already missing -- by hand, by a previous partial failure, or
		// by anything else -- is the SAME harmless outcome. remove()'s
		// error_code overload is what makes "missing" a false return
		// rather than a thrown Wt::Dbo-unrelated std::filesystem exception;
		// this method's own contract is about the ROW, so a file-removal
		// failure is never allowed to make an otherwise-successful row
		// deletion look like it failed.
		std::error_code ec;
		std::filesystem::remove(media_dir / "tasks" / stored_name, ec);

		return true;
	}

	takedown_result task_db::remove_attachment(long long id, long long actor_id, const std::string& reason,
	                                           bool allow_archived, const std::filesystem::path& media_dir)
	{
		takedown_result out;

		check_then_write t{conn(), dbo()}; // the write lock first: see check_then_write
		auto             row = dbo().find<task_attachment_record>().where("id = ?").bind(id).resultValue();
		if(!row)
		{
			return out;
		}
		// The ONE difference from delete_attachment's identical guard, and
		// the whole point of the parameter: the refusal is still the
		// default, and only a caller that names the exception gets it. A
		// store that simply stopped refusing would take the decision away
		// from the call site, which is where a takedown is actually
		// judged.
		if(!allow_archived && task_is_archived_locked(row->task_id))
		{
			return out;
		}

		// All three captured before remove(): the row is gone once this
		// transaction commits. stored_name is what names the file on disk
		// (see delete_attachment's comment on the formula); display_name is
		// what the timeline entry below is FOR, since after this there is
		// nothing else left naming what was taken down; and task_id is
		// which timeline it belongs on.
		const std::string stored_name  = row->stored_name;
		const std::string display_name = row->display_name;
		const long long   task_id      = row->task_id;

		// Whether there is still a task to write a timeline entry ON.
		// task_is_archived_locked answers false for a task that does not
		// exist -- deliberately, per its own comment: a missing task must
		// not become a frozen one -- so the guard above lets an ORPHANED
		// attachment through, and it should. That is the same judgement
		// all_attachments() already makes when it lists such a row with an
		// empty title rather than hiding it: an attachment whose task has
		// gone is precisely the photograph a takedown request has the
		// hardest time finding, and refusing here would make it the one
		// file on the board that can never be taken down. What must NOT
		// happen is the event: an attachment_removed row against a task_id
		// with no task is a timeline entry nothing renders and no one can
		// read. Unreachable today -- add_attachment refuses a task that
		// does not exist, and tasks are archived rather than deleted -- so
		// this is consistency with all_attachments()'s reasoning, not a
		// live defect being fixed.
		const auto task = dbo().find<task_record>().where("id = ?").bind(task_id).resultValue();

		row.remove();

		// Inside the SAME transaction as the removal, before the commit --
		// the row going and the record of why it went are one fact, and a
		// timeline claiming a takedown that did not happen (or a takedown
		// with nothing on the timeline) is not correctable afterwards:
		// there is no soft delete here to undo.
		if(task)
		{
			std::vector<field_change_entry> changes;
			changes.push_back(field_change_entry{"attachment", display_name, ""});
			// is_blank, not empty: a reason of "   " is a reason nobody
			// gave. Either way the row is simply not written -- an empty
			// reason row would render as "removed for no stated reason",
			// which is a different claim from saying nothing at all. The
			// check belongs HERE and not in the caller because this method
			// is what decides whether the row exists at all, and task_db.hpp
			// states that as its contract; left to the caller, the contract
			// would be enforceable nowhere. The same is_blank the comment
			// bodies above use, for the same reason.
			if(!text::is_blank(reason))
			{
				changes.push_back(field_change_entry{"reason", "", reason});
			}
			record_changes_locked(record_event_locked(task_id, actor_id, "attachment_removed"), changes);
		}

		t.commit();

		out.row_removed = true;

		// NOT delete_attachment's unlink, and this is the one place the two
		// entry points genuinely diverge rather than agreeing.
		//
		// The mechanics are the same -- after the commit, the error_code
		// overload rather than the throwing one, and an ALREADY-MISSING file
		// is still not a failure (remove() returns false and leaves `ec`
		// clear for that case, which is exactly the outcome a takedown
		// wanted anyway). What is different is what happens when `ec` is
		// actually set. delete_attachment swallows it, correctly: there the
		// row is the subject and the unlink is tidying. Here the FILE is the
		// subject -- attachment_resource::handleRequest resolves
		// <media_dir>/tasks/<id>.<kind> off disk and never reads this row --
		// so a swallowed error means the photograph is still served to every
		// use_task_board holder while the screen says it was removed, and
		// the row that was the only way to FIND it through
		// /admin/media/tasks has just gone. Reported, therefore, with the
		// path, so whoever pressed the button can finish the job by hand.
		//
		// Nothing is rolled back. The transaction is already committed by
		// now, and un-removing the row would also un-write the timeline
		// entry, which is the one durable record that a takedown was
		// attempted at all. A reported partial failure is strictly better
		// than a silent full reversal.
		const auto file_path = media_dir / "tasks" / stored_name;

		std::error_code ec;
		std::filesystem::remove(file_path, ec);
		if(ec)
		{
			out.file_remains = true;
			out.file_path    = file_path;
			out.file_error   = ec.message();
		}

		return out;
	}

	watch_state task_db::watch_for(long long user_id, long long task_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto                 row = dbo()
		             .find<task_watch_record>()
		             .where("user_id = ? and task_id = ?")
		             .bind(user_id)
		             .bind(task_id)
		             .resultValue();
		watch_state out;
		if(row)
		{
			out.value = row->is_watching ? watch_state::kind::on : watch_state::kind::explicitly_off;
		}
		t.commit();
		return out;
	}

	void task_db::set_watching(long long user_id, long long task_id, bool watching)
	{
		// An EXPLICIT act. `false` stores the negative rather than deleting
		// the row, which is what makes an opt-out survive the next
		// auto-watch trigger. See task_watch_record's comment.
		//
		// Neither direction touches a notification: watching decides who
		// gets the next row, and unwatching leaves what was already
		// delivered unread (the partner's decision -- it still needs
		// dealing with).
		//
		// The write lock before the read: see check_then_write (task_db.hpp).
		check_then_write t{conn(), dbo()};
		auto             row = dbo()
		             .find<task_watch_record>()
		             .where("user_id = ? and task_id = ?")
		             .bind(user_id)
		             .bind(task_id)
		             .resultValue();
		if(row)
		{
			row.modify()->is_watching = watching;
		}
		else
		{
			auto fresh         = std::make_unique<task_watch_record>();
			fresh->user_id     = user_id;
			fresh->task_id     = task_id;
			fresh->is_watching = watching;
			dbo().add(std::move(fresh));
		}
		t.commit();
	}

	void task_db::engage_watch(long long user_id, long long task_id)
	{
		// Re-engagement: the member commented themselves, or someone
		// mentioned them. Both are deliberate, so both overturn a stored
		// false — a mention that could not reach an unwatched member would
		// be a control that silently does nothing.
		set_watching(user_id, task_id, true);
	}

	void task_db::consider_auto_watch(long long user_id, long long task_id, bool on_create)
	{
		// Ordinary activity. Respects BOTH the member's preference and a
		// stored false; unlike engage_watch, this never overturns an
		// explicit opt-out.
		if(watch_for(user_id, task_id).value == watch_state::kind::explicitly_off)
		{
			return;
		}
		const auto prefs = prefs_for(user_id);
		if(on_create ? !prefs.watch_on_create : !prefs.watch_on_assign)
		{
			return;
		}
		set_watching(user_id, task_id, true);
	}

	std::vector<long long> task_db::watchers_of(long long task_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto                 out = watchers_locked(task_id);
		t.commit();
		return out;
	}

	std::vector<long long> task_db::watchers_locked(long long task_id)
	{
		auto rows = dbo()
		              .find<task_watch_record>()
		              .where("task_id = ? and is_watching = ?")
		              .bind(task_id)
		              .bind(true)
		              .resultList();
		std::vector<long long> out;
		for(const auto& row: rows)
		{
			out.push_back(row->user_id);
		}
		return out;
	}

	user_prefs_entry task_db::prefs_for(long long user_id)
	{
		// Never writes — the all-permissive defaults stand in for a missing
		// row, exactly as task_db::settings() does for task_settings.
		Wt::Dbo::Transaction t{dbo()};
		auto             row = dbo().find<task_user_prefs_record>().where("user_id = ?").bind(user_id).resultValue();
		user_prefs_entry out;
		if(row)
		{
			out.watch_on_assign         = row->watch_on_assign;
			out.watch_on_create         = row->watch_on_create;
			out.digest_at_minutes       = row->digest_at_minutes;
			out.show_read_notifications = row->show_read_notifications;
		}
		t.commit();
		return out;
	}

	void task_db::set_prefs(long long user_id, const user_prefs_entry& next)
	{
		// Anything not -1 is forced onto the quarter hour and into a real
		// day. The UI only offers valid values, but set_prefs is a public
		// method on the store and a stored 7:03 would silently never fire —
		// is_due compares against an exact instant the 15-minute tick lands
		// on. Any negative value means "off", not just the exact sentinel:
		// std::clamp's lower bound of 0 would otherwise turn a stray -5 or
		// -1440 into midnight, silently enabling mail nobody opted into.
		int minutes = next.digest_at_minutes;
		if(minutes < 0)
		{
			minutes = -1;
		}
		else
		{
			minutes = std::clamp(minutes, 0, 1425);
			minutes = (minutes / 15) * 15;
		}

		// The write lock before the read: see check_then_write (task_db.hpp).
		check_then_write t{conn(), dbo()};
		auto             row = dbo().find<task_user_prefs_record>().where("user_id = ?").bind(user_id).resultValue();
		if(row)
		{
			row.modify()->watch_on_assign         = next.watch_on_assign;
			row.modify()->watch_on_create         = next.watch_on_create;
			row.modify()->digest_at_minutes       = minutes;
			row.modify()->show_read_notifications = next.show_read_notifications;
		}
		else
		{
			auto fresh                     = std::make_unique<task_user_prefs_record>();
			fresh->user_id                 = user_id;
			fresh->watch_on_assign         = next.watch_on_assign;
			fresh->watch_on_create         = next.watch_on_create;
			fresh->digest_at_minutes       = minutes;
			fresh->show_read_notifications = next.show_read_notifications;
			dbo().add(std::move(fresh));
		}
		t.commit();
	}

	void task_db::set_digest_prefs(long long user_id, bool watch_on_assign, bool watch_on_create,
	                               int digest_at_minutes)
	{
		// Same normalisation as set_prefs: see the comment there.
		int minutes = digest_at_minutes;
		if(minutes < 0)
		{
			minutes = -1;
		}
		else
		{
			minutes = std::clamp(minutes, 0, 1425);
			minutes = (minutes / 15) * 15;
		}

		// The write lock before the read: see check_then_write (task_db.hpp).
		check_then_write t{conn(), dbo()};
		auto             row = dbo().find<task_user_prefs_record>().where("user_id = ?").bind(user_id).resultValue();
		if(row)
		{
			row.modify()->watch_on_assign   = watch_on_assign;
			row.modify()->watch_on_create   = watch_on_create;
			row.modify()->digest_at_minutes = minutes;
		}
		else
		{
			auto fresh               = std::make_unique<task_user_prefs_record>();
			fresh->user_id           = user_id;
			fresh->watch_on_assign   = watch_on_assign;
			fresh->watch_on_create   = watch_on_create;
			fresh->digest_at_minutes = minutes;
			dbo().add(std::move(fresh));
		}
		t.commit();
	}

	void task_db::set_show_read_notifications(long long user_id, bool show)
	{
		// The write lock before the read: see check_then_write (task_db.hpp).
		check_then_write t{conn(), dbo()};
		auto             row = dbo().find<task_user_prefs_record>().where("user_id = ?").bind(user_id).resultValue();
		if(row)
		{
			row.modify()->show_read_notifications = show;
		}
		else
		{
			// The record's own defaults for everything else: prefs_for's
			// stand-ins for a missing row, so nothing visibly changes.
			auto fresh                     = std::make_unique<task_user_prefs_record>();
			fresh->user_id                 = user_id;
			fresh->show_read_notifications = show;
			dbo().add(std::move(fresh));
		}
		t.commit();
	}

	namespace
	{
		// The rows every notification list reads, joined to the task for
		// its title. An inner join, so a row whose task is gone is skipped;
		// archived tasks are not filtered.
		constexpr const char* notification_from = " from task_notification n join task t on t.id = n.task_id";

		// The ONE `where` clause behind unread_for, unread_count and
		// notifications_for. Its placeholders are bound by
		// bind_notification_filter, in this order.
		std::string notification_where(bool include_read, long long before_id)
		{
			std::string out = "n.user_id = ?";
			if(!include_read)
			{
				out += " and n.read_at is null";
			}
			if(before_id != 0)
			{
				out += " and n.id < ?";
			}
			return out;
		}

		template<class Query>
		Query bind_notification_filter(Query query, long long user_id, long long before_id)
		{
			query.bind(user_id);
			if(before_id != 0)
			{
				query.bind(before_id);
			}
			return query;
		}
	} // namespace

	std::vector<notification_entry> task_db::notifications_locked(long long user_id, bool include_read,
	                                                              long long before_id, std::size_t limit)
	{
		using row_t =
		  std::tuple<long long, long long, std::string, long long, std::string, Wt::WDateTime, Wt::WDateTime>;
		auto query =
		  bind_notification_filter(dbo()
		                             .query<row_t>(std::string{"select n.id, n.task_id, t.title, n.actor_id, n.kind, "
		                                                       "n.created_at, n.read_at"} +
		                                           notification_from)
		                             .where(notification_where(include_read, before_id)),
		                           user_id, before_id);
		// Row id, not created_at: it is the one order that is true across
		// events and comments alike, and it is what paging counts back from.
		query.orderBy("n.id desc");
		if(limit != 0)
		{
			query.limit(static_cast<int>(limit));
		}
		return db::collect(query.resultList(), [](const row_t& row) {
			notification_entry entry;
			entry.id          = std::get<0>(row);
			entry.task_id     = std::get<1>(row);
			entry.task_title  = std::get<2>(row);
			entry.actor_id    = std::get<3>(row);
			entry.kind        = std::get<4>(row);
			entry.occurred_at = std::get<5>(row);
			entry.read        = std::get<6>(row).isValid();
			return entry;
		});
	}

	std::size_t task_db::notification_count_locked(long long user_id, bool include_read)
	{
		const auto n = bind_notification_filter(dbo()
		                                          .query<long long>(std::string{"select count(*)"} + notification_from)
		                                          .where(notification_where(include_read, 0)),
		                                        user_id, 0)
		                 .resultValue();
		return static_cast<std::size_t>(n);
	}

	std::vector<notification_entry> task_db::unread_for(long long user_id, std::size_t limit)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto                 out = notifications_locked(user_id, false, 0, limit);
		t.commit();
		return out;
	}

	std::size_t task_db::unread_count(long long user_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		const auto           out = notification_count_locked(user_id, false);
		t.commit();
		return out;
	}

	tasks::unread_summary task_db::unread_summary(long long user_id)
	{
		using row_t = std::tuple<long long, long long, long long>;
		Wt::Dbo::Transaction t{dbo()};
		const auto           row =
		  bind_notification_filter(dbo()
		                             .query<row_t>(std::string{"select count(*), coalesce(max(n.id), 0), "
		                                                       "coalesce(sum(n.id), 0)"} +
		                                           notification_from)
		                             .where(notification_where(false, 0)),
		                           user_id, 0)
		    .resultValue();
		t.commit();
		return tasks::unread_summary{.count     = static_cast<std::size_t>(std::get<0>(row)),
		                             .newest_id = std::get<1>(row),
		                             .id_sum    = std::get<2>(row)};
	}

	std::vector<notification_entry> task_db::notifications_for(long long user_id, bool include_read,
	                                                           long long before_id, std::size_t limit)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto                 out = notifications_locked(user_id, include_read, before_id, limit);
		t.commit();
		return out;
	}

	bool task_db::set_notification_read(long long user_id, long long notification_id, bool read)
	{
		// Matched on the id AND the member: someone else's row is "not
		// found", never marked. Raw SQL, as notify_locked writes the rows;
		// no task_notification ptr is ever loaded into this session, so
		// there is no cached copy for these updates to leave stale. The
		// version bump keeps Dbo's own column honest regardless.
		check_then_write t{conn(), dbo()};
		const auto       mine = dbo()
		                    .query<long long>("select count(*) from task_notification "
		                                      "where id = ? and user_id = ?")
		                    .bind(notification_id)
		                    .bind(user_id)
		                    .resultValue();
		if(mine == 0)
		{
			return false;
		}
		if(read)
		{
			dbo()
			  .execute("update task_notification set read_at = ?, version = version + 1 "
			           "where id = ? and user_id = ? and read_at is null")
			  .bind(Wt::WDateTime::currentDateTime())
			  .bind(notification_id)
			  .bind(user_id);
		}
		else
		{
			dbo()
			  .execute("update task_notification set read_at = NULL, version = version + 1 "
			           "where id = ? and user_id = ? and read_at is not null")
			  .bind(notification_id)
			  .bind(user_id);
		}
		t.commit();
		return true;
	}

	bool task_db::mark_notification_read(long long user_id, long long notification_id)
	{
		return set_notification_read(user_id, notification_id, true);
	}

	bool task_db::mark_notification_unread(long long user_id, long long notification_id)
	{
		return set_notification_read(user_id, notification_id, false);
	}

	std::size_t task_db::mark_task_viewed(long long user_id, long long task_id)
	{
		// No exception for a row marked unread by hand (the partner's
		// decision): viewing a task reads every notification on it.
		check_then_write t{conn(), dbo()};
		const auto       changed = dbo()
		                       .query<long long>("select count(*) from task_notification "
		                                         "where user_id = ? and task_id = ? "
		                                         "and read_at is null")
		                       .bind(user_id)
		                       .bind(task_id)
		                       .resultValue();
		if(changed != 0)
		{
			dbo()
			  .execute("update task_notification set read_at = ?, version = version + 1 "
			           "where user_id = ? and task_id = ? and read_at is null")
			  .bind(Wt::WDateTime::currentDateTime())
			  .bind(user_id)
			  .bind(task_id);
		}
		t.commit();
		return static_cast<std::size_t>(changed);
	}

	void task_db::mark_all_read(long long user_id)
	{
		check_then_write t{conn(), dbo()};
		dbo()
		  .execute("update task_notification set read_at = ?, version = version + 1 "
		           "where user_id = ? and read_at is null")
		  .bind(Wt::WDateTime::currentDateTime())
		  .bind(user_id);
		t.commit();
	}

	std::vector<digest_candidate> task_db::digest_candidates()
	{
		Wt::Dbo::Transaction          t{dbo()};
		std::vector<digest_candidate> out;
		const auto rows = dbo().find<task_user_prefs_record>().where("digest_at_minutes >= 0").resultList();
		for(const auto& row: rows)
		{
			out.push_back(digest_candidate{row->user_id, row->digest_at_minutes});
		}
		t.commit();
		return out;
	}
} // namespace tasks
