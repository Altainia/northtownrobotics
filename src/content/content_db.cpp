#include "content_db.hpp"

#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>

#include <algorithm>
#include <ranges>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "content/gallery_display.hpp"
#include "content/section_types.hpp"
#include "db/collect.hpp"
#include "db/immediate_transaction.hpp"
#include "db/migrator.hpp"
#include "db/open.hpp"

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
		e.id              = r.id();
		e.page_id         = r->page_id;
		e.ordinal         = r->ordinal;
		e.type            = r->type;
		e.heading         = r->heading;
		e.body            = r->body;
		e.asset_key       = r->asset_key;
		e.gallery_display = content::normalize_gallery_display(r->gallery_display);
		return e;
	}

	robot_entry to_entry(const Wt::Dbo::ptr<robot_record>& r)
	{
		robot_entry e;
		e.id             = r.id();
		e.year           = r->year;
		e.name           = r->name;
		e.slug           = r->slug;
		e.season         = r->season;
		e.description    = r->description;
		e.specs          = r->specs;
		e.awards         = r->awards;
		e.hero_asset_key = r->hero_asset_key;
		e.published      = r->published;
		return e;
	}

	sponsor_entry to_entry(const Wt::Dbo::ptr<sponsor_record>& r)
	{
		sponsor_entry e;
		e.id             = r.id();
		e.name           = r->name;
		e.tier           = r->tier;
		e.url            = r->url;
		e.logo_asset_key = r->logo_asset_key;
		e.sort_order     = r->sort_order;
		e.published      = r->published;
		return e;
	}

	event_entry to_entry(const Wt::Dbo::ptr<event_record>& r)
	{
		event_entry e;
		e.id           = r.id();
		e.title        = r->title;
		e.starts_at    = r->starts_at;
		e.ends_at      = r->ends_at;
		e.location     = r->location;
		e.description  = r->description;
		e.season       = r->season;
		e.kind         = r->kind;
		e.published    = r->published;
		e.all_day      = r->all_day;
		e.has_end_time = r->has_end_time;
		e.has_end_date = r->has_end_date;
		return e;
	}

	// The shape all four find_*_by_id methods had, written once.
	//
	// A template rather than a macro or four copies: the only thing that
	// varied was the record type, and four bodies differing in one token is
	// four places to fix when the lookup changes — this one is keyed on the
	// primary key and must never become anything else, because an editor
	// opening the wrong row is a silent wrong-entity edit.
	template<class Record>
	auto find_by_id(Wt::Dbo::Session& dbo, long long id)
	  -> std::optional<decltype(to_entry(std::declval<Wt::Dbo::ptr<Record>>()))>
	{
		Wt::Dbo::Transaction t{dbo};
		const auto           r = dbo.find<Record>().where("id = ?").bind(id).resultValue();
		if(!r)
		{
			return std::nullopt;
		}
		return to_entry(r);
	}
} // namespace

namespace
{
	// Once per thread for each database (db/shared_connection.hpp).
	void open_content(Wt::Dbo::Session& session, std::unique_ptr<db::immediate_sqlite3> conn)
	{
		db::open_domain(session, std::move(conn), "content", [](Wt::Dbo::Session& s) {
			s.mapClass<page_record>("page");
			s.mapClass<section_record>("section");
			s.mapClass<robot_record>("robot");
			s.mapClass<sponsor_record>("sponsor");
			s.mapClass<event_record>("event");
		});
	}
} // namespace

content_db::content_db(const std::string& db_path): m_shared{db_path, "content", open_content} {}

long long content_db::add_page(const page_entry& e)
{
	Wt::Dbo::Transaction t{dbo()};
	auto                 r = std::make_unique<page_record>();
	r->slug                = e.slug;
	r->title               = e.title;
	r->nav_label           = e.nav_label;
	r->meta_description    = e.meta_description;
	r->nav_order           = e.nav_order;
	r->published           = e.published;
	auto p                 = dbo().add(std::move(r));
	// Session::flush() runs the pending INSERT so the auto-generated id is
	// populated on p; without it, id() reads the still-unset sentinel
	// because a flush otherwise only happens before a query or a commit.
	dbo().flush();
	return p.id();
}

