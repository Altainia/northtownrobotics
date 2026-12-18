#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDate.h>
#include <Wt/WDateTime.h>

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "checklist_total.hpp"
#include "review_link.hpp"

namespace tasks
{
	// The refusal both task forms give an End before the Start, on the End
	// field. A reversed task broke its timeline row (a negative span), and a
	// range that runs backwards means nothing to anyone reading it.
	inline constexpr std::string_view end_before_start = "The end date is before the start date.";

	// The four board columns. Stored as text, not an integer, for the reason
	// user_record::role_name records: this database gets read by hand, and
	// 'in_progress' is legible where 2 is not.
	enum class status
	{
		todo,
		in_progress,
		review,
		done,
	};

	inline constexpr std::array<status, 4> all_statuses{status::todo, status::in_progress, status::review,
	                                                    status::done};

	constexpr std::string_view to_string(status s)
	{
		switch(s)
		{
		case status::todo:
			return "todo";
		case status::in_progress:
			return "in_progress";
		case status::review:
			return "review";
		case status::done:
			return "done";
		}
		return "";
	}

	constexpr std::string_view status_label(status s)
	{
		switch(s)
		{
		case status::todo:
			return "To do";
		case status::in_progress:
			return "In progress";
		case status::review:
			return "Review";
		case status::done:
			return "Done";
		}
		return "";
	}

	// nullopt for anything that is not exactly one of the four. This function
	// itself never coerces — it is the caller's job to decide what an
	// unparseable value means for it, and a caller that picks a fallback
	// instead of propagating the nullopt must say why at its own call site
	// (see task_db::entry_from_locked, which does).
	constexpr std::optional<status> status_from_string(std::string_view text)
	{
		for(const auto s: all_statuses)
		{
			if(to_string(s) == text)
			{
				return s;
			}
		}
		return std::nullopt;
	}

	// ---- Dbo records ----
	//
	// No org_id and no team_id: this site has one board. No `assigned_to`
	// string either — altinf carries one alongside its join table, which is
	// two sources for one fact. The join table is the only source here.

