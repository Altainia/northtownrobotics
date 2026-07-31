#include "media_scanner.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Value.h>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace
{
	std::string get_string(const Wt::Json::Object& obj, const char* name)
	{
		if(!obj.contains(name))
		{
			return {};
		}
		return obj.get(name).toString().orIfNull("");
	}

	int get_int(const Wt::Json::Object& obj, const char* name)
	{
		if(!obj.contains(name))
		{
			return 0;
		}
		return obj.get(name).toNumber().orIfNull(0);
	}

	bool get_bool(const Wt::Json::Object& obj, const char* name)
	{
		if(!obj.contains(name))
		{
			return false;
		}
		return obj.get(name).toBool().orIfNull(false);
	}
} // namespace

namespace media
{
	scan_result scan(media_db& db, const std::filesystem::path& media_dir)
	{
		scan_result result;

		const auto manifest_path = media_dir / manifest_filename;
		if(!std::filesystem::exists(manifest_path))
		{
			result.errors.push_back("media: no " + std::string{manifest_filename} + " in " + media_dir.string());
			return result;
		}

		std::string text;
		{
			std::ifstream     in{manifest_path};
			std::stringstream buffer;
			buffer << in.rdbuf();
			text = buffer.str();
		}

		Wt::Json::Object root;
		try
		{
			Wt::Json::parse(text, root);
		}
		catch(const std::exception& e)
		{
			result.errors.push_back("media: " + manifest_path.string() + " is not valid JSON: " + e.what());
			return result;
		}

		if(root.contains("assets"))
		{
			const Wt::Json::Array& assets = root.get("assets");
			for(const Wt::Json::Value& value: assets)
			{
				const Wt::Json::Object& obj = value;

				asset_entry e;
				e.key      = get_string(obj, "key");
				e.path     = get_string(obj, "file");
				e.alt_text = get_string(obj, "alt");
				e.credit   = get_string(obj, "credit");
				e.width    = get_int(obj, "width");
				e.height   = get_int(obj, "height");

				if(e.key.empty())
				{
					result.errors.push_back("media: asset with no key in " + manifest_path.string());
					continue;
				}
				// Alt text is the accessibility gate. An asset without it never
				// enters the database, so a page can never render it bare.
				if(e.alt_text.empty())
				{
					result.errors.push_back("media: asset '" + e.key + "' has empty alt text");
					continue;
				}
				if(!std::filesystem::exists(media_dir / e.path))
				{
					result.errors.push_back("media: asset '" + e.key + "' file not found: " + e.path);
					continue;
				}

				db.upsert_asset(e);
				++result.assets_upserted;
			}
		}

		if(root.contains("media_items"))
		{
			const Wt::Json::Array& items = root.get("media_items");
			for(const Wt::Json::Value& value: items)
			{
				const Wt::Json::Object& obj = value;

				media_item_entry e;
				e.album     = get_string(obj, "album");
				e.caption   = get_string(obj, "caption");
				e.asset_key = get_string(obj, "asset_key");
				e.year      = get_int(obj, "year");
				e.ordinal   = get_int(obj, "ordinal");

				if(e.asset_key.empty())
				{
					result.errors.push_back("media: media_item with no asset_key");
					continue;
				}

				db.upsert_media_item(e);
				++result.media_items_upserted;
			}
		}

		if(root.contains("alumni"))
		{
			const Wt::Json::Array& people = root.get("alumni");
			for(const Wt::Json::Value& value: people)
			{
				const Wt::Json::Object& obj = value;

				alumni_entry e;
				e.name      = get_string(obj, "name");
				e.team_role = get_string(obj, "team_role");
				e.note      = get_string(obj, "note");
				e.asset_key = get_string(obj, "asset_key");
				e.grad_year = get_int(obj, "grad_year");
				e.published = get_bool(obj, "published");

				if(e.name.empty())
				{
					result.errors.push_back("media: alumni entry with no name");
					continue;
				}

				db.upsert_alumni(e);
				++result.alumni_upserted;
			}
		}

		return result;
	}

	std::vector<std::string> find_unresolved(media_db& db, const std::vector<std::string>& referenced_keys)
	{
		std::vector<std::string> missing;
		for(const auto& key: referenced_keys)
		{
			if(!key.empty() && !db.find_asset(key).has_value())
			{
				missing.push_back(key);
			}
		}
		std::sort(missing.begin(), missing.end());
		missing.erase(std::unique(missing.begin(), missing.end()), missing.end());
		return missing;
	}
} // namespace media
