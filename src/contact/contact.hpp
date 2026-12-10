#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

#include "text.hpp"

// A message from the public contact form. This is the only untrusted content
// in the system: it is stored raw and never passes through the Markdown path
// that trusted copy uses. "Escaped at render" means rendered with
// Wt::TextFormat::Plain explicitly — WText defaults to TextFormat::XHTML,
// which is the wrong default for this content, not the escaping this
// comment used to imply. Whoever builds the admin inbox in sub-project 2
// should read this as the instruction it is, not as background trivia.
struct contact_submission_entry
{
	long long     id{0};
	std::string   name;
	std::string   email;
	std::string   subject;
	std::string   body;
	Wt::WDateTime received_at;
	std::string   source_ip;
	bool          handled{false};
};

struct contact_submission_record
{
	std::string   name;
	std::string   email;
	std::string   subject;
	std::string   body;
	Wt::WDateTime received_at;
	std::string   source_ip;
	bool          handled{false};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, name, "name");
		Wt::Dbo::field(a, email, "email");
		Wt::Dbo::field(a, subject, "subject");
		Wt::Dbo::field(a, body, "body");
		Wt::Dbo::field(a, received_at, "received_at");
		Wt::Dbo::field(a, source_ip, "source_ip");
		Wt::Dbo::field(a, handled, "handled");
	}
};

// One person's "I have seen this message", per (user, submission). Ids and a
// time only — no person-identifying text — so it sits in northtown.db beside
// the submissions it marks. Plain scalar ids rather than belongsTo: deleting a
// submission deletes its marks itself, in remove_submission's transaction.
//
// Unique on (user_id, submission_id) through idx_contact_read_user_submission,
// created in contact_db's constructor: mark_read's INSERT OR IGNORE relies on
// it to be idempotent.
struct contact_read_record
{
	long long     user_id{0};
	long long     submission_id{0};
	Wt::WDateTime read_at;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, user_id, "user_id");
		Wt::Dbo::field(a, submission_id, "submission_id");
		Wt::Dbo::field(a, read_at, "read_at");
	}
};

// One new contact message as the mail icon's panel shows it: who sent it, its
// subject and when it arrived, never its body or address. The panel sits in
// the site header on every page an administrator opens, so it carries only
// what a row needs (contact_db::newest_new_for selects these four columns).
struct contact_notice
{
	long long     id{0};
	std::string   sender;
	std::string   subject;
	// UTC, as contact_submission.received_at is stored.
	Wt::WDateTime received_at;
};

namespace contact
{
	// A subject as a list shows it: "(no subject)" when the sender left it blank.
	// The mail icon's panel and the inbox's links both ask, so the two say the
	// same thing.
	inline std::string subject_or_placeholder(const std::string& subject)
	{
		return text::is_blank(subject) ? std::string{"(no subject)"} : subject;
	}
} // namespace contact