long long content_db::add_section(const section_entry& e)
{
	Wt::Dbo::Transaction t{dbo()};
	auto                 r = std::make_unique<section_record>();
	r->page_id             = e.page_id;
	r->ordinal             = e.ordinal;
	r->type                = e.type;
	r->heading             = e.heading;
	r->body                = e.body;
	r->asset_key           = e.asset_key;
	r->gallery_display     = content::normalize_gallery_display(e.gallery_display);
	auto p                 = dbo().add(std::move(r));
	dbo().flush();
	return p.id();
}

std::vector<page_entry> content_db::load_pages(bool published_only)
{
	Wt::Dbo::Transaction t{dbo()};
	auto                 query = dbo().find<page_record>();
	if(published_only)
	{
		query.where("published = ?").bind(true);
	}
	// The id breaks a tie, so every reader sees one order.
	query.orderBy("nav_order, id");

	return db::collect(query.resultList(), [](const auto& r) { return to_entry(r); });
}

std::optional<page_entry> content_db::find_page(const std::string& slug)
{
	Wt::Dbo::Transaction t{dbo()};
	const auto           r = dbo().find<page_record>().where("slug = ?").bind(slug).resultValue();
	if(!r)
	{
		return std::nullopt;
	}
	return to_entry(r);
}

std::vector<section_entry> content_db::load_sections(long long page_id)
{
	Wt::Dbo::Transaction t{dbo()};
	const auto           results =
	  dbo().find<section_record>().where("page_id = ?").bind(page_id).orderBy("ordinal").resultList();

	return db::collect(results, [](const auto& r) { return to_entry(r); });
}

std::size_t content_db::page_count()
{
	Wt::Dbo::Transaction t{dbo()};
	return static_cast<std::size_t>(dbo().find<page_record>().resultList().size());
}

std::vector<page_entry> content_db::published_pages_with_section(const std::string& type)
{
	using row = std::tuple<long long, std::string, std::string, std::string>;
	Wt::Dbo::Transaction           t{dbo()};
	const Wt::Dbo::collection<row> rows =
	  dbo()
	    .query<row>("select p.id, p.slug, p.title, p.nav_label from page p "
	                "where p.published = 1 and exists "
	                "(select 1 from section s where s.page_id = p.id and s.type = ?)")
	    .bind(type);
	std::vector<page_entry> pages;
	for(const auto& [id, slug, title, nav_label]: rows)
	{
		page_entry page;
		page.id        = id;
		page.slug      = slug;
		page.title     = title;
		page.nav_label = nav_label;
		page.published = true;
		pages.push_back(std::move(page));
	}
	t.commit();
	return pages;
}

long long content_db::add_robot(const robot_entry& e)
{
	Wt::Dbo::Transaction t{dbo()};
	auto                 r = std::make_unique<robot_record>();
	r->year                = e.year;
	r->name                = e.name;
	r->slug                = e.slug;
	r->season              = e.season;
	r->description         = e.description;
	r->specs               = e.specs;
	r->awards              = e.awards;
	r->hero_asset_key      = e.hero_asset_key;
	r->published           = e.published;
	const auto p           = dbo().add(std::move(r));
	// Session::flush() runs the pending INSERT so the auto-generated id is
	// populated on p. Without it, id() returns the unset sentinel: Dbo only
	// flushes automatically before a query or a commit, and neither has
	// happened yet inside this transaction.
	dbo().flush();
	return p.id();
}

long long content_db::add_sponsor(const sponsor_entry& e)
{
	Wt::Dbo::Transaction t{dbo()};
	auto                 r = std::make_unique<sponsor_record>();
	r->name                = e.name;
	r->tier                = e.tier;
	r->url                 = e.url;
	r->logo_asset_key      = e.logo_asset_key;
	r->sort_order          = e.sort_order;
	r->published           = e.published;
	const auto p           = dbo().add(std::move(r));
	// Session::flush() runs the pending INSERT so the auto-generated id is
	// populated on p. Without it, id() returns the unset sentinel: Dbo only
	// flushes automatically before a query or a commit, and neither has
	// happened yet inside this transaction.
	dbo().flush();
	return p.id();
}

