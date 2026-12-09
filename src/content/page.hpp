#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>

#include <string>

struct page_entry
{
	long long   id{0};
	std::string slug;
	std::string title;
	std::string nav_label;
	std::string meta_description;
	int         nav_order{0};
	bool        published{false};
};

struct page_record
{
	std::string slug;
	std::string title;
	std::string nav_label;
	std::string meta_description;
	int         nav_order{0};
	bool        published{false};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, slug, "slug");
		Wt::Dbo::field(a, title, "title");
		Wt::Dbo::field(a, nav_label, "nav_label");
		Wt::Dbo::field(a, meta_description, "meta_description");
		Wt::Dbo::field(a, nav_order, "nav_order");
		Wt::Dbo::field(a, published, "published");
	}
};

struct section_entry
{
	long long   id{0};
	long long   page_id{0};
	int         ordinal{0};
	std::string type;
	std::string heading;
	std::string body;
	std::string asset_key;
	// A gallery's layout (content/gallery_display.hpp): "automatic", "grid"
	// or "strip". Every section has one; only a gallery's is read or shown.
	std::string gallery_display{"automatic"};
};

struct section_record
{
	long long   page_id{0};
	int         ordinal{0};
	std::string type;
	std::string heading;
	std::string body;
	std::string asset_key;
	// Added by the content domain's version 4 migration (content_db.cpp).
	std::string gallery_display{"automatic"};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, page_id, "page_id");
		Wt::Dbo::field(a, ordinal, "ordinal");
		Wt::Dbo::field(a, type, "type");
		Wt::Dbo::field(a, heading, "heading");
		Wt::Dbo::field(a, body, "body");
		Wt::Dbo::field(a, asset_key, "asset_key");
		Wt::Dbo::field(a, gallery_display, "gallery_display");
	}
};
