#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

struct event_entry
{
	long long     id{0};
	std::string   title;
	Wt::WDateTime starts_at;
	Wt::WDateTime ends_at;
	std::string   location;
	std::string   description;
	int           season{0};
	std::string   kind;
	// As robot_entry::published.
	bool          published{true};
};

struct event_record
{
	std::string   title;
	Wt::WDateTime starts_at;
	Wt::WDateTime ends_at;
	std::string   location;
	std::string   description;
	int           season{0};
	std::string   kind;
	bool          published{true};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, title, "title");
		Wt::Dbo::field(a, starts_at, "starts_at");
		Wt::Dbo::field(a, ends_at, "ends_at");
		Wt::Dbo::field(a, location, "location");
		Wt::Dbo::field(a, description, "description");
		Wt::Dbo::field(a, season, "season");
		Wt::Dbo::field(a, kind, "kind");
		Wt::Dbo::field(a, published, "published");
	}
};
