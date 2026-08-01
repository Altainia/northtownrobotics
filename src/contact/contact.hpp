#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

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
