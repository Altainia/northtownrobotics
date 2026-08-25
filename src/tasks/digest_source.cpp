#include "tasks/digest_source.hpp"

#include <string>
#include <utility>

#include "auth/capability.hpp"
#include "auth/role.hpp"

namespace tasks
{
	std::vector<mail::service::task_digest_recipient> digest_recipients(task_db& tasks_store, auth::user_db& users)
	{
		std::vector<mail::service::task_digest_recipient> out;

		for(const auto& candidate: tasks_store.digest_candidates())
		{
			const auto member = users.find_user_by_id(candidate.user_id);

			// The same capability gate every other way off this board applies
			// — the /tasks route, the notification badge, the members panel,
			// and attachment_resource::authorized. A digest is an egress path
			// like any of those, and it is the one that keeps sending after
			// the member has stopped visiting.
			//
			// It matters because change_role purges neither the digest
			// preference nor the watches, and role::parent holds no
			// capabilities at all: without this, a student moved to parent
			// keeps receiving a daily mail of task titles, actor names and
			// event kinds for a board that now 404s them.
			if(!member.has_value()
			   || !auth::can(auth::capabilities_for(member->user_role), auth::capability::use_task_board))
			{
				continue;
			}

			const auto address = users.verified_email(candidate.user_id);
			if(!address.has_value())
			{
				// No address, or an unverified one — the two are deliberately
				// indistinguishable here, as everywhere.
				continue;
			}

			mail::service::task_digest_recipient r;
			r.address           = *address;
			r.digest_at_minutes = candidate.digest_at_minutes;

			// 0 means uncapped: the digest's own entry cap decides what is
			// listed, and the count in its subject line must be the true
			// number of unread things, not the number that fit.
			for(const auto& n: tasks_store.unread_for(candidate.user_id, 0))
			{
				mail::digest_item d;
				d.task_id    = n.task_id;
				d.task_title = n.task_title;
				// The SAME resolution the notifications list, the badge and
				// the comment thread all use — find_user_by_id, falling back
				// to "a removed member" — so a name in a digest never
				// disagrees with the name on the screen it links to.
				const auto actor = users.find_user_by_id(n.actor_id);
				d.actor_name     = actor.has_value() ? actor->display_name : std::string{"a removed member"};
				d.kind           = n.kind;
				d.occurred_at    = n.occurred_at;
				r.items.push_back(d);
			}

			out.push_back(std::move(r));
		}
		return out;
	}
} // namespace tasks
