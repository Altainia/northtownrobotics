#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Query.h>
#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <optional>
#include <string>
#include <vector>

#include "db/immediate_sqlite3.hpp"
#include "mail/message.hpp"

namespace mail
{
	// One row of the outbox, as a caller sees it.
	struct queued_message
	{
		long long     id{0};
		message       msg;
		int           attempts{0};
		Wt::WDateTime queued_at;
		std::string   last_error;
		bool          failed{false};
	};

	// Wt::Dbo mapping for the outbox. `body` is cleared on permanent failure —
	// see queue::mark_permanently_failed.
	struct email_message_record
	{
		std::string   recipient;
		std::string   subject;
		std::string   body;
		std::string   kind;
		int           attempts{0};
		Wt::WDateTime queued_at;
		std::string   last_error;
		bool          failed{false};

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, recipient, "recipient");
			Wt::Dbo::field(a, subject, "subject");
			Wt::Dbo::field(a, body, "body");
			Wt::Dbo::field(a, kind, "kind");
			Wt::Dbo::field(a, attempts, "attempts");
			Wt::Dbo::field(a, queued_at, "queued_at");
			Wt::Dbo::field(a, last_error, "last_error");
			Wt::Dbo::field(a, failed, "failed");
		}
	};

	// How far a recipient's digest has been sent.
	//
	// Deliberately NOT task_read_mark: "what have we emailed you about" and
	// "what have you read in the app" are different facts. One watermark would
	// either re-send what was already read, or silently drop what was emailed
	// but never opened.
	struct digest_watermark_record
	{
		std::string   recipient;
		Wt::WDateTime sent_through;

		template<class Action>
		void persist(Action& a)
		{
			Wt::Dbo::field(a, recipient, "recipient");
			Wt::Dbo::field(a, sent_through, "sent_through");
		}
	};

	// The outbox. enqueue() writes a row and returns; that is the entire cost
	// a request thread pays, because Wt::Mail::Client::send() blocks and a Wt
	// session handles its events on one thread — a dead SMTP server must not
	// freeze a member's page until the connect timeout.
	class queue
	{
	public:
		explicit queue(const std::string& db_path);

		long long                   enqueue(const message& m);
		std::vector<queued_message> pending(int limit);

		// Deletes the row. A queued message can carry a live
		// account-takeover link, so it lives no longer than delivery takes.
		void mark_sent(long long id);

		// Counts the attempt and leaves the row pending, body intact.
		void mark_attempt_failed(long long id, const std::string& error);

		// Keeps the envelope, CLEARS the body: /admin needs to show that mail
		// is broken without retaining the link the message would have carried.
		void mark_permanently_failed(long long id, const std::string& error);

		std::vector<queued_message> failures();

		std::optional<Wt::WDateTime> digest_watermark(const std::string& recipient);
		void set_digest_watermark(const std::string& recipient, const Wt::WDateTime& when);

		int schema_version();

	private:
		Wt::Dbo::Session m_dbo;
		// Non-owning: m_dbo owns it. mark_sent, mark_attempt_failed,
		// mark_permanently_failed and set_digest_watermark find a row and then
		// write it, so each takes the write lock first (db::read_then_write):
		// under a deferred BEGIN a connection writing meanwhile (a session
		// enqueuing a reset mail) made the write fail at once, and a mark_sent
		// that failed after the SMTP send left the row to be sent again.
		db::immediate_sqlite3* m_conn{nullptr};
	};
} // namespace mail
