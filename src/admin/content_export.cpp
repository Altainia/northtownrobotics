#include "content_export.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Serializer.h>
#include <Wt/Json/Value.h>
#include <Wt/WDateTime.h>

#include <algorithm>
#include <ranges>
#include <exception>
#include <fstream>
#include <system_error>

#include "admin/entity_snapshot.hpp"
#include "text.hpp"

namespace
{
	// The object a to_json() string describes.
	//
	// The export goes back through entity_snapshot's writers rather than
	// growing a second serialiser beside them, and those return text, so the
	// text is parsed back. That costs a parse per row and buys the thing worth
	// having: one place decides what a tier-1 entity's fields are called. A
	// fixture whose field names had drifted from a revision snapshot's would
	// be misread by exactly the code that has to agree with it — seed_loader
	// reads both, and it reads a fixed named list, so a renamed field does not
	// fail, it silently comes back empty.
	//
	// Throws Wt::Json::ParseError only if entity_snapshot emitted something
	// that is not JSON, which is a bug rather than a runtime condition;
	// export_content catches it so that bug surfaces as an error message
	// rather than as a 500 out of a Wt event handler.
	Wt::Json::Object object_of(const std::string& text)
	{
		Wt::Json::Object obj;
		Wt::Json::parse(text, obj);
		return obj;
	}

	// One page in the shape seed_loader.cpp reads.
	//
	// to_json's shape is a snapshot's, not a fixture's: it nests the page's
	// own fields under "page" and puts "sections" beside them, because
	// admin::revert_to restores the pair as one unit and reverting a section
	// independently of the page that orders it produces states that never
	// existed. A fixture puts the page's fields at the top level with
	// "sections" among them. Flattening here is what keeps entity_snapshot the
	// only writer while still emitting what the reader expects.
	Wt::Json::Object fixture_page(const admin::page_snapshot& snapshot)
	{
		const auto              root = object_of(admin::to_json(snapshot));
		const Wt::Json::Object& page = root.get("page");

		Wt::Json::Object out = page;
		// Carried through deliberately. Every to_json emits this
		// discriminator, an exported robot/sponsor/event object therefore has
		// one, and a page without one would be the odd entry out in a
		// directory a person reads by hand. seed_loader.cpp ignores it: it
		// reads a fixed named list per entity and never enumerates keys.
		out["entity_kind"] = root.get("entity_kind");
		// A snapshot names its sections' ids; a fixture names no identities, and
		// the same content inserted in a different order must export the same
		// bytes, so the key is left out.
		Wt::Json::Array sections = root.get("sections");
		for(Wt::Json::Value& value: sections)
		{
			Wt::Json::Object section = value;
			section.erase("id");
			value = Wt::Json::Value{section};
		}
		out["sections"] = sections;
		return out;
	}

	// A sortable key for a datetime that may be invalid.
	//
	// An event with no valid starts_at is not supposed to exist, but nothing
	// in the schema forbids one, and comparing WDateTime values when one is
	// invalid is not defined to give a total order. Export ordering is what
	// byte equality rests on, so it cannot depend on that. The format is
	// yyyy-MM-ddTHH:mm, where lexicographic order is chronological order, and
	// an invalid value sorts first — consistently.
	std::string time_key(const Wt::WDateTime& value)
	{
		return value.isValid() ? value.toString(admin::datetime_format).toUTF8() : std::string{};
	}

	std::string serialise_collection(const char* key, const Wt::Json::Array& rows)
	{
		Wt::Json::Object root;
		root[key] = rows;
		// Trailing newline, which Json::serialize does not add. Every
		// hand-written fixture in content/ ends with one, and a file that does
		// not shows up in `git diff` as "\ No newline at end of file" on every
		// export — noise on top of a diff a coach is meant to read before
		// committing it.
		return Wt::Json::serialize(root) + "\n";
	}