long long content_db::add_event(const event_entry& e)
{
	Wt::Dbo::Transaction t{dbo()};
	auto                 r = std::make_unique<event_record>();
	r->title               = e.title;
	r->starts_at           = e.starts_at;
	r->ends_at             = e.ends_at;
	r->location            = e.location;
	r->description         = e.description;
	r->season              = e.season;
	r->kind                = e.kind;
	r->published           = e.published;
	r->all_day             = e.all_day;
	r->has_end_time        = e.has_end_time;
	r->has_end_date        = e.has_end_date;
	const auto p           = dbo().add(std::move(r));
	// Session::flush() runs the pending INSERT so the auto-generated id is
	// populated on p. Without it, id() returns the unset sentinel: Dbo only
	// flushes automatically before a query or a commit, and neither has
	// happened yet inside this transaction.
	dbo().flush();
	return p.id();
}

std::vector<robot_entry> content_db::load_robots()
{
	Wt::Dbo::Transaction t{dbo()};
	const auto           results = dbo().find<robot_record>().orderBy("year desc").resultList();

	return db::collect(results, [](const auto& r) { return to_entry(r); });
}

std::optional<robot_entry> content_db::find_robot(const std::string& slug, bool published_only)
{
	Wt::Dbo::Transaction t{dbo()};
	auto                 query = dbo().find<robot_record>().where("slug = ?").bind(slug);
	if(published_only)
	{
		query.where("published = ?").bind(true);
	}
	const auto r = query.resultValue();
	if(!r)
	{
		return std::nullopt;
	}
	return to_entry(r);
}

std::vector<sponsor_entry> content_db::load_sponsors_by_tier(const std::string& tier, bool published_only)
{
	Wt::Dbo::Transaction t{dbo()};
	auto                 query = dbo().find<sponsor_record>().where("tier = ?").bind(tier);
	if(published_only)
	{
		query.where("published = ?").bind(true);
	}
	// The id breaks a tie, so the Sponsors list and the page agree.
	const auto results = query.orderBy("sort_order, name, id").resultList();

	return db::collect(results, [](const auto& r) { return to_entry(r); });
}

std::vector<event_entry> content_db::load_upcoming_events(const Wt::WDateTime& now, bool published_only)
{
	// The SQL narrows to rows that could still be on: an event ends no later
	// than the day after its last stored date, so one starting or ending
	// today or later. content::phase_of is the rule; the query only spares
	// reading every past season.
	const Wt::WDateTime      today{now.date(), Wt::WTime{0, 0}};
	std::vector<event_entry> out;
	{
		Wt::Dbo::Transaction t{dbo()};
		auto query = dbo().find<event_record>().where("(starts_at >= ? or ends_at >= ?)").bind(today).bind(today);
		if(published_only)
		{
			query.where("published = ?").bind(true);
		}
		const auto results = query.orderBy("starts_at").resultList();
		out                = db::collect(results, [](const auto& r) { return to_entry(r); });
	}
	std::erase_if(out,
	              [&now](const event_entry& e) { return content::phase_of(e, now) == content::event_phase::ended; });
	return out;
}

std::vector<std::pair<int, std::vector<event_entry>>> content_db::load_events_by_season(bool published_only)
{
	Wt::Dbo::Transaction t{dbo()};
	auto                 query = dbo().find<event_record>();
	if(published_only)
	{
		query.where("published = ?").bind(true);
	}
	const auto results = query.orderBy("season desc, starts_at").resultList();

	std::vector<std::pair<int, std::vector<event_entry>>> out;
	for(const auto& r: results)
	{
		const auto e = to_entry(r);
		if(out.empty() || out.back().first != e.season)
		{
			out.emplace_back(e.season, std::vector<event_entry>{});
		}
		out.back().second.push_back(e);
	}
	return out;
}

bool content_db::update_page(const page_entry& e)
{
	db::read_then_write t{conn(), dbo()};

	auto row = dbo().find<page_record>().where("id = ?").bind(e.id).resultValue();
	if(!row)
	{
		return false;
	}

	row.modify()->slug             = e.slug;
	row.modify()->title            = e.title;
	row.modify()->nav_label        = e.nav_label;
	row.modify()->meta_description = e.meta_description;
	row.modify()->nav_order        = e.nav_order;
	row.modify()->published        = e.published;

	t.commit();
	return true;
}

