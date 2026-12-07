#include "document.hpp"

#include <string_view>
#include <vector>

#include "auth/capability.hpp"
#include "text.hpp"

namespace documents
{
	namespace
	{
		// The plan's role labels, in auth::all_roles' order.
		constexpr std::string_view label_for(auth::role r)
		{
			switch(r)
			{
			case auth::role::student:
				return "Students";
			case auth::role::parent:
				return "Parents";
			case auth::role::mentor:
				return "Mentors";
			case auth::role::coach:
				return "Coaches";
			case auth::role::admin:
				return "Admins";
			}
			return "";
		}
	} // namespace

	bool may_open(const auth::session_data& s, role_set roles)
	{
		if(!s.logged_in)
		{
			return false;
		}
		if(auth::can(s.capabilities, auth::capability::administer_site))
		{
			return true;
		}
		return (roles & role_bit(s.user_role)) != 0;
	}

	std::string visible_to_line(role_set roles)
	{
		std::vector<std::string> labels;
		for(const auto r: auth::all_roles)
		{
			if((roles & role_bit(r)) != 0)
			{
				labels.emplace_back(label_for(r));
			}
		}
		if(labels.empty())
		{
			return {};
		}
		return "Visible to: " + text::join_and(labels);
	}

	std::string sentence_for(document_error e)
	{
		switch(e)
		{
		case document_error::not_found:
			return "That document no longer exists.";
		case document_error::heading_not_found:
			return "That heading no longer exists.";
		case document_error::heading_not_empty:
			return "Move or delete its documents first.";
		case document_error::empty_title:
			return "Give the document a title.";
		case document_error::no_roles:
			return "Choose at least one role.";
		case document_error::busy:
			return "That could not be done just now, so nothing changed. Try again in a moment.";
		case document_error::file_failed:
			return "The document could not be saved just now, so nothing was added. Try again in a moment.";
		}
		return {};
	}

	std::string heading_sentence_for(document_error e)
	{
		if(e == document_error::empty_title)
		{
			return "Give the heading a title.";
		}
		return sentence_for(e);
	}
} // namespace documents