	// How many rows an already-present fixture file's `key` collection holds.
	//
	// Zero for every kind of "cannot tell" as well as for a genuinely empty
	// one: no file, unreadable, not JSON, no such key. The caller tests `> 0`
	// and treats unknown and empty alike, which is the answer that keeps a
	// damaged fixture directory repairable — a truncated file that made this
	// function refuse would mean the obvious recovery, exporting over it, could
	// never be performed. An earlier version returned -1 for those cases and
	// said the distinction mattered; it does not, because nothing downstream
	// can tell -1 from 0, and a mutation swapping them killed no test.
	int existing_row_count(const std::filesystem::path& path, const std::string& key)
	{
		std::error_code ec;
		if(!std::filesystem::is_regular_file(path, ec))
		{
			return 0;
		}

		// The one caller that genuinely cares which failure it got: a file it
		// cannot open is 0, distinct from a file whose JSON does not hold the
		// key. text::read_file returns nullopt for the first.
		const auto contents = text::read_file(path);
		if(!contents)
		{
			return 0;
		}

		try
		{
			Wt::Json::Object root;
			Wt::Json::parse(*contents, root);
			if(!root.contains(key))
			{
				return 0;
			}
			const Wt::Json::Array& rows = root.get(key);
			return static_cast<int>(rows.size());
		}
		catch(const std::exception&)
		{
			return 0;
		}
	}

	// Write `text` to `temp` and rename it onto `target`.
	//
	// The rename is the point. Writing straight to `target` means a failure
	// half-way through — a full disk, a crash — leaves a truncated fixture,
	// and a truncated fixture is worse than no fixture at all: seed_loader
	// treats a missing pages.json as a hard error, but a half-written one is
	// simply invalid JSON, which is only marginally louder, and a half-written
	// robots.json is *optional* and would seed a partial robot list without
	// complaint.
	bool write_atomically(const std::filesystem::path& temp,
	                      const std::filesystem::path& target,
	                      const std::string&           text,
	                      std::vector<std::string>&    errors)
	{
		{
			std::ofstream out{temp, std::ios::binary | std::ios::trunc};
			out << text;
			out.flush();
			if(!out)
			{
				errors.push_back("content: could not write '" + temp.string() + "'; nothing was exported to '" +
				                 target.string() + "'");
				out.close();
				std::error_code cleanup;
				std::filesystem::remove(temp, cleanup);
				return false;
			}
		}

		std::error_code ec;
		std::filesystem::rename(temp, target, ec);
		if(ec)
		{
			errors.push_back("content: could not replace '" + target.string() + "': " + ec.message());
			// The temp file goes too. Leaving it behind puts a file that looks
			// like a fixture next to the fixtures, and the next person to look
			// in this directory has no way to tell it apart from one.
			std::error_code cleanup;
			std::filesystem::remove(temp, cleanup);
			return false;
		}
		return true;
	}
} // namespace

