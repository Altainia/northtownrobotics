#include "entity_snapshot.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Serializer.h>
#include <Wt/Json/Value.h>
#include <Wt/WDateTime.h>
#include <Wt/WString.h>

#include <algorithm>
#include <ranges>

#include "content/gallery_display.hpp"

namespace
{
	// Mirrors seed_loader.cpp's readers. Kept private here rather than
	// shared with it: the seed loader tolerates absent keys because a
	// fixture is hand-written, and a snapshot is machine-written, but both
	// must survive the same text.
	std::string get_string(const Wt::Json::Object& obj, const char* name)
	{
		return obj.contains(name) ? obj.get(name).toString().orIfNull("") : std::string{};
	}

	int get_int(const Wt::Json::Object& obj, const char* name)
	{
		return obj.contains(name) ? static_cast<int>(obj.get(name).toNumber().orIfNull(0)) : 0;
	}

	long long get_int64(const Wt::Json::Object& obj, const char* name)
	{
		return obj.contains(name) ? static_cast<long long>(obj.get(name).toNumber().orIfNull(0)) : 0;
	}

	bool get_bool(const Wt::Json::Object& obj, const char* name)
	{
		return obj.contains(name) ? obj.get(name).toBool().orIfNull(false) : false;
	}

	// A robot's, sponsor's or event's `published`, which every snapshot
	// this file writes carries.
	bool get_published(const Wt::Json::Object& obj)
	{
		return obj.contains("published") ? obj.get("published").toBool().orIfNull(true) : true;
	}

	// An absent or empty value stays an INVALID WDateTime rather than
	// becoming the epoch — an event with no end time is ordinary, and a
	// 1970 end date would render as a date range going backwards.
	Wt::WDateTime get_datetime(const Wt::Json::Object& obj, const char* name)
	{
		const auto text = get_string(obj, name);
		if(text.empty())
		{
			return {};
		}
		return Wt::WDateTime::fromString(text, admin::datetime_format);
	}

	std::string put_datetime(const Wt::WDateTime& value)
	{
		return value.isValid() ? value.toString(admin::datetime_format).toUTF8() : std::string{};
	}

	// Json::Value has no operator= for std::string directly — going through
	// it would need two implicit user-defined conversions (string ->
	// WString -> Value), which the compiler won't chain. Wrap explicitly,
	// same as the rest of the codebase does when handing a std::string to
	// a Wt API that wants a WString.
	Wt::Json::Value put_string(const std::string& value)
	{
		return Wt::Json::Value{Wt::WString::fromUTF8(value)};
	}

	// Parses `text` as a JSON object. nullopt for anything that is not
	// well-formed JSON, or that parses but is not an object at the root
	// (e.g. "[]") — a caller checking for a specific key would otherwise
	// see a missing key and read that as "absent, use the default", which
	// is exactly the silent-blanking failure mode this file exists to
	// avoid.
	std::optional<Wt::Json::Object> parse_object(const std::string& text)
	{
		try
		{
			Wt::Json::Object root;
			Wt::Json::parse(text, root);
			return root;
		}
		catch(const std::exception&)
		{
			return std::nullopt;
		}
	}

	// Every to_json output carries an "entity_kind" discriminator, and every
	// *_from_json checks it before touching any other field. Gating on a
	// data field instead (as the first version of this file did) breaks
	// the moment two entity types happen to share a field name — which
	// robot_entry and sponsor_entry already do ("name"), so
	// sponsor_from_json(to_json(some_robot)) parsed cleanly and returned a
	// fabricated sponsor. Task 11's revert picks the parser to call from a
	// stored entity_kind and writes the result straight to the live
	// database, so a wrong-type payload sailing through here is not a
	// cosmetic bug.
	//
	// Named "entity_kind" rather than "kind": event_entry already has its
	// own domain field called "kind" (the event's own category, e.g.
	// "competition"), and a discriminator that collided with it would
	// silently overwrite one or the other on serialise.
	bool has_entity_kind(const Wt::Json::Object& obj, admin::entity_kind kind)
	{
		return obj.contains("entity_kind") && get_string(obj, "entity_kind") == std::string(admin::to_string(kind));
	}

	Wt::Json::Object robot_to_object(const robot_entry& e)
	{
		Wt::Json::Object obj;
		obj["year"]           = e.year;
		obj["name"]           = put_string(e.name);
		obj["slug"]           = put_string(e.slug);
		obj["season"]         = put_string(e.season);
		obj["description"]    = put_string(e.description);
		obj["specs"]          = put_string(e.specs);
		obj["awards"]         = put_string(e.awards);
		obj["hero_asset_key"] = put_string(e.hero_asset_key);
		obj["published"]      = e.published;
		return obj;
	}