bool content_db::update_section(const section_entry& e)
{
	db::read_then_write t{conn(), dbo()};

	auto row = dbo().find<section_record>().where("id = ?").bind(e.id).resultValue();
	if(!row)
	{
		return false;
	}

	row.modify()->page_id         = e.page_id;
	row.modify()->ordinal         = e.ordinal;
	row.modify()->type            = e.type;
	row.modify()->heading         = e.heading;
	row.modify()->body            = e.body;
	row.modify()->asset_key       = e.asset_key;
	row.modify()->gallery_display = content::normalize_gallery_display(e.gallery_display);

	t.commit();
	return true;
}

bool content_db::update_robot(const robot_entry& e)
{
	db::read_then_write t{conn(), dbo()};

	auto row = dbo().find<robot_record>().where("id = ?").bind(e.id).resultValue();
	if(!row)
	{
		return false;
	}

	row.modify()->year           = e.year;
	row.modify()->name           = e.name;
	row.modify()->slug           = e.slug;
	row.modify()->season         = e.season;
	row.modify()->description    = e.description;
	row.modify()->specs          = e.specs;
	row.modify()->awards         = e.awards;
	row.modify()->hero_asset_key = e.hero_asset_key;
	row.modify()->published      = e.published;

	t.commit();
	return true;
}

bool content_db::update_sponsor(const sponsor_entry& e)
{
	db::read_then_write t{conn(), dbo()};

	auto row = dbo().find<sponsor_record>().where("id = ?").bind(e.id).resultValue();
	if(!row)
	{
		return false;
	}

	// The order is the Sponsors list's alone (reorder_sponsors): the stored
	// one is kept, and a new tier puts the sponsor after its last.
	const auto order = sponsor_order_locked(e.id, e.tier);

	row.modify()->name           = e.name;
	row.modify()->tier           = e.tier;
	row.modify()->url            = e.url;
	row.modify()->logo_asset_key = e.logo_asset_key;
	row.modify()->sort_order     = order;
	row.modify()->published      = e.published;

	t.commit();
	return true;
}

bool content_db::update_event(const event_entry& e)
{
	db::read_then_write t{conn(), dbo()};

	auto row = dbo().find<event_record>().where("id = ?").bind(e.id).resultValue();
	if(!row)
	{
		return false;
	}

	row.modify()->title        = e.title;
	row.modify()->starts_at    = e.starts_at;
	row.modify()->ends_at      = e.ends_at;
	row.modify()->location     = e.location;
	row.modify()->description  = e.description;
	row.modify()->season       = e.season;
	row.modify()->kind         = e.kind;
	row.modify()->published    = e.published;
	row.modify()->all_day      = e.all_day;
	row.modify()->has_end_time = e.has_end_time;
	row.modify()->has_end_date = e.has_end_date;

	t.commit();
	return true;
}

bool content_db::delete_page(long long page_id)
{
	db::read_then_write t{conn(), dbo()};

	auto row = dbo().find<page_record>().where("id = ?").bind(page_id).resultValue();
	if(!row)
	{
		return false;
	}

	// One transaction, sections first: a page removed while its sections
	// survive leaves rows nothing can reach, and they reappear under
	// whatever page next takes that id.
	for(auto section: dbo().find<section_record>().where("page_id = ?").bind(page_id).resultList())
	{
		section.remove();
	}
	row.remove();

	t.commit();
	return true;
}

bool content_db::delete_section(long long section_id)
{
	db::read_then_write t{conn(), dbo()};

	auto row = dbo().find<section_record>().where("id = ?").bind(section_id).resultValue();
	if(!row)
	{
		return false;
	}

	row.remove();

	t.commit();
	return true;
}

bool content_db::delete_robot(long long robot_id)
{
	db::read_then_write t{conn(), dbo()};

	auto row = dbo().find<robot_record>().where("id = ?").bind(robot_id).resultValue();
	if(!row)
	{
		return false;
	}

	row.remove();

	t.commit();
	return true;
}

bool content_db::delete_sponsor(long long sponsor_id)
{
	db::read_then_write t{conn(), dbo()};

	auto row = dbo().find<sponsor_record>().where("id = ?").bind(sponsor_id).resultValue();
	if(!row)
	{
		return false;
	}

	row.remove();

	t.commit();
	return true;
}

bool content_db::delete_event(long long event_id)
{
	db::read_then_write t{conn(), dbo()};

	auto row = dbo().find<event_record>().where("id = ?").bind(event_id).resultValue();
	if(!row)
	{
		return false;
	}

	row.remove();

	t.commit();
	return true;
}