namespace admin
{
	serialised_content serialise_content(content_db& db)
	{
		serialised_content out;

		// ── Pages ────────────────────────────────────────────────────────────
		// Drafts included. load_pages(true) would drop every unpublished page
		// from the export, and re-seeding from that export would delete them —
		// silently, because a page that is not on the public site is a page
		// nobody notices is gone.
		auto pages = db.load_pages(false);
		std::ranges::sort(pages,
		          [](const page_entry& a, const page_entry& b)
		          {
			          // Slug breaks the tie, and it has to: nav_order is not
			          // unique, and an unpublished page's is routinely 0, so
			          // nav_order alone leaves the order of several pages to
			          // whatever SQLite happened to return this time.
			          if(a.nav_order != b.nav_order)
			          {
				          return a.nav_order < b.nav_order;
			          }
			          return a.slug < b.slug;
		          });

		Wt::Json::Array page_rows;
		for(const auto& page: pages)
		{
			page_snapshot snapshot;
			snapshot.page     = page;
			snapshot.sections = db.load_sections(page.id);

			// Duplicates load_sections' own `ORDER BY ordinal`, deliberately.
			//
			// No test can tell this line from its absence, and that is worth
			// saying rather than leaving for the next person to rediscover:
			// the comparator is identical to the query's, so removing it
			// changes no output and kills no test (verified by mutation). It
			// stays because byte equality is this file's contract and it must
			// not rest on an ORDER BY in another file that nobody would think
			// to check before changing. The same note applies to the sponsors
			// sort below; the robots and events sorts differ from their
			// queries and are pinned by
			// `the exported order is the exporter's, not the query's`.
			std::ranges::stable_sort(snapshot.sections,
			                 [](const section_entry& a, const section_entry& b)
			                 {
				                 return a.ordinal < b.ordinal;
			                 });

			// Renumbered 1..n rather than exported as stored. seed_loader
			// derives a section's ordinal from its position in the array and
			// ignores the value in the file, so a page whose ordinals had gaps
			// (5, 9 — reachable, because the editor lets a coach type one)
			// would export as 5, 9, seed as 1, 2, and export again as 1, 2.
			// The round trip would not be a round trip, and the byte-equality
			// check is the only thing that would ever say so.
			int ordinal = 0;
			for(auto& section: snapshot.sections)
			{
				section.ordinal = ++ordinal;
			}

			page_rows.push_back(Wt::Json::Value{fixture_page(snapshot)});
		}
		out.pages = static_cast<int>(pages.size());
		out.files.push_back({"pages.json", "pages", serialise_collection("pages", page_rows), out.pages});

		// ── Robots ───────────────────────────────────────────────────────────
		auto robots = db.load_robots();
		std::ranges::sort(robots,
		          [](const robot_entry& a, const robot_entry& b)
		          {
			          // Newest year first, matching load_robots() and the
			          // public robots page. Two robots in one year is ordinary
			          // — an FRC and an FTC build — so the slug breaks the tie.
			          if(a.year != b.year)
			          {
				          return a.year > b.year;
			          }
			          return a.slug < b.slug;
		          });

		Wt::Json::Array robot_rows;
		for(const auto& robot: robots)
		{
			robot_rows.push_back(Wt::Json::Value{object_of(to_json(robot))});
		}
		out.robots = static_cast<int>(robots.size());
		out.files.push_back({"robots.json", "robots", serialise_collection("robots", robot_rows), out.robots});

		// ── Sponsors ─────────────────────────────────────────────────────────
		auto sponsors = db.load_sponsors_all();
		// stable_sort, not sort, and the difference is observable. The
		// comparator's three keys are the same three load_sponsors_all orders
		// by, so with distinct keys this duplicates the query and no test can
		// tell it from its absence. But two sponsors sharing tier, sort_order
		// AND name are ordered by the query and merely permuted by an unstable
		// sort, which is a byte-equality break introduced by the very line
		// meant to guarantee byte equality. libstdc++ hides it below 17
		// elements (insertion sort) and the site ships 18 sponsors with no full
		// tie, so it is not reachable today — which is exactly why it would
		// have been found the hard way. See the note on the sections sort above
		// for why the line stays at all.
		std::ranges::stable_sort(sponsors,
		          [](const sponsor_entry& a, const sponsor_entry& b)
		          {
			          // Tier, then position within it, then name. sort_order
			          // restarts at 1 in every tier and is not unique even
			          // there — content/sponsors.json already ships duplicates
			          // across tiers — so all three are needed.
			          if(a.tier != b.tier)
			          {
				          return a.tier < b.tier;
			          }
			          if(a.sort_order != b.sort_order)
			          {
				          return a.sort_order < b.sort_order;
			          }
			          return a.name < b.name;
		          });

		Wt::Json::Array sponsor_rows;
		for(const auto& sponsor: sponsors)
		{
			sponsor_rows.push_back(Wt::Json::Value{object_of(to_json(sponsor))});
		}
		out.sponsors = static_cast<int>(sponsors.size());
		out.files.push_back(
		  {"sponsors.json", "sponsors", serialise_collection("sponsors", sponsor_rows), out.sponsors});

		// ── Events ───────────────────────────────────────────────────────────
		auto events = db.load_events_all();
		std::ranges::sort(events,
		          [](const event_entry& a, const event_entry& b)
		          {
			          const auto a_key = time_key(a.starts_at);
			          const auto b_key = time_key(b.starts_at);
			          if(a_key != b_key)
			          {
				          return a_key < b_key;
			          }
			          // Two events can start at the same minute — a regional
			          // and an outreach shift on one Saturday morning — and a
			          // season has no ordering of its own.
			          return a.title < b.title;
		          });

		Wt::Json::Array event_rows;
		for(const auto& event: events)
		{
			event_rows.push_back(Wt::Json::Value{object_of(to_json(event))});
		}
		out.events = static_cast<int>(events.size());
		out.files.push_back({"events.json", "events", serialise_collection("events", event_rows), out.events});

		return out;
	}