	robot_entry robot_from_object(const Wt::Json::Object& obj)
	{
		robot_entry e;
		e.year           = get_int(obj, "year");
		e.name           = get_string(obj, "name");
		e.slug           = get_string(obj, "slug");
		e.season         = get_string(obj, "season");
		e.description    = get_string(obj, "description");
		e.specs          = get_string(obj, "specs");
		e.awards         = get_string(obj, "awards");
		e.hero_asset_key = get_string(obj, "hero_asset_key");
		e.published      = get_published(obj);
		return e;
	}
} // namespace

namespace admin
{
	std::string_view to_string(entity_kind kind)
	{
		switch(kind)
		{
		case entity_kind::page:
			return "page";
		case entity_kind::robot:
			return "robot";
		case entity_kind::sponsor:
			return "sponsor";
		case entity_kind::event:
			return "event";
		}
		return "";
	}

	std::optional<entity_kind> entity_kind_from_string(std::string_view text)
	{
		if(text == "page")
		{
			return entity_kind::page;
		}
		if(text == "robot")
		{
			return entity_kind::robot;
		}
		if(text == "sponsor")
		{
			return entity_kind::sponsor;
		}
		if(text == "event")
		{
			return entity_kind::event;
		}
		return std::nullopt;
	}

	// A page's snapshot, its order written or not (to_draft_json).
	static std::string page_json(const page_snapshot& snap, bool with_order)
	{
		Wt::Json::Object page_obj;
		page_obj["slug"]             = put_string(snap.page.slug);
		page_obj["title"]            = put_string(snap.page.title);
		page_obj["nav_label"]        = put_string(snap.page.nav_label);
		page_obj["meta_description"] = put_string(snap.page.meta_description);
		if(with_order)
		{
			page_obj["nav_order"] = snap.page.nav_order;
		}
		page_obj["published"] = snap.page.published;

		Wt::Json::Array sections;
		for(const auto& section: snap.sections)
		{
			Wt::Json::Object section_obj;
			// The section's identity, so a draft can name a section that
			// already exists. A revert ignores it: it restores content, not
			// identities.
			section_obj["id"]        = static_cast<int64_t>(section.id);
			section_obj["ordinal"]   = section.ordinal;
			section_obj["type"]      = put_string(section.type);
			section_obj["heading"]   = put_string(section.heading);
			section_obj["body"]      = put_string(section.body);
			section_obj["asset_key"] = put_string(section.asset_key);
			// Only a gallery's: every other type has none to say, and the
			// fixtures (content/*.json, which an export writes) stay as they were.
			if(section.type == "gallery")
			{
				section_obj["gallery_display"] = put_string(content::normalize_gallery_display(section.gallery_display));
			}
			sections.push_back(Wt::Json::Value{section_obj});
		}

		Wt::Json::Object root;
		root["entity_kind"] = put_string(std::string(to_string(entity_kind::page)));
		root["page"]        = page_obj;
		root["sections"]    = sections;
		return Wt::Json::serialize(root);
	}

	std::string to_json(const page_snapshot& snap)
	{
		return page_json(snap, true);
	}

	std::string to_draft_json(const page_snapshot& snap)
	{
		return page_json(snap, false);
	}

	std::string to_json(const robot_entry& e)
	{
		auto obj           = robot_to_object(e);
		obj["entity_kind"] = put_string(std::string(to_string(entity_kind::robot)));
		return Wt::Json::serialize(obj);
	}

	// A sponsor's snapshot, its order written or not (to_draft_json).
	static std::string sponsor_json(const sponsor_entry& e, bool with_order)
	{
		Wt::Json::Object obj;
		obj["entity_kind"]    = put_string(std::string(to_string(entity_kind::sponsor)));
		obj["name"]           = put_string(e.name);
		obj["tier"]           = put_string(e.tier);
		obj["url"]            = put_string(e.url);
		obj["logo_asset_key"] = put_string(e.logo_asset_key);
		if(with_order)
		{
			obj["sort_order"] = e.sort_order;
		}
		obj["published"] = e.published;
		return Wt::Json::serialize(obj);
	}

	std::string to_json(const sponsor_entry& e)
	{
		return sponsor_json(e, true);
	}

	std::string to_draft_json(const sponsor_entry& e)
	{
		return sponsor_json(e, false);
	}