void content_db::renumber_sections(long long page_id)
{
	db::read_then_write t{conn(), dbo()};

	int next = 1;
	for(auto section:
	    dbo().find<section_record>().where("page_id = ?").bind(page_id).orderBy("ordinal, id").resultList())
	{
		section.modify()->ordinal = next++;
	}

	t.commit();
}

std::optional<page_entry> content_db::find_page_by_id(long long id)
{
	return find_by_id<page_record>(dbo(), id);
}

std::optional<robot_entry> content_db::find_robot_by_id(long long id)
{
	return find_by_id<robot_record>(dbo(), id);
}

std::optional<sponsor_entry> content_db::find_sponsor_by_id(long long id)
{
	return find_by_id<sponsor_record>(dbo(), id);
}

std::optional<event_entry> content_db::find_event_by_id(long long id)
{
	return find_by_id<event_record>(dbo(), id);
}

std::vector<sponsor_entry> content_db::load_sponsors_all()
{
	Wt::Dbo::Transaction t{dbo()};
	const auto           results = dbo().find<sponsor_record>().orderBy("tier, sort_order, name, id").resultList();

	return db::collect(results, [](const auto& r) { return to_entry(r); });
}

std::vector<event_entry> content_db::load_events_all()
{
	Wt::Dbo::Transaction t{dbo()};
	const auto           results = dbo().find<event_record>().orderBy("starts_at desc").resultList();

	return db::collect(results, [](const auto& r) { return to_entry(r); });
}

std::vector<std::string> content_db::referenced_asset_keys()
{
	Wt::Dbo::Transaction t{dbo()};

	std::vector<std::string> keys;
	for(const auto& r: dbo().find<section_record>().resultList())
	{
		// Never a gallery section's album name: see
		// content::section_asset_key_is_image.
		if(!r->asset_key.empty() && content::section_asset_key_is_image(r->type))
		{
			keys.push_back(r->asset_key);
		}
	}
	for(const auto& r: dbo().find<robot_record>().resultList())
	{
		if(!r->hero_asset_key.empty())
		{
			keys.push_back(r->hero_asset_key);
		}
	}
	for(const auto& r: dbo().find<sponsor_record>().resultList())
	{
		if(!r->logo_asset_key.empty())
		{
			keys.push_back(r->logo_asset_key);
		}
	}

	std::ranges::sort(keys);
	keys.erase(std::ranges::unique(keys).begin(), keys.end());
	return keys;
}

// ── transaction_scope ─────────────────────────────────────────────────────────

bool content_db::in_transaction() const
{
	return m_shared.get().scope_open;
}

std::unique_ptr<Wt::Dbo::Transaction> content_db::transaction_scope::open_on(content_db& db)
{
	// Refused here, before any Wt::Dbo::Transaction exists. Wt's
	// Transaction::commit() returns false WITHOUT committing and without
	// clearing active_ when transactionCount_ > 1, so an inner scope's
	// commit() is a no-op that still reports success to its caller — and this
	// class's destructor would then roll back, taking the OUTER scope's entire
	// transaction with it, silently. Same refusal, and the same reasoning, as
	// auth::user_db::transaction_scope.
	if(db.m_shared.get().scope_open)
	{
		throw std::logic_error{"content: a transaction_scope is already open on this content_db; "
		                       "transaction_scope does not nest"};
	}

	// The write lock at the start, not at the first write. A scope reads and
	// then writes (an editor's save, a re-point, a revert); under a deferred
	// BEGIN its read holds a SHARED lock that its first write must promote
	// while another session may hold the write lock, and SQLite answers that
	// with SQLITE_BUSY ("database is locked") at once instead of waiting,
	// because waiting could deadlock — an exception Wt treats as fatal to the
	// session. BEGIN IMMEDIATE waits out the busy timeout like any writer:
	// db::busy_timeout_ms (5 s), after which it too throws.
	// Refused only inside a transaction some other call left open, which no
	// caller does; the scope then runs deferred as it always did.
	db.conn().request_immediate_next_transaction();
	auto transaction = std::make_unique<Wt::Dbo::Transaction>(db.dbo());
	// Forced open immediately. Wt::Dbo opens the backend transaction lazily,
	// on the first statement, so a freshly constructed Transaction has not
	// reached the connection yet — and a scope that was opened but never used
	// would then have nothing to roll back, making "destroyed without commit"
	// mean something different depending on whether any query ran.
	transaction->connection();

	db.m_shared.get().scope_open = true;
	return transaction;
}

