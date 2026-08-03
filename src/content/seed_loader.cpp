#include "seed_loader.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Value.h>
#include <Wt/WDateTime.h>

#include <fstream>
#include <optional>
#include <set>
#include <sstream>

#include "paths.hpp"

namespace
{
	std::string get_string(const Wt::Json::Object& obj, const char* name)
	{
		return obj.contains(name) ? obj.get(name).toString().orIfNull("") : std::string{};
	}

	int get_int(const Wt::Json::Object& obj, const char* name)
	{
		return obj.contains(name) ? static_cast<int>(obj.get(name).toNumber().orIfNull(0)) : 0;
	}

	bool get_bool(const Wt::Json::Object& obj, const char* name)
	{
		return obj.contains(name) ? obj.get(name).toBool().orIfNull(false) : false;
	}

	// Fixtures use "YYYY-MM-DDTHH:MM" so they stay readable in a diff.
	Wt::WDateTime get_datetime(const Wt::Json::Object& obj, const char* name)
	{
		const auto text = get_string(obj, name);
		if(text.empty())
		{
			return {};
		}
		return Wt::WDateTime::fromString(text, "yyyy-MM-ddTHH:mm");
	}

	// Returns nothing when the file is absent; records an error when it is
	// present but unparseable.
	std::optional<Wt::Json::Object> read_json(const std::filesystem::path& path,
	                                          std::vector<std::string>&    errors,
	                                          bool                         required)
	{
		if(!std::filesystem::exists(path))
		{
			if(required)
			{
				errors.push_back("content: required fixture missing: " + path.string());
			}
			return std::nullopt;
		}

		std::string       text;
		std::ifstream     in{path};
		std::stringstream buffer;
		buffer << in.rdbuf();
		text = buffer.str();

		Wt::Json::Object root;
		try
		{
			Wt::Json::parse(text, root);
		}
		catch(const std::exception& e)
		{
			errors.push_back("content: " + path.filename().string() + " is not valid JSON: " + e.what());
			return std::nullopt;
		}
		return root;
	}

	// Path segments Wt's own httpd claims for something other than a content
	// page: the media resource is mounted at paths::media_prefix ("/asset/"
	// — deliberately not "/media/", which is a real page on the live site
	// this project recreates), robot pages live under "/robots/", claim links
	// live under "/claim/", and the docroot serves "/css", "/js", "/fonts",
	// "/wt-resources" directly (see README.md's docroot allow-list). A page
	// whose slug matches one of these is not merely a bad idea — Task 20's
	// e2e suite found that Wt's built-in httpd answers a bare request under a
	// mounted resource's prefix with its own generic 404 before the request
	// ever reaches the application, so a page seeded with that slug is
	// unreachable by URL no matter what published says.
	//
	// The media and claim entries are derived from paths::media_prefix and
	// paths::claim_prefix rather than written out as "asset"/"claim" a second
	// time: this list already drifted out of sync with the media constant
	// once in this branch, and a literal is how it drifted.
	bool is_reserved_slug(const std::string& slug)
	{
		static const std::string media_slug = [] {
			std::string_view sv{paths::media_prefix};
			return std::string{paths::take_segment(sv)};
		}();
		static const std::string claim_slug = [] {
			std::string_view sv{paths::claim_prefix};
			return std::string{paths::take_segment(sv)};
		}();
		static const std::set<std::string> reserved{
		  media_slug, claim_slug, "robots", "css", "js", "fonts", "wt-resources"};
		return reserved.contains(slug);
	}
} // namespace