	std::string to_draft_json(const robot_entry& e)
	{
		return to_json(e);
	}

	std::string to_json(const event_entry& e)
	{
		Wt::Json::Object obj;
		obj["entity_kind"]  = put_string(std::string(to_string(entity_kind::event)));
		obj["title"]        = put_string(e.title);
		obj["starts_at"]    = put_string(put_datetime(e.starts_at));
		obj["ends_at"]      = put_string(put_datetime(e.ends_at));
		obj["location"]     = put_string(e.location);
		obj["description"]  = put_string(e.description);
		obj["season"]       = e.season;
		obj["kind"]         = put_string(e.kind);
		obj["published"]    = e.published;
		obj["all_day"]      = e.all_day;
		obj["has_end_time"] = e.has_end_time;
		obj["has_end_date"] = e.has_end_date;
		return Wt::Json::serialize(obj);
	}

	std::string to_draft_json(const event_entry& e)
	{
		return to_json(e);
	}

	std::optional<page_snapshot> page_from_json(const std::string& text)
	{
		const auto root = parse_object(text);
		if(!root.has_value() || !has_entity_kind(*root, entity_kind::page) || !root->contains("page"))
		{
			return std::nullopt;
		}

		page_snapshot           snap;
		const Wt::Json::Object& page_obj = root->get("page");
		snap.page.slug                   = get_string(page_obj, "slug");
		snap.page.title                  = get_string(page_obj, "title");
		snap.page.nav_label              = get_string(page_obj, "nav_label");
		snap.page.meta_description       = get_string(page_obj, "meta_description");
		snap.page.nav_order              = get_int(page_obj, "nav_order");
		snap.page.published              = get_bool(page_obj, "published");

		if(root->contains("sections"))
		{
			const Wt::Json::Array& sections = root->get("sections");
			for(const Wt::Json::Value& value: sections)
			{
				const Wt::Json::Object& section_obj = value;

				section_entry section;
				section.id        = get_int64(section_obj, "id");
				section.ordinal   = get_int(section_obj, "ordinal");
				section.type      = get_string(section_obj, "type");
				section.heading   = get_string(section_obj, "heading");
				section.body      = get_string(section_obj, "body");
				section.asset_key = get_string(section_obj, "asset_key");
				// Written only for a gallery section; absent reads as automatic.
				section.gallery_display = content::normalize_gallery_display(get_string(section_obj, "gallery_display"));
				snap.sections.push_back(std::move(section));
			}
		}

		// A revert writes these straight back, so a snapshot that lost the
		// ordering would silently reorder a page on restore.
		std::ranges::sort(snap.sections,
		                  [](const section_entry& a, const section_entry& b) { return a.ordinal < b.ordinal; });

		return snap;
	}

	std::optional<robot_entry> robot_from_json(const std::string& text)
	{
		const auto root = parse_object(text);
		if(!root.has_value() || !has_entity_kind(*root, entity_kind::robot) || !root->contains("slug"))
		{
			return std::nullopt;
		}
		return robot_from_object(*root);
	}

	std::optional<sponsor_entry> sponsor_from_json(const std::string& text)
	{
		const auto root = parse_object(text);
		if(!root.has_value() || !has_entity_kind(*root, entity_kind::sponsor) || !root->contains("name"))
		{
			return std::nullopt;
		}

		sponsor_entry e;
		e.name           = get_string(*root, "name");
		e.tier           = get_string(*root, "tier");
		e.url            = get_string(*root, "url");
		e.logo_asset_key = get_string(*root, "logo_asset_key");
		e.sort_order     = get_int(*root, "sort_order");
		e.published      = get_published(*root);
		return e;
	}

	std::optional<event_entry> event_from_json(const std::string& text)
	{
		const auto root = parse_object(text);
		if(!root.has_value() || !has_entity_kind(*root, entity_kind::event) || !root->contains("title"))
		{
			return std::nullopt;
		}

		event_entry e;
		e.title       = get_string(*root, "title");
		e.starts_at   = get_datetime(*root, "starts_at");
		e.ends_at     = get_datetime(*root, "ends_at");
		e.location    = get_string(*root, "location");
		e.description = get_string(*root, "description");
		e.season      = get_int(*root, "season");
		e.kind        = get_string(*root, "kind");
		e.published   = get_published(*root);
		// event_to_json writes all three, always.
		e.all_day      = get_bool(*root, "all_day");
		e.has_end_time = get_bool(*root, "has_end_time");
		e.has_end_date = get_bool(*root, "has_end_date");
		return e;
	}
} // namespace admin