content_db::transaction_scope::transaction_scope(content_db& db): m_db{db}, m_transaction{open_on(db)} {}

content_db::transaction_scope::~transaction_scope()
{
	// Rolled back, not left to Wt. Wt::Dbo::Transaction's destructor COMMITS
	// an uncommitted transaction unless an exception is in flight, so a scope
	// whose owner returned early — or decided not to commit — would silently
	// persist its partial work. That is the entire failure this class exists
	// to prevent, so it must not be the default here.
	//
	// rollback() on an already-committed transaction is a no-op
	// (Transaction::rollback() checks isActive()), so this is safe after
	// commit() too. It is unconditionally safe only because open_on() refuses
	// to nest: for an INNER transaction, commit() leaves active_ set and this
	// rollback would tear down the outer one. There is no inner one to be.
	m_transaction->rollback();

	// The database has been rolled back; this session has not. Wt::Dbo caches
	// every object it has loaded, and a row that was removed inside the scope
	// stays cached in its removed state — so the next query maps the restored
	// database row back onto the dead cached object and drops it from the
	// result. Measured on a file-backed database: after an abandoned scope
	// that deleted a section, an INDEPENDENT connection saw the section (the
	// rollback worked) while this one saw none. Without this call the scope
	// would look like it had committed, from the only connection that matters.
	m_db.dbo().rereadAll();

	m_db.m_shared.get().scope_open = false;
}

void content_db::transaction_scope::commit()
{
	m_transaction->commit();
}

// Wt::Dbo's add() always issues its own id, so these go through raw SQL: an
// INSERT naming the id column explicitly is the only way to put a row back
// where it was. "version" is supplied explicitly for the same reason — the
// column is NOT NULL on all four tables and Wt::Dbo fills it in on its own
// INSERTs, so a hand-written one has to.
//
// Each checks the id is free first, inside the same transaction as the write.
// Note what that guard is and is not for: these tables declare
// `id integer primary key AUTOINCREMENT`, so SQLite does NOT hand a deleted
// row's id back out to the next insert — confirmed directly, not assumed.
// (delete_page's comment about sections "reappearing under whatever page next
// takes that id" overstates its hazard for the same reason.) So the collision
// this refuses cannot arise from ordinary content creation. It stays because
// restore is the ONLY insert in this class that chooses its own id, and an
// id chosen by a caller — a stale screen, a replayed request, a future
// caller — must never be allowed to overwrite a live row.
//
// The column lists are the persist() field names from the matching *_record
// (page.hpp, robot.hpp, sponsor.hpp, event.hpp) plus "id". A field added to a
// record without being added here restores as its default and silently loses
// data — which is why each of these has a round-trip test asserting the values
// come back, not merely that the row exists.

bool content_db::restore_page(const page_entry& e, long long id)
{
	db::read_then_write t{conn(), dbo()};
	if(dbo().find<page_record>().where("id = ?").bind(id).resultValue())
	{
		return false;
	}

	dbo()
	  .execute("insert into page (id, version, slug, title, nav_label, meta_description, nav_order, "
	           "published) values (?, 0, ?, ?, ?, ?, ?, ?)")
	  .bind(id)
	  .bind(e.slug)
	  .bind(e.title)
	  .bind(e.nav_label)
	  .bind(e.meta_description)
	  .bind(e.nav_order)
	  .bind(e.published);

	t.commit();
	return true;
}

bool content_db::restore_robot(const robot_entry& e, long long id)
{
	db::read_then_write t{conn(), dbo()};
	if(dbo().find<robot_record>().where("id = ?").bind(id).resultValue())
	{
		return false;
	}

	dbo()
	  .execute("insert into robot (id, version, year, name, slug, season, description, specs, "
	           "awards, hero_asset_key, published) values (?, 0, ?, ?, ?, ?, ?, ?, ?, ?, ?)")
	  .bind(id)
	  .bind(e.year)
	  .bind(e.name)
	  .bind(e.slug)
	  .bind(e.season)
	  .bind(e.description)
	  .bind(e.specs)
	  .bind(e.awards)
	  .bind(e.hero_asset_key)
	  .bind(e.published);

	t.commit();
	return true;
}

