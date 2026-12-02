#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>

#include <string>

struct sponsor_entry
{
	long long   id{0};
	std::string name;
	std::string tier;
	std::string url;
	std::string logo_asset_key;
	int         sort_order{0};
	// As robot_entry::published.
	bool        published{true};
};

struct sponsor_record
{
	std::string name;
	std::string tier;
	std::string url;
	std::string logo_asset_key;
	int         sort_order{0};
	bool        published{true};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, name, "name");
		Wt::Dbo::field(a, tier, "tier");
		Wt::Dbo::field(a, url, "url");
		Wt::Dbo::field(a, logo_asset_key, "logo_asset_key");
		Wt::Dbo::field(a, sort_order, "sort_order");
		Wt::Dbo::field(a, published, "published");
	}
};