namespace content
{
	seed_result seed_from_directory(content_db& db, const std::filesystem::path& dir)
	{
		seed_result result;

		// Idempotence: a populated database is authoritative.
		if(db.page_count() > 0)
		{
			return result;
		}

		// Parse and validate EVERYTHING before writing anything.
		//
		// add_page and add_section each commit their own transaction, so
		// inserting as we parse would leave earlier rows committed when a later
		// entry turns out to be invalid. The guard above then makes that partial
		// state permanent — the next start sees page_count() > 0 and skips
		// seeding entirely, so the operator's fix never takes effect and the
		// only recovery is deleting the database file. Staging first means a bad
		// fixture leaves the database genuinely untouched, and a corrected
		// fixture seeds cleanly on the next start.
		struct staged_page
		{
			page_entry                 page;
			std::vector<section_entry> sections;
		};
		std::vector<staged_page>   staged_pages;
		std::vector<robot_entry>   staged_robots;
		std::vector<sponsor_entry> staged_sponsors;
		std::vector<event_entry>   staged_events;

		if(const auto root = read_json(dir / "pages.json", result.errors, true); root.has_value())
		{
			if(root->contains("pages"))
			{
				const Wt::Json::Array& pages = root->get("pages");
				for(const Wt::Json::Value& value: pages)
				{
					const Wt::Json::Object& obj = value;

					staged_page entry;
					entry.page.slug             = get_string(obj, "slug");
					entry.page.title            = get_string(obj, "title");
					entry.page.nav_label        = get_string(obj, "nav_label");
					entry.page.meta_description = get_string(obj, "meta_description");
					entry.page.nav_order        = get_int(obj, "nav_order");
					entry.page.published        = get_bool(obj, "published");

					if(entry.page.slug.empty())
					{
						result.errors.push_back("content: page with no slug in pages.json");
						continue;
					}
					if(is_reserved_slug(entry.page.slug))
					{
						result.errors.push_back("content: page '" + entry.page.slug +
						                        "' uses a slug reserved for static/media routing and would be "
						                        "unreachable by URL");
						continue;
					}
					// The title becomes the page's only <h1>. An empty one is an
					// axe-core empty-heading violation, so it is rejected here
					// rather than shipped to a page nobody looks at.
					if(entry.page.title.empty())
					{
						result.errors.push_back("content: page '" + entry.page.slug + "' has no title");
						continue;
					}

					if(obj.contains("sections"))
					{
						const Wt::Json::Array& sections = obj.get("sections");
						int                    ordinal  = 0;
						for(const Wt::Json::Value& section_value: sections)
						{
							const Wt::Json::Object& section_obj = section_value;

							section_entry section;
							section.ordinal   = ++ordinal;
							section.type      = get_string(section_obj, "type");
							section.heading   = get_string(section_obj, "heading");
							section.body      = get_string(section_obj, "body");
							section.asset_key = get_string(section_obj, "asset_key");

							if(section.type.empty())
							{
								result.errors.push_back("content: page '" + entry.page.slug + "' has a section with no type");
								continue;
							}

							entry.sections.push_back(std::move(section));
						}
					}

					staged_pages.push_back(std::move(entry));
				}
			}
		}

		if(const auto root = read_json(dir / "robots.json", result.errors, false); root.has_value())
		{
			if(root->contains("robots"))
			{
				const Wt::Json::Array& robots = root->get("robots");
				for(const Wt::Json::Value& value: robots)
				{
					const Wt::Json::Object& obj = value;

					robot_entry robot;
					robot.year           = get_int(obj, "year");
					robot.name           = get_string(obj, "name");
					robot.slug           = get_string(obj, "slug");
					robot.season         = get_string(obj, "season");
					robot.description    = get_string(obj, "description");
					robot.specs          = get_string(obj, "specs");
					robot.awards         = get_string(obj, "awards");
					robot.hero_asset_key = get_string(obj, "hero_asset_key");

					if(robot.slug.empty() || robot.name.empty())
					{
						result.errors.push_back("content: robot with no slug or name in robots.json");
						continue;
					}

					staged_robots.push_back(std::move(robot));
				}
			}
		}

		if(const auto root = read_json(dir / "sponsors.json", result.errors, false); root.has_value())
		{
			if(root->contains("sponsors"))
			{
				const Wt::Json::Array& sponsors = root->get("sponsors");
				for(const Wt::Json::Value& value: sponsors)
				{
					const Wt::Json::Object& obj = value;

					sponsor_entry sponsor;
					sponsor.name           = get_string(obj, "name");
					sponsor.tier           = get_string(obj, "tier");
					sponsor.url            = get_string(obj, "url");
					sponsor.logo_asset_key = get_string(obj, "logo_asset_key");
					sponsor.sort_order     = get_int(obj, "sort_order");

					if(sponsor.name.empty())
					{
						result.errors.push_back("content: sponsor with no name in sponsors.json");
						continue;
					}

					staged_sponsors.push_back(std::move(sponsor));
				}
			}
		}

		if(const auto root = read_json(dir / "events.json", result.errors, false); root.has_value())
		{
			if(root->contains("events"))
			{
				const Wt::Json::Array& events = root->get("events");
				for(const Wt::Json::Value& value: events)
				{
					const Wt::Json::Object& obj = value;

					event_entry event;
					event.title       = get_string(obj, "title");
					event.starts_at   = get_datetime(obj, "starts_at");
					event.ends_at     = get_datetime(obj, "ends_at");
					event.location    = get_string(obj, "location");
					event.description = get_string(obj, "description");
					event.season      = get_int(obj, "season");
					event.kind        = get_string(obj, "kind");

					if(event.title.empty())
					{
						result.errors.push_back("content: event with no title in events.json");
						continue;
					}

					staged_events.push_back(std::move(event));
				}
			}
		}

		// Nothing is written if anything at all was wrong.
		if(!result.errors.empty())
		{
			return result;
		}

		for(const auto& entry: staged_pages)
		{
			const auto page_id = db.add_page(entry.page);
			++result.pages;

			for(auto section: entry.sections)
			{
				section.page_id = page_id;
				db.add_section(section);
				++result.sections;
			}
		}
		for(const auto& robot: staged_robots)
		{
			db.add_robot(robot);
			++result.robots;
		}
		for(const auto& sponsor: staged_sponsors)
		{
			db.add_sponsor(sponsor);
			++result.sponsors;
		}
		for(const auto& event: staged_events)
		{
			db.add_event(event);
			++result.events;
		}

		return result;
	}
} // namespace content
