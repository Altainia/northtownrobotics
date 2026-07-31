#include "seed_loader.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Value.h>
#include <Wt/WDateTime.h>

#include <fstream>
#include <optional>
#include <sstream>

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

		if(const auto root = read_json(dir / "pages.json", result.errors, true); root.has_value())
		{
			if(root->contains("pages"))
			{
				const Wt::Json::Array& pages = root->get("pages");
				for(const Wt::Json::Value& value: pages)
				{
					const Wt::Json::Object& obj = value;

					page_entry page;
					page.slug             = get_string(obj, "slug");
					page.title            = get_string(obj, "title");
					page.nav_label        = get_string(obj, "nav_label");
					page.meta_description = get_string(obj, "meta_description");
					page.nav_order        = get_int(obj, "nav_order");
					page.published        = get_bool(obj, "published");

					if(page.slug.empty())
					{
						result.errors.push_back("content: page with no slug in pages.json");
						continue;
					}

					const auto page_id = db.add_page(page);
					++result.pages;

					if(!obj.contains("sections"))
					{
						continue;
					}

					const Wt::Json::Array& sections = obj.get("sections");
					int                    ordinal  = 0;
					for(const Wt::Json::Value& section_value: sections)
					{
						const Wt::Json::Object& section_obj = section_value;

						section_entry section;
						section.page_id   = page_id;
						section.ordinal   = ++ordinal;
						section.type      = get_string(section_obj, "type");
						section.heading   = get_string(section_obj, "heading");
						section.body      = get_string(section_obj, "body");
						section.asset_key = get_string(section_obj, "asset_key");

						db.add_section(section);
						++result.sections;
					}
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

					db.add_robot(robot);
					++result.robots;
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

					db.add_sponsor(sponsor);
					++result.sponsors;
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

					db.add_event(event);
					++result.events;
				}
			}
		}

		return result;
	}
} // namespace content
