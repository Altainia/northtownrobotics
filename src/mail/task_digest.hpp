#pragma once

#include <Wt/WDateTime.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "display/date_format.hpp"
#include "mail/message.hpp"

namespace mail
{
	// At most this many entries are listed; the rest become "and N more".
	// Ten fits a phone screen without scrolling, which is what makes the mail
	// readable as a summary rather than a wall. The spec left the number to
	// implementation.
	inline constexpr std::size_t digest_entry_cap = 10;

	// One thing that happened, already resolved to what the mail needs to
	// print.
	//
	// Deliberately NOT tasks::notification_entry, which this could otherwise
	// have taken the way compose_contact_digest takes a contact type: that
	// struct carries actor_id but no name, so this function would need an id
	// resolver it has no business holding, and mail/ would gain a dependency
	// on tasks/. The adapter that resolves ids lives at the wiring site.
	struct digest_item
	{
		long long     task_id{0};
		std::string   task_title;
		std::string   actor_name;
		// Already an English verb phrase, not a raw event token -- see
		// tasks::digest_verb (digest_source.cpp), the only place that fills
		// this in. Its own set of kinds is tasks::notification_entry::kind
		// (task.hpp); not restated here, so this comment cannot go stale
		// independently of that one the way it already had once.
		std::string   kind;
		Wt::WDateTime occurred_at; // UTC, converted on print
	};

	// One thing to mail one member, already resolved by the caller: the
	// address is VERIFIED (auth::user_db::verified_email), the time came from
	// their preferences, and the items are what they have not read.
	//
	// Beside digest_item rather than nested in mail::service, which is where
	// it started: naming it there forced tasks/digest_source.hpp to include
	// the whole of mail_service.hpp — the queue, the sender, the SMTP
	// transport, a thread and its atomics — to name a struct of three plain
	// fields. It is the type digest_item is packed INTO, so this is where it
	// belongs; mail::service still owns the sending, and holds no task_db and
	// no user_db to build one of these itself.
	struct task_digest_recipient
	{
		std::string              address;
		int                      digest_at_minutes{0};
		std::vector<digest_item> items;
		// The member's saved Dates and times; display::date_format{} (month
		// first, 12-hour) for one who never chose, since an email has no
		// browser to take an order from.
		display::date_format     formats{};
	};

	// "Is this member owed a digest right now?", asked of the caller that owns
	// the clock and the watermark table — which is mail::service and nothing
	// in tasks/.
	//
	// Passed INTO the source rather than applied to its result. Building a
	// recipient means scanning every task that member watches (four queries
	// each, plus a mention lookup per surviving comment) and that scan is
	// wasted on every tick before their chosen time, and on every tick after a
	// digest has actually gone out and stamped their watermark. The source
	// therefore asks this the moment it has a real address and before it
	// touches the board, and skips the member entirely on false. It does NOT
	// save the scan for a member who is due and has nothing unread: their
	// watermark is deliberately left unadvanced, so this keeps answering true
	// and they are rescanned every tick until midnight.
	//
	// The address, not the user id: mail's watermark rows are keyed by address
	// (see task_watermark_key in mail_service.cpp), and mail:: has no idea
	// what a user id is.
	//
	// CONTRACT: call it on the calling thread, during the call. Do not copy it,
	// store it, or defer it. The implementation mail::service::tick_now hands
	// over holds this tick's instant and a reference to the queue whose
	// Wt::Dbo::Session the call is already synchronous on — so a deferred call
	// would answer against a stale clock, and a concurrent one would use that
	// session from two threads at once. std::function is copyable and nothing
	// enforces this; the callers are the enforcement.
	using digest_due_predicate = std::function<bool(const std::string& address, int digest_at_minutes)>;

	// nullopt when there is nothing to report. A digest that arrives every
	// morning saying "nothing happened" is the fastest way to teach someone
	// to filter this sender to trash.
	//
	// Carries a title, an actor's name, what happened and a link — never a
	// comment's text. The thread is behind the members gate; mail is not.
	//
	// `display_zone` is an IANA zone name: each occurred_at (stored UTC) goes
	// through mail::to_local before printing, so a Chicago team reads Chicago
	// times.
	std::optional<message> compose_task_digest(const std::vector<digest_item>& items,
	                                            const std::string&              to,
	                                            const std::string&              site_url,
	                                            const std::string&              display_zone,
	                                            const display::date_format&     formats);
} // namespace mail
