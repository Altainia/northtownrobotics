#include "draft_payload.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Serializer.h>
#include <Wt/Json/Value.h>
#include <Wt/WString.h>

namespace admin
{
	namespace
	{
		Wt::Json::Value put_string(const std::string& value)
		{
			return Wt::Json::Value{Wt::WString::fromUTF8(value)};
		}

		std::string get_string(const Wt::Json::Object& obj, const char* name)
		{
			return obj.contains(name) ? obj.get(name).toString().orIfNull("") : std::string{};
		}

		bool get_bool(const Wt::Json::Object& obj, const char* name, bool fallback)
		{
			return obj.contains(name) ? obj.get(name).toBool().orIfNull(fallback) : fallback;
		}

		// Calls `read` with each object in the root array; anything that is
		// not an array of objects yields nothing.
		template<class Read>
		void for_each_object(const std::string& text, Read read)
		{
			try
			{
				Wt::Json::Array root;
				Wt::Json::parse(text, root);
				for(const Wt::Json::Value& value: root)
				{
					if(value.type() != Wt::Json::Type::Object)
					{
						continue;
					}
					read(static_cast<const Wt::Json::Object&>(value));
				}
			}
			catch(const std::exception&)
			{
			}
		}
	} // namespace

	std::string placements_to_json(const std::vector<placement>& v)
	{
		Wt::Json::Array out;
		for(const auto& p: v)
		{
			Wt::Json::Object obj;
			obj["where"]      = put_string(p.where);
			obj["key"]        = put_string(p.key);
			obj["alt_text"]   = put_string(p.alt_text);
			obj["credit"]     = put_string(p.credit);
			obj["caption"]    = put_string(p.caption);
			obj["from_tray"]  = p.from_tray;
			obj["decorative"] = p.decorative;
			out.push_back(Wt::Json::Value{obj});
		}
		return Wt::Json::serialize(out);
	}

	std::vector<placement> placements_from_json(const std::string& text)
	{
		std::vector<placement> out;
		for_each_object(text, [&](const Wt::Json::Object& obj) {
			placement p;
			p.where     = get_string(obj, "where");
			p.key       = get_string(obj, "key");
			p.alt_text  = get_string(obj, "alt_text");
			p.credit    = get_string(obj, "credit");
			p.caption   = get_string(obj, "caption");
			p.from_tray = get_bool(obj, "from_tray", false);
			// A placement saved before Decorative existed is not decorative;
			// one saved with base_alt (the old per-image rewrite's guard)
			// reads without it.
			p.decorative = get_bool(obj, "decorative", false);
			out.push_back(std::move(p));
		});
		return out;
	}

	std::string album_changes_to_json(const std::vector<album_change>& v)
	{
		Wt::Json::Array out;
		for(const auto& c: v)
		{
			Wt::Json::Object obj;
			obj["album"]   = put_string(c.album);
			obj["key"]     = put_string(c.key);
			obj["add"]     = c.add;
			obj["caption"] = put_string(c.caption);
			out.push_back(Wt::Json::Value{obj});
		}
		return Wt::Json::serialize(out);
	}

	std::vector<album_change> album_changes_from_json(const std::string& text)
	{
		std::vector<album_change> out;
		for_each_object(text, [&](const Wt::Json::Object& obj) {
			album_change c;
			c.album   = get_string(obj, "album");
			c.key     = get_string(obj, "key");
			c.add     = get_bool(obj, "add", true);
			c.caption = get_string(obj, "caption");
			out.push_back(std::move(c));
		});
		return out;
	}

	std::string raw_fields_to_json(const std::map<std::string, std::string>& fields)
	{
		if(fields.empty())
		{
			return {};
		}
		Wt::Json::Object out;
		for(const auto& [id, text]: fields)
		{
			out[id] = put_string(text);
		}
		return Wt::Json::serialize(out);
	}

	std::map<std::string, std::string> raw_fields_from_json(const std::string& text)
	{
		std::map<std::string, std::string> out;
		if(text.empty())
		{
			return out;
		}
		try
		{
			Wt::Json::Object root;
			Wt::Json::parse(text, root);
			for(const auto& [id, value]: root)
			{
				if(value.type() == Wt::Json::Type::String)
				{
					out.emplace(id, value.toString().orIfNull(""));
				}
			}
		}
		catch(const std::exception&)
		{
			out.clear();
		}
		return out;
	}
} // namespace admin