	struct task_record
	{
		std::string   status_name;
		std::string   title;
		std::string   description;
		long long     type_id{0};
		Wt::WDate     start_date;
		Wt::WDate     end_date;
		int           sort_order{0};
		bool          is_archived{false};
		Wt::WDateTime created_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, status_name, "status");
			Wt::Dbo::field(a, title, "title");
			Wt::Dbo::field(a, description, "description");
			Wt::Dbo::field(a, type_id, "type_id");
			Wt::Dbo::field(a, start_date, "start_date");
			Wt::Dbo::field(a, end_date, "end_date");
			Wt::Dbo::field(a, sort_order, "sort_order");
			Wt::Dbo::field(a, is_archived, "is_archived");
			Wt::Dbo::field(a, created_at, "created_at");
		}
	};

	struct task_type_record
	{
		std::string name;
		std::string color;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, name, "name");
			Wt::Dbo::field(a, color, "color");
		}
	};

	struct task_assignee_record
	{
		long long task_id{0};
		long long user_id{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, user_id, "user_id");
		}
	};

	// One act on one task. actor_id only, never a name — matching auth_event
	// and revision_record, so a removed account leaves a legible history
	// without leaving a person's name in the database.
	struct task_event_record
	{
		long long     task_id{0};
		long long     actor_id{0};
		std::string   event_type;
		Wt::WDateTime occurred_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, actor_id, "actor_id");
			Wt::Dbo::field(a, event_type, "event_type");
			Wt::Dbo::field(a, occurred_at, "occurred_at");
		}
	};

	struct task_field_change_record
	{
		long long   event_id{0};
		std::string field_name;
		std::string old_value;
		std::string new_value;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, event_id, "event_id");
			Wt::Dbo::field(a, field_name, "field_name");
			Wt::Dbo::field(a, old_value, "old_value");
			Wt::Dbo::field(a, new_value, "new_value");
		}
	};

	// One row, enforced single by task_db. No org_id or team_id: altinf keys
	// these per team so different teams can have different rules; there is one
	// board here, so the key would always take the same value.
	struct task_settings_record
	{
		bool allow_member_move_columns{true};
		bool allow_self_assign_unassigned{true};
		bool allow_self_assign_assigned{true};
		bool allow_abandon{true};
		bool allow_member_edit_details{true};
		// Tasks version 7. The largest task attachment that is not an image,
		// in MB (attachment_limits.hpp); images have the site's own limits.
		int max_attachment_mb{40};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, allow_member_move_columns, "allow_member_move_columns");
			Wt::Dbo::field(a, allow_self_assign_unassigned, "allow_self_assign_unassigned");
			Wt::Dbo::field(a, allow_self_assign_assigned, "allow_self_assign_assigned");
			Wt::Dbo::field(a, allow_abandon, "allow_abandon");
			Wt::Dbo::field(a, allow_member_edit_details, "allow_member_edit_details");
			Wt::Dbo::field(a, max_attachment_mb, "max_attachment_mb");
		}
	};

	struct task_settings_event_record
	{
		long long     actor_id{0};
		std::string   field_name;
		std::string   old_value;
		std::string   new_value;
		Wt::WDateTime occurred_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, actor_id, "actor_id");
			Wt::Dbo::field(a, field_name, "field_name");
			Wt::Dbo::field(a, old_value, "old_value");
			Wt::Dbo::field(a, new_value, "new_value");
			Wt::Dbo::field(a, occurred_at, "occurred_at");
		}
	};

	// ---- Part B records ----

	struct task_comment_record
	{
		long long   task_id{0};
		long long   author_id{0};
		std::string body;
		// Soft delete: the row stays so a thread that refers to it still
		// reads coherently, and so the audit is not a record of something
		// that no longer exists. The body is cleared when this is set.
		bool          is_deleted{false};
		Wt::WDateTime created_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, author_id, "author_id");
			Wt::Dbo::field(a, body, "body");
			Wt::Dbo::field(a, is_deleted, "is_deleted");
			Wt::Dbo::field(a, created_at, "created_at");
		}
	};

	// Carries old_body/new_body because "who changed what they said" is the
	// question an edit audit exists to answer. actor_id only, never a name —
	// matching task_event and auth_event.
	struct task_comment_event_record
	{
		long long     comment_id{0};
		long long     actor_id{0};
		std::string   event_type; // "posted" | "edited" | "deleted"
		std::string   old_body;
		std::string   new_body;
		Wt::WDateTime occurred_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, comment_id, "comment_id");
			Wt::Dbo::field(a, actor_id, "actor_id");
			Wt::Dbo::field(a, event_type, "event_type");
			Wt::Dbo::field(a, old_body, "old_body");
			Wt::Dbo::field(a, new_body, "new_body");
			Wt::Dbo::field(a, occurred_at, "occurred_at");
		}
	};

	// is_watching is a STORED BOOLEAN, not row presence, and that is
	// load-bearing. Absent means "never engaged", so an auto-watch rule may
	// create a row. Present-and-false means "explicitly unwatched", which
	// ordinary activity must NOT overturn — if an unwatch merely deleted the
	// row, the next auto-watch trigger would silently re-subscribe the person
	// who just opted out, and they would have no way to make it stop.
	//
	// Exactly two acts flip a stored false back to true: the member
	// commenting on the task themselves, and someone mentioning them. Both
	// are deliberate re-engagement.
	struct task_watch_record
	{
		long long user_id{0};
		long long task_id{0};
		bool      is_watching{true};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, is_watching, "is_watching");
		}
	};

	// Resolved to ids at write time, so a later rename does not rewrite
	// history and the notification query never re-parses text.
	struct task_mention_record
	{
		long long comment_id{0};
		long long user_id{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, comment_id, "comment_id");
			Wt::Dbo::field(a, user_id, "user_id");
		}
	};

	// Per-member, and distinct from task_settings, which is the coach's
	// team-wide row. Both default true; materialised on first write.
	struct task_user_prefs_record
	{
		long long user_id{0};
		bool      watch_on_assign{true};
		bool      watch_on_create{true};
		// Minutes from midnight, local, on the quarter hour. -1 means no
		// digest, and is the default: a member verified an address so they
		// could reset their own password, and turning that into a daily mail
		// they did not ask for is not ours to decide for them.
		int digest_at_minutes{-1};
		// Whether /notifications lists read notifications as well as
		// unread ones. Off by default: the list is a worklist first.
		bool show_read_notifications{false};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, watch_on_assign, "watch_on_assign");
			Wt::Dbo::field(a, watch_on_create, "watch_on_create");
			Wt::Dbo::field(a, digest_at_minutes, "digest_at_minutes");
			Wt::Dbo::field(a, show_read_notifications, "show_read_notifications");
		}
	};

	// alt_text may be EMPTY, deliberately — unlike the media manifest, whose
	// startup gate refuses an empty one. See the spec's "Attachment alt text
	// is optional": a manifest image goes to the open web, a task attachment
	// is a working photo behind the members gate. comment_thread renders
	// alt="" plus a filename <figcaption> when this is empty, which is what
	// keeps axe's image-alt satisfied without requiring a description.
	//
	// stored_name is derived, NEVER taken from the client. display_name is
	// what the uploader's file was called, shown as text only.
	struct task_attachment_record
	{
		long long     task_id{0};
		long long     uploader_id{0};
		std::string   stored_name;
		std::string   display_name;
		long long     byte_size{0};
		std::string   kind; // "jpeg" | "png" | "webp" | "svg" | the allow-listed extension
		std::string   alt_text;
		Wt::WDateTime created_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, uploader_id, "uploader_id");
			Wt::Dbo::field(a, stored_name, "stored_name");
			Wt::Dbo::field(a, display_name, "display_name");
			Wt::Dbo::field(a, byte_size, "byte_size");
			Wt::Dbo::field(a, kind, "kind");
			Wt::Dbo::field(a, alt_text, "alt_text");
			Wt::Dbo::field(a, created_at, "created_at");
		}
	};

	// A many-to-many edge: blocker_task_id stands in the way of
	// blocked_task_id. Plain scalars and no belongsTo.
	//
	// There is no is_blocked column anywhere, and that is the whole design:
	// a task is blocked iff it has an edge whose blocker is neither Done nor
	// archived. See the spec, and task_assignee_record above, which refuses
	// the same duplication for assignments.
	struct task_blocker_record
	{
		long long blocked_task_id{0};
		long long blocker_task_id{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, blocked_task_id, "blocked_task_id");
			Wt::Dbo::field(a, blocker_task_id, "blocker_task_id");
		}
	};

	// One notification for one recipient, written inside the transaction of
	// the activity it describes (task_db::notify_locked), so the two commit
	// or roll back together. Its own read state, rather than a per-task
	// watermark: marking one row read leaves its siblings unread.
	//
	// Exactly one of event_id / comment_id is non-zero — the task_event or
	// task_comment row it came from — and (user_id, event_id, comment_id,
	// kind) is unique (idx_task_notification_source), so a retried write
	// never doubles a row. Ordered by id, which is a true "which came first"
	// across events and comments alike.
	struct task_notification_record
	{
		long long user_id{0};
		long long task_id{0};
		long long actor_id{0}; // 0 = the system, as assignee_purged uses
		// "commented" | "mentioned" | "comment_edited" | "comment_deleted" | "assigned" | "unassigned" |
		// "review_submitted" (a review task's first submit, on its "created" event) | a task_event type
		// ("edited", "moved", "archived", …)
		std::string   kind;
		long long     event_id{0};
		long long     comment_id{0};
		Wt::WDateTime created_at; // the source's own time
		Wt::WDateTime read_at;    // invalid (NULL) while unread

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, user_id, "user_id");
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, actor_id, "actor_id");
			Wt::Dbo::field(a, kind, "kind");
			Wt::Dbo::field(a, event_id, "event_id");
			Wt::Dbo::field(a, comment_id, "comment_id");
			Wt::Dbo::field(a, created_at, "created_at");
			Wt::Dbo::field(a, read_at, "read_at");
		}
	};

	// Which draft a review task reviews (review_link.hpp). One row per
	// review task, task_id unique (idx_task_review_task); kept when the task
	// is archived, so a closed review still says what it was. Tasks version 2.
	struct task_review_record
	{
		long long   task_id{0};
		std::string entity_kind;
		long long   entity_id{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, entity_kind, "entity_kind");
			Wt::Dbo::field(a, entity_id, "entity_id");
		}
	};

	// One row: the id of the "Site review" type review tasks are made with,
	// so the type is found by id, never by name (a coach may rename it). A
	// type deleted since is made again at the next need. Tasks version 2; a
	// table of its own so no existing table gains a column.
	struct task_review_settings_record
	{
		long long review_type_id{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, review_type_id, "review_type_id");
		}
	};

	// A named checklist on a task, one row each, drawn by sort_order then id.
	// Tasks version 3.
	struct task_checklist_record
	{
		long long   task_id{0};
		std::string name;
		int         sort_order{0};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, name, "name");
			Wt::Dbo::field(a, sort_order, "sort_order");
		}
	};

	// One line of a checklist, its own row so a tick is a write of that row
	// alone. task_id is denormalised from its checklist so the board's totals
	// are one query. checked_by is 0 and checked_at invalid (NULL) while
	// unticked. Tasks version 3.
	struct task_checklist_item_record
	{
		long long     checklist_id{0};
		long long     task_id{0};
		std::string   text;
		int           sort_order{0};
		bool          is_checked{false};
		long long     checked_by{0};
		Wt::WDateTime checked_at;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, checklist_id, "checklist_id");
			Wt::Dbo::field(a, task_id, "task_id");
			Wt::Dbo::field(a, text, "text");
			Wt::Dbo::field(a, sort_order, "sort_order");
			Wt::Dbo::field(a, is_checked, "is_checked");
			Wt::Dbo::field(a, checked_by, "checked_by");
			Wt::Dbo::field(a, checked_at, "checked_at");
		}
	};

	// ---- Entry structs (plain data, no Dbo) ----

	struct checklist_item_entry
	{
		long long     id{0};
		long long     checklist_id{0};
		std::string   text;
		bool          checked{false};
		long long     checked_by{0};
		Wt::WDateTime checked_at;

		friend bool operator==(const checklist_item_entry&, const checklist_item_entry&) = default;
	};

	// A checklist with its items in drawing order.
	struct checklist_entry
	{
		long long                         id{0};
		long long                         task_id{0};
		std::string                       name;
		std::vector<checklist_item_entry> items;

		// How many of its items are ticked.
		int done() const
		{
			int n = 0;
			for(const auto& item: items)
			{
				n += item.checked ? 1 : 0;
			}
			return n;
		}

		friend bool operator==(const checklist_entry&, const checklist_entry&) = default;
	};

	struct task_entry
	{
		long long id{0};
		// Named task_status, not status: `status` is the enum's own name and
		// a member of that name shadows the type inside member functions.
		status                 task_status{status::todo};
		std::string            title;
		std::string            description;
		long long              type_id{0};
		Wt::WDate              start_date;
		Wt::WDate              end_date;
		int                    sort_order{0};
		bool                   is_archived{false};
		std::vector<long long> assignee_ids;
		// What a version-checked write must be given back. See task_db.
		int version{-1};
		// The draft this task reviews, when it is a review task: then only
		// task_db's review writes change its status, title, description,
		// assignees or archive flag.
		std::optional<review_of> review;
	};

	struct create_fields
	{
		std::string title;
		std::string description;
		// Fully qualified type AND initializer: an unqualified `status status`
		// here would declare a member that hides the enum type of its own
		// name at the point of its own default member initializer (GCC:
		// "declaration ... changes meaning of 'status'") — the same shadowing
		// task_entry::task_status's comment above documents, but on a member
		// the tests require to be named `status`.
		tasks::status          status{tasks::status::todo};
		long long              type_id{0};
		Wt::WDate              start_date;
		Wt::WDate              end_date;
		std::vector<long long> assignee_ids;
	};

	// What a copy asks for (task_db::copy_task): the source, the new title and
	// column, and which of the source's parts come with it. Read from the
	// source as it is at the write, never as the form drew it: a type deleted
	// since is left out, and so is an assignee not in `eligible_assignees`
	// (the use_task_board holders, read by the caller at the press) or a
	// blocker finished since. Dates, comments, attachments, watches and the
	// archived flag are never copied.
	struct copy_request
	{
		long long   source_id{0};
		std::string title;
		// Fully qualified, as create_fields::status is.
		tasks::status          status{tasks::status::todo};
		bool                   type{true};
		bool                   description{true};
		bool                   checklists{true};
		bool                   assignees{false};
		bool                   blockers{false};
		std::vector<long long> eligible_assignees; // use_task_board holders, read by the caller at the press
	};

	// What an editor save carries. Deliberately NOT create_fields: status is
	// absent, because status changes go through move_task, which owns the
	// column renumbering. A form that could set both would have two paths to
	// one outcome and only one of them renumbering.
	struct update_fields
	{
		std::string            title;
		std::string            description;
		long long              type_id{0};
		Wt::WDate              start_date;
		Wt::WDate              end_date;
		std::vector<long long> assignee_ids;
	};

	struct task_type_entry
	{
		long long   id{0};
		std::string name;
		std::string color;
	};

	// A plain hex colour literal, #rgb or #rrggbb, case-insensitive — nothing
	// else. This is the ONLY shape task_db::create_type/update_type accept,
	// and the only shape board_view and timeline_view trust when a stored
	// colour is concatenated into a `style` attribute's --card-type-color /
	// --bar-color custom property (board_view.cpp, timeline_view.cpp). A
	// colour containing `;` would terminate that declaration early and
	// inject arbitrary CSS; both render sites also run a stored value
	// through this same check and fall back to their own default rather
	// than trust it, so a row written before this validation existed cannot
	// inject either.
	constexpr bool is_valid_type_color(std::string_view color)
	{
		if(color.size() != 4 && color.size() != 7)
		{
			return false;
		}
		if(color.front() != '#')
		{
			return false;
		}
		for(std::size_t i = 1; i < color.size(); ++i)
		{
			const char c            = color[i];
			const bool is_hex_digit = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
			if(!is_hex_digit)
			{
				return false;
			}
		}
		return true;
	}

	struct field_change_entry
	{
		std::string field_name;
		std::string old_value;
		std::string new_value;
	};

	struct task_event_entry
	{
		long long                       id{0};
		long long                       task_id{0};
		long long                       actor_id{0};
		std::string                     event_type;
		Wt::WDateTime                   occurred_at;
		std::vector<field_change_entry> changes;
	};

	struct settings_entry
	{
		bool allow_member_move_columns{true};
		bool allow_self_assign_unassigned{true};
		bool allow_self_assign_assigned{true};
		bool allow_abandon{true};
		bool allow_member_edit_details{true};
		// Not a permission: the board's limit for an attachment that is not
		// an image, in MB, 1 to attachment_ceiling_mb().
		int max_attachment_mb{40};
	};

	// THE definition of "this blocker is out of the way", and the only place
	// it is spelled out.
	//
	// It was spelled out in five: blocker_entry::satisfied(), live_blockers(),
	// is_blocked_locked() (as its negation), add_blocker's blocker_satisfied
	// refusal, and the task editor's candidate filter. All five agreed, which
	// is exactly what made the duplication easy to leave — the exposure was
	// never a disagreement today, it was that "closed means Done or archived"
	// is a decision the design spec argues for at length, and changing it
	// meant finding five spellings, two of which do not grep alike: one is
	// negated, and the editor's was split across a filter and the argument
	// `list_tasks(include_archived=false)` that silently covered its other
	// half.
	//
	// Takes the two fields rather than a record or an entry because the
	// callers hold three different types — task_record, task_entry and
	// blocker_entry — and the rule is about neither of them.
	constexpr bool blocker_is_satisfied(bool is_archived, status task_status)
	{
		return is_archived || task_status == status::done;
	}

	// The two marks a task carries for blocking, one per direction, worded
	// here once so the board card and the task page cannot drift apart.
	inline std::string blocker_mark(int n)
	{
		return n == 1 ? std::string{"1 blocker"} : std::to_string(n) + " blockers";
	}

	inline std::string holding_up_mark(int n)
	{
		return n == 1 ? std::string{"Holding up 1 task"} : "Holding up " + std::to_string(n) + " tasks";
	}

	// One link, as the editor renders it. Carries the blocker's own state so
	// a satisfied blocker can be shown MARKED rather than hidden: hiding it
	// would make a row vanish from the screen while the link is still in the
	// table, and reopening the blocker would bring it back from nowhere.
	struct blocker_entry
	{
		long long   id{0}; // the blocker task
		std::string title;
		status      task_status{status::todo};
		bool        is_archived{false};

		// The predicate the whole feature turns on. Not stored anywhere —
		// see task_blocker_record.
		bool satisfied() const { return blocker_is_satisfied(is_archived, task_status); }
	};

	// ---- Part B entry structs ----

	struct comment_entry
	{
		long long     id{0};
		long long     task_id{0};
		long long     author_id{0};
		std::string   body;
		bool          is_deleted{false};
		Wt::WDateTime created_at;
		// Resolved mention targets, in insertion order. Rendered as the
		// "Mentioned:" line — the only receipt that a parsed mention
		// resolved at all.
		std::vector<long long> mentioned_ids;
		// What a version-checked comment edit must be given back.
		int version{-1};
	};

	struct watch_state
	{
		// Absent from the table entirely: no row, so an auto-watch rule may
		// still create one. Distinct from explicitly_off.
		enum class kind
		{
			absent,
			on,
			explicitly_off,
		};
		kind value{kind::absent};

		bool watching() const { return value == kind::on; }
	};

	struct user_prefs_entry
	{
		bool watch_on_assign{true};
		bool watch_on_create{true};
		int  digest_at_minutes{-1};
		bool show_read_notifications{false};
	};

	// Members who have chosen a digest time. NOT filtered by whether
	// anything is unread and NOT filtered by whether they have a verified
	// address: this class knows nothing about addresses, and the caller
	// must ask auth::user_db. Keeping the three rules in three places is
	// what makes each one testable on its own.
	struct digest_candidate
	{
		long long user_id{0};
		int       digest_at_minutes{0}; // never -1
	};

	// One stored notification (a task_notification row), already resolved to
	// what the list needs to render: the task's title is joined in at query
	// time, everything else is the row's own.
	struct notification_entry
	{
		long long   task_id{0};
		std::string task_title;
		long long   actor_id{0};
		// One of: "commented", "mentioned", "comment_edited", "comment_deleted" (a comment's);
		// "assigned", "unassigned" (to the person added or removed); "review_submitted" (a review
		// task's first Submit, to its watchers); or a task_event type told to the watchers:
		// "edited", "moved", "archived", "unarchived", "assignee_purged", "blocked", "unblocked",
		// "blocker_added", "blocker_removed", "attachment_removed". Never "created", which
		// notifies nobody. notifications_view.cpp's verb_phrase words each one.
		std::string   kind;
		Wt::WDateTime occurred_at;
		// The task_notification row's id (what Mark read and Mark unread
		// name, and what paging counts back from) and whether it has been
		// read. Last, so the positional initialisers above them keep meaning
		// what they say.
		long long id{0};
		bool      read{false};
	};

	// The attachment kinds that are images, shown inline as <img> and served
	// without Content-Disposition: what attachment_guard sniffed and stored
	// through the site's image pipeline. The one rule; attachment_resource's
	// is_image_kind and both entries' is_image() ask it.
	constexpr bool is_image_attachment_kind(std::string_view kind)
	{
		return kind == "jpeg" || kind == "png" || kind == "webp" || kind == "svg";
	}

	struct attachment_entry
	{
		long long     id{0};
		long long     task_id{0};
		long long     uploader_id{0};
		std::string   stored_name;
		std::string   display_name;
		long long     byte_size{0};
		std::string   kind;
		std::string   alt_text; // may be empty, by design
		Wt::WDateTime created_at;

		bool is_image() const { return is_image_attachment_kind(kind); }
	};

	// One row per attachment, board-wide -- what task_db::all_attachments()
	// returns for the review screen. No stored_name: the page builds
	// "/attachment/<id>.<kind>" itself, the same formula
	// attachment_resource::stored_name_for and add_attachment's own comment
	// both name; carrying a fourth copy of it here would be a fourth place
	// to get it wrong. task_title and task_archived exist so a reviewer can
	// tell which task a photograph belongs to, and whether that task is
	// archived, without a second query per row.
	struct attachment_review_entry
	{
		long long     id{0};
		long long     task_id{0};
		std::string   task_title;
		bool          task_archived{false};
		long long     uploader_id{0};
		std::string   display_name;
		long long     byte_size{0};
		std::string   kind;
		std::string   alt_text; // may be empty, by design
		Wt::WDateTime created_at;

		bool is_image() const { return is_image_attachment_kind(kind); }
	};

	// What task_db::remove_attachment -- the TAKEDOWN -- reports back.
	//
	// A bool cannot carry this, and the difference is not cosmetic. For
	// delete_attachment (the mid-upload rollback) the row IS the subject: the
	// unlink is best-effort tidying, and a caller learns everything it needs
	// from "the row is gone." For a takedown the BYTES are the subject.
	// attachment_resource::handleRequest resolves
	// "<media_dir>/tasks/<id>.<kind>" straight off disk and never consults
	// the task_attachment row (see attachment_resource.cpp), so removing the
	// row does not stop the file being served to anyone holding
	// use_task_board -- only the unlink does. A takedown whose unlink failed
	// has therefore taken nothing down, and it is WORSE than one that never
	// ran: the row that was the only way to find that file through
	// /admin/media/tasks is now gone, so the screen cannot list it again.
	//
	// Hence a struct with no operator bool. Reading this outcome as a plain
	// success is exactly the mistake it exists to make impossible.
	struct takedown_result
	{
		// The row. False means nothing was written and nothing was unlinked:
		// there is no row with that id, or the task is archived and the
		// caller did not pass allow_archived.
		bool row_removed{false};

		// The bytes. True means the row went and THE FILE DID NOT -- it is
		// still on disk and still served. Only ever true alongside
		// row_removed: the unlink runs after the commit, so a refusal never
		// reaches it.
		bool file_remains{false};

		// Which file, so an operator can finish the job by hand. Set only
		// when file_remains.
		std::filesystem::path file_path;

		// The system's own words for why (std::error_code::message()). Set
		// only when file_remains.
		std::string file_error;
	};
} // namespace tasks
