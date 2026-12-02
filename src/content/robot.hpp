#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>

#include <string>

struct robot_entry
{
	long long   id{0};
	int         year{0};
	std::string name;
	std::string slug;
	std::string season;
	std::string description;
	std::string specs;
	std::string awards;
	std::string hero_asset_key;
	// Live (true) or Not on site (false). Every public read filters on it;
	// a new item starts false (its create flow), and a fixture or snapshot
	// without the key reads as true, which is what every row was before the
	// column existed (content migration version 2).
	bool        published{true};
};

struct robot_record
{
	int         year{0};
	std::string name;
	std::string slug;
	std::string season;
	std::string description;
	std::string specs;
	std::string awards;
	std::string hero_asset_key;
	bool        published{true};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, year, "year");
		Wt::Dbo::field(a, name, "name");
		Wt::Dbo::field(a, slug, "slug");
		Wt::Dbo::field(a, season, "season");
		Wt::Dbo::field(a, description, "description");
		Wt::Dbo::field(a, specs, "specs");
		Wt::Dbo::field(a, awards, "awards");
		Wt::Dbo::field(a, hero_asset_key, "hero_asset_key");
		Wt::Dbo::field(a, published, "published");
	}
};
