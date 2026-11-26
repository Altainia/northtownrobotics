#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>

#include <string>

struct asset_entry
{
	long long   id{0};
	std::string key;
	std::string path;
	std::string alt_text;
	std::string credit;
	int         width{0};
	int         height{0};
};

struct asset_record
{
	std::string key;
	std::string path;
	std::string alt_text; // NOT NULL via Dbo; non-empty enforced by media::scan
	std::string credit;
	int         width{0};
	int         height{0};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, key, "key");
		Wt::Dbo::field(a, path, "path");
		Wt::Dbo::field(a, alt_text, "alt_text");
		Wt::Dbo::field(a, credit, "credit");
		Wt::Dbo::field(a, width, "width");
		Wt::Dbo::field(a, height, "height");
	}
};

struct media_item_entry
{
	long long   id{0};
	int         year{0};
	std::string album;
	std::string caption;
	std::string asset_key;
	int         ordinal{0};
};

struct media_item_record
{
	int         year{0};
	std::string album;
	std::string caption;
	std::string asset_key;
	int         ordinal{0};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, year, "year");
		Wt::Dbo::field(a, album, "album");
		Wt::Dbo::field(a, caption, "caption");
		Wt::Dbo::field(a, asset_key, "asset_key");
		Wt::Dbo::field(a, ordinal, "ordinal");
	}
};

// Alumni name real people. This is tier 2 for the same reason student
// photographs are: it never enters version history.
struct alumni_entry
{
	long long   id{0};
	std::string name;
	int         grad_year{0};
	std::string team_role;
	std::string note;
	std::string asset_key;
	bool        published{false};
};

struct alumni_record
{
	std::string name;
	int         grad_year{0};
	std::string team_role;
	std::string note;
	std::string asset_key;
	bool        published{false};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, name, "name");
		Wt::Dbo::field(a, grad_year, "grad_year");
		Wt::Dbo::field(a, team_role, "team_role");
		Wt::Dbo::field(a, note, "note");
		Wt::Dbo::field(a, asset_key, "asset_key");
		Wt::Dbo::field(a, published, "published");
	}
};

// Staff arrived here the same way alumni did: Task 14 transcribed two coaches'
// names and school email addresses straight into tier 1. That put two real
// people's names and work addresses permanently into history, so staff get
// exactly the alumni treatment instead.
struct staff_entry
{
	long long   id{0};
	std::string name;
	std::string role;
	std::string email;
	int         ordinal{0};
	bool        published{false};
	// The coach's photo, like an alumni entry's; empty means no photo.
	std::string asset_key;
};

struct staff_record
{
	std::string name;
	std::string role;
	std::string email;
	int         ordinal{0};
	bool        published{false};
	// Added by the media domain's version 2 migration (media_db.cpp).
	std::string asset_key;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, name, "name");
		Wt::Dbo::field(a, role, "role");
		Wt::Dbo::field(a, email, "email");
		Wt::Dbo::field(a, ordinal, "ordinal");
		Wt::Dbo::field(a, published, "published");
		Wt::Dbo::field(a, asset_key, "asset_key");
	}
};