	export_result export_content(content_db& db, const std::filesystem::path& dir)
	{
		export_result result;

		// Everything is serialised before anything is written, so a failure in
		// the serialiser cannot leave a directory holding some new files and
		// some old ones.
		serialised_content content;
		try
		{
			content = serialise_content(db);
		}
		catch(const std::exception& e)
		{
			result.errors.push_back(std::string{"content: nothing was exported; the content could not be "
			                                    "serialized: "} +
			                        e.what());
			return result;
		}

		// create_directories rather than a bare existence check: exporting to
		// a directory that is not there yet is the ordinary first run, and an
		// operator who has to mkdir before every export will eventually export
		// into a typo instead.
		std::error_code ec;
		std::filesystem::create_directories(dir, ec);
		if(!std::filesystem::is_directory(dir))
		{
			// The path is in the message. An export that fails without saying
			// where sends a coach looking in the wrong directory — and the
			// destination is derived from --approot, which is exactly the
			// thing they are most likely to have got wrong.
			result.errors.push_back("content: cannot export to '" + dir.string() +
			                        "': it is not a directory and could not be created" +
			                        (ec ? " (" + ec.message() + ")" : ""));
			return result;
		}

		// An empty collection must not silently empty a populated one.
		//
		// Applied PER COLLECTION, not to pages alone. The first version of this
		// guard asked only "does the database have zero pages", which was the
		// exact condition of the reproduction it was written for and left the
		// wider class of the same failure wide open: a source database with one
		// page and no robots — a staging instance, a partially-seeded database,
		// an --approot one directory off — passed the pages check and then
		// emptied robots.json, sponsors.json and events.json, reporting success
		// with exit 0. The collections are independent, so the question has to
		// be asked of each of them independently.
		//
		// Each check is a CONJUNCTION, and each half of it on its own would be
		// wrong. "Refuse an empty collection" would block the bootstrap case —
		// content/events.json is an empty collection, checked in, and this
		// function's own test suite exports empty databases. "Refuse to
		// overwrite an existing file" would block every ordinary export, which
		// is the whole point of the command. Together they are narrower than
		// either: zero rows written over a file that currently describes some.
		//
		// There is no legitimate workflow on the far side of it. A fixture that
		// lost its robots cannot restore the robots it replaced, and
		// seed_from_directory will not re-read it on a populated database
		// anyway.
		//
		// Every offending collection is reported, not just the first. An
		// operator who fixed one refusal only to hit the next would reasonably
		// conclude the command was broken rather than that their --approot was.
		for(const auto& file: content.files)
		{
			const auto path = dir / file.name;
			if(const auto already = existing_row_count(path, file.key); file.rows == 0 && already > 0)
			{
				result.errors.push_back("content: refusing to export 0 " + file.key + " over '" + path.string() +
				                        "', which currently describes " + std::to_string(already) +
				                        ". Nothing was written. This almost always means the source database is the "
				                        "wrong one — check --approot. To empty the fixtures deliberately, delete "
				                        "them first.");
			}
		}
		if(!result.errors.empty())
		{
			return result;
		}

		for(const auto& file: content.files)
		{
			// The temp name carries no pid or random suffix. Two exports
			// running at once against one directory would race, but they are
			// exports of the same database and write the same bytes, and the
			// rename is atomic either way; a unique name would only trade that
			// harmless race for a directory full of orphaned temp files
			// whenever one of them died.
			if(!write_atomically(dir / (file.name + ".tmp"), dir / file.name, file.text, result.errors))
			{
				// Stop at the first failure rather than pressing on. The
				// files that already landed are whole; carrying on would only
				// add more ways for this directory to end up describing a
				// database state that never existed.
				return result;
			}
		}

		result.pages    = content.pages;
		result.robots   = content.robots;
		result.sponsors = content.sponsors;
		result.events   = content.events;
		return result;
	}
} // namespace admin
