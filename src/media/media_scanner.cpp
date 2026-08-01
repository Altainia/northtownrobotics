#include "media_scanner.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Value.h>

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>
#include <utility>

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

	// Wt::Json's conversion operators throw TypeException on a type mismatch,
	// and scan() must never throw: it runs at server startup, where one typo'd
	// manifest must not stop the site from booting. Every structural conversion
	// is therefore type-checked first, and a mismatch becomes an error entry.
	//
	// The scalar getters above need no such guard — toString()/toNumber()/
	// toBool() coerce and fall back rather than throwing.
	const Wt::Json::Array* array_field(const Wt::Json::Object& root, const char* name, std::vector<std::string>& errors)
	{
		if(!root.contains(name))
		{
			return nullptr; // absent is fine — every array in the manifest is optional
		}
		const Wt::Json::Value& value = root.get(name);
		if(value.type() != Wt::Json::Type::Array)
		{
			errors.push_back(std::string{"media: manifest field '"} + name + "' is not an array");
			return nullptr;
		}
		return &static_cast<const Wt::Json::Array&>(value);
	}

	const Wt::Json::Object* object_element(const Wt::Json::Value& value, const char* field, std::vector<std::string>& errors)
	{
		if(value.type() != Wt::Json::Type::Object)
		{
			errors.push_back(std::string{"media: '"} + field + "' contains an entry that is not an object");
			return nullptr;
		}
		return &static_cast<const Wt::Json::Object&>(value);
	}
} // namespace

namespace media
{
	scan_result scan(media_db& db, const std::filesystem::path& media_dir)
	{
		scan_result result;

		// Identities actually upserted by a clean pass. Reconciliation below
		// prunes anything in the store whose identity is not in these lists —
		// but only when the whole scan came back with zero errors.
		std::vector<std::string>                      seen_asset_keys;
		std::vector<std::string>                      seen_media_item_keys;
		std::vector<std::pair<std::string, int>>      seen_alumni;
		std::set<std::pair<std::string, std::string>> seen_staff;

		const auto manifest_path = media_dir / manifest_filename;
		// The non-error_code overload of exists() can throw on an OS-level
		// error such as a permission denial on a parent directory.
		std::error_code ec;
		if(!std::filesystem::exists(manifest_path, ec) || ec)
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

		if(const Wt::Json::Array* const assets = array_field(root, "assets", result.errors); assets != nullptr)
		{
			for(const Wt::Json::Value& value: *assets)
			{
				const Wt::Json::Object* const entry = object_element(value, "assets", result.errors);
				if(entry == nullptr)
				{
					continue;
				}
				const Wt::Json::Object& obj = *entry;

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
				// Assets are served from <media-dir>/img/ only (see
				// media_resource::safe_resolve). A "file" pointing outside that
				// tree would either 404 at render time or, worse, name something
				// that happens to resolve — so it fails loudly here instead.
				if(e.path.rfind("img/", 0) != 0)
				{
					result.errors.push_back("media: asset '" + e.key + "' file must be under img/: " + e.path);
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
					// The key, not the path: an operator-chosen filename like
					// "jane-smith-2024.jpg" would otherwise land in this log line,
					// same problem as the duplicate-staff message below.
					result.errors.push_back("media: asset '" + e.key + "' file not found on disk");
					continue;
				}

				db.upsert_asset(e);
				++result.assets_upserted;
				seen_asset_keys.push_back(e.key);
			}
		}

		if(const Wt::Json::Array* const items = array_field(root, "media_items", result.errors); items != nullptr)
		{
			for(const Wt::Json::Value& value: *items)
			{
				const Wt::Json::Object* const entry = object_element(value, "media_items", result.errors);
				if(entry == nullptr)
				{
					continue;
				}
				const Wt::Json::Object& obj = *entry;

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
				seen_media_item_keys.push_back(e.asset_key);
			}
		}

		if(const Wt::Json::Array* const people = array_field(root, "alumni", result.errors); people != nullptr)
		{
			for(const Wt::Json::Value& value: *people)
			{
				const Wt::Json::Object* const entry = object_element(value, "alumni", result.errors);
				if(entry == nullptr)
				{
					continue;
				}
				const Wt::Json::Object& obj = *entry;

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
				seen_alumni.emplace_back(e.name, e.grad_year);
			}
		}

		if(const Wt::Json::Array* const staff = array_field(root, "staff", result.errors); staff != nullptr)
		{
			// A same-(name, role) collision within one manifest would otherwise
			// silently overwrite an earlier entry's published flag — the one way
			// an unrelated edit could republish someone who opted out. Reported,
			// not merged: the first entry wins. Declared at function scope (not
			// here) because reconciliation below reuses it as the keep-list.
			for(const Wt::Json::Value& value: *staff)
			{
				const Wt::Json::Object* const entry = object_element(value, "staff", result.errors);
				if(entry == nullptr)
				{
					continue;
				}
				const Wt::Json::Object& obj = *entry;

				staff_entry e;
				e.name      = get_string(obj, "name");
				e.role      = get_string(obj, "role");
				e.email     = get_string(obj, "email");
				e.ordinal   = get_int(obj, "ordinal");
				e.published = get_bool(obj, "published");

				if(e.name.empty())
				{
					result.errors.push_back("media: staff entry with no name");
					continue;
				}

				if(!seen_staff.insert({e.name, e.role}).second)
				{
					// The ordinal, not the name: this line reaches stderr and, from
					// there, the container log. A real person's name and role
					// belong in the manifest, not in server logs an operator did
					// not choose to expose.
					result.errors.push_back("media: duplicate staff entry at ordinal " + std::to_string(e.ordinal) +
					                        " — the later entry would silently overwrite the earlier "
					                        "one, including its published flag");
					continue;
				}

				db.upsert_staff(e);
				++result.staff_upserted;
			}
		}

		// Reconcile: the manifest is the source of truth, so an entry removed
		// from it must disappear from the site. This is how a takedown request
		// is honoured.
		//
		// ONLY when the scan was clean. A manifest that failed to parse, or one
		// file among several that did, would otherwise look like "everything
		// was removed" and wipe the store — turning a typo into a data-loss
		// event.
		if(result.errors.empty())
		{
			result.assets_removed = db.prune_assets(seen_asset_keys);
			result.staff_removed =
			  db.prune_staff({seen_staff.begin(), seen_staff.end()});
			result.alumni_removed      = db.prune_alumni(seen_alumni);
			result.media_items_removed = db.prune_media_items(seen_media_item_keys);
		}
		else
		{
			result.reconciliation_skipped = true;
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
