#include "content_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <memory>

#include "db/migrator.hpp"

namespace
{
	page_entry to_entry(const Wt::Dbo::ptr<page_record>& r)
	{
		page_entry e;
		e.id               = r.id();
		e.slug             = r->slug;
		e.title            = r->title;
		e.nav_label        = r->nav_label;
		e.meta_description = r->meta_description;
		e.nav_order        = r->nav_order;
		e.published        = r->published;
		return e;
	}

	section_entry to_entry(const Wt::Dbo::ptr<section_record>& r)
	{
		section_entry e;
		e.id        = r.id();
		e.page_id   = r->page_id;
		e.ordinal   = r->ordinal;
		e.type      = r->type;
		e.heading   = r->heading;
		e.body      = r->body;
		e.asset_key = r->asset_key;
		return e;
	}
} // namespace

content_db::content_db(const std::string& db_path)
{
	m_dbo.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(db_path));
	m_dbo.mapClass<page_record>("page");
	m_dbo.mapClass<section_record>("section");

	// db::migrator::run calls session.createTables() itself on a brand-new
	// database and stamps the baseline version. Calling createTables() here
	// first would hide that, leaving the domain permanently at version 0.
	// No post-baseline deltas yet. New columns are added here as numbered
	// migrations rather than by editing the persist() structs alone.
	db::migrator::run(m_dbo, "content", {});
}

long long content_db::add_page(const page_entry& e)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 r = std::make_unique<page_record>();
	r->slug                = e.slug;
	r->title               = e.title;
	r->nav_label           = e.nav_label;
	r->meta_description    = e.meta_description;
	r->nav_order           = e.nav_order;
	r->published           = e.published;
	auto                 p = m_dbo.add(std::move(r));
	// Session::flush() runs the pending INSERT so the auto-generated id is
	// populated on p; without it, id() reads the still-unset sentinel
	// because a flush otherwise only happens before a query or a commit.
	m_dbo.flush();
	return p.id();
}

long long content_db::add_section(const section_entry& e)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 r = std::make_unique<section_record>();
	r->page_id             = e.page_id;
	r->ordinal             = e.ordinal;
	r->type                = e.type;
	r->heading             = e.heading;
	r->body                = e.body;
	r->asset_key           = e.asset_key;
	auto                 p = m_dbo.add(std::move(r));
	m_dbo.flush();
	return p.id();
}

std::vector<page_entry> content_db::load_pages(bool published_only)
{
	Wt::Dbo::Transaction t{m_dbo};
	auto                 query = m_dbo.find<page_record>();
	if(published_only)
	{
		query.where("published = ?").bind(true);
	}
	query.orderBy("nav_order");

	std::vector<page_entry> out;
	for(const auto& r: query.resultList())
	{
		out.push_back(to_entry(r));
	}
	return out;
}

std::optional<page_entry> content_db::find_page(const std::string& slug)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           r = m_dbo.find<page_record>().where("slug = ?").bind(slug).resultValue();
	if(!r)
	{
		return std::nullopt;
	}
	return to_entry(r);
}

std::vector<section_entry> content_db::load_sections(long long page_id)
{
	Wt::Dbo::Transaction t{m_dbo};
	const auto           results =
	  m_dbo.find<section_record>().where("page_id = ?").bind(page_id).orderBy("ordinal").resultList();

	std::vector<section_entry> out;
	for(const auto& r: results)
	{
		out.push_back(to_entry(r));
	}
	return out;
}

std::size_t content_db::page_count()
{
	Wt::Dbo::Transaction t{m_dbo};
	return static_cast<std::size_t>(m_dbo.find<page_record>().resultList().size());
}