bool content_db::restore_sponsor(const sponsor_entry& e, long long id)
{
	db::read_then_write t{conn(), dbo()};
	if(dbo().find<sponsor_record>().where("id = ?").bind(id).resultValue())
	{
		return false;
	}

	dbo()
	  .execute("insert into sponsor (id, version, name, tier, url, logo_asset_key, sort_order, published) "
	           "values (?, 0, ?, ?, ?, ?, ?, ?)")
	  .bind(id)
	  .bind(e.name)
	  .bind(e.tier)
	  .bind(e.url)
	  .bind(e.logo_asset_key)
	  .bind(e.sort_order)
	  .bind(e.published);

	t.commit();
	return true;
}

bool content_db::restore_event(const event_entry& e, long long id)
{
	db::read_then_write t{conn(), dbo()};
	if(dbo().find<event_record>().where("id = ?").bind(id).resultValue())
	{
		return false;
	}

	dbo()
	  .execute("insert into event (id, version, title, starts_at, ends_at, location, description, "
	           "season, kind, published, all_day, has_end_time, has_end_date) "
	           "values (?, 0, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)")
	  .bind(id)
	  .bind(e.title)
	  .bind(e.starts_at)
	  .bind(e.ends_at)
	  .bind(e.location)
	  .bind(e.description)
	  .bind(e.season)
	  .bind(e.kind)
	  .bind(e.published)
	  .bind(e.all_day)
	  .bind(e.has_end_time)
	  .bind(e.has_end_date);

	t.commit();
	return true;
}

bool content_db::reorder_pages(const std::vector<long long>& ids_in_order)
{
	db::read_then_write t{conn(), dbo()};

	// Checked in full before anything is written, so a refusal leaves
	// nothing queued for the session's next transaction.
	auto                rows = dbo().find<page_record>().resultList();
	std::set<long long> stored;
	for(const auto& row: rows)
	{
		stored.insert(row.id());
	}
	const std::set<long long> given{ids_in_order.begin(), ids_in_order.end()};
	if(given.size() != ids_in_order.size() || given != stored)
	{
		return false;
	}
	int order = 0;
	for(const auto id: ids_in_order)
	{
		auto row                = dbo().find<page_record>().where("id = ?").bind(id).resultValue();
		row.modify()->nav_order = ++order;
	}
	t.commit();
	return true;
}

int content_db::sponsor_order_locked(long long sponsor_id, const std::string& tier)
{
	const auto row = dbo().find<sponsor_record>().where("id = ?").bind(sponsor_id).resultValue();
	if(!row)
	{
		return 0;
	}
	if(row->tier == tier)
	{
		return row->sort_order;
	}
	const int highest = dbo()
	                      .query<int>("select coalesce(max(sort_order), 0) from sponsor")
	                      .where("tier = ?")
	                      .bind(tier)
	                      .where("id <> ?")
	                      .bind(sponsor_id)
	                      .resultValue();
	return highest + 1;
}

int content_db::sponsor_order_for(long long sponsor_id, const std::string& tier)
{
	Wt::Dbo::Transaction t{dbo()};
	return sponsor_order_locked(sponsor_id, tier);
}

bool content_db::reorder_sponsors(const std::string& tier, const std::vector<long long>& ids_in_order)
{
	db::read_then_write t{conn(), dbo()};

	// Checked in full before anything is written, so a refusal leaves
	// nothing queued for the session's next transaction.
	auto                rows = dbo().find<sponsor_record>().where("tier = ?").bind(tier).resultList();
	std::set<long long> stored;
	for(const auto& row: rows)
	{
		stored.insert(row.id());
	}
	const std::set<long long> given{ids_in_order.begin(), ids_in_order.end()};
	if(stored.empty() || given.size() != ids_in_order.size() || given != stored)
	{
		return false;
	}
	int order = 0;
	for(const auto id: ids_in_order)
	{
		auto row                 = dbo().find<sponsor_record>().where("id = ?").bind(id).resultValue();
		row.modify()->sort_order = ++order;
	}
	t.commit();
	return true;
}
