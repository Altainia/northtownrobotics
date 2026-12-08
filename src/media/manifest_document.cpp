#include "manifest_document.hpp"

#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Value.h>

#include <cstddef>
#include <set>
#include <string>
#include <utility>
#include <vector>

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

	// A place's words, as an album item, a coach, an alumnus and a "places"
	// entry each spell them: "alt", "credit", "decorative". Absent is empty
	// and not decorative, which is undescribed.
	media::place_words get_words(const Wt::Json::Object& obj)
	{
		media::place_words words;
		words.alt_text   = get_string(obj, "alt");
		words.credit     = get_string(obj, "credit");
		words.decorative = get_bool(obj, "decorative");
		return words;
	}

	// Wt::Json's conversion operators throw TypeException on a type mismatch,
	// and parsing must never throw. Every structural conversion is therefore
	// type-checked first, and a mismatch becomes an error entry.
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

	// Wt::Json::Object collapses a repeated key to whichever occurrence it
	// parsed last, silently — no exception, no trace of the earlier
	// occurrence anywhere in the parsed value. That is invisible from a
	// Wt::Json::Object alone, so this reads the source text directly. It is
	// safe to call only once `text` is already known to parse as a JSON
	// object (parse_manifest's caller has just done exactly that), which
	// means every string in it is well-formed and every brace balanced —
	// this scan therefore needs only to track nesting depth and object
	// key/value alternation, not the full JSON grammar.
	//
	// Depth is what keeps this from false-positiving on a caption or alt
	// text that happens to contain the literal characters '"staff":' —
	// such a string can only appear as a VALUE, at depth 2 or deeper (inside
	// one of the top-level arrays), never at depth 1 in the position a key
	// is expected. A string is only ever treated as a candidate key when it
	// is the first string after the top-level '{' or after a ',' at depth 1
	// exactly, which is where JSON grammar puts a key and nowhere else.
	std::vector<std::string> find_duplicate_top_level_keys(const std::string& text)
	{
		std::set<std::string> seen;
		std::set<std::string> duplicated;

		int               depth      = 0; // 0 = before the top-level object; 1 = directly inside it
		bool              expect_key = false;
		std::size_t       i          = 0;
		const std::size_t n          = text.size();

		while(i < n)
		{
			const char c = text[i];

			if(c == '"')
			{
				// Consume the whole string literal, honoring backslash
				// escapes, so a quote escaped inside a value (\") is never
				// mistaken for the string's closing quote — which is what
				// makes an embedded '"staff":' safe: it stays inside one
				// string token instead of splitting into structure-looking
				// pieces.
				const std::size_t start = i;
				++i;
				while(i < n && text[i] != '"')
				{
					if(text[i] == '\\' && i + 1 < n)
					{
						i += 2;
					}
					else
					{
						++i;
					}
				}
				const std::string literal = (i > start) ? text.substr(start + 1, i - start - 1) : std::string{};
				if(i < n)
				{
					++i; // closing quote
				}

				if(depth == 1 && expect_key)
				{
					if(!seen.insert(literal).second)
					{
						duplicated.insert(literal);
					}
					expect_key = false;
				}
				continue;
			}

			if(c == '{' || c == '[')
			{
				++depth;
				if(depth == 1 && c == '{')
				{
					expect_key = true;
				}
				++i;
				continue;
			}

			if(c == '}' || c == ']')
			{
				--depth;
				++i;
				continue;
			}

			if(c == ',' && depth == 1)
			{
				expect_key = true;
				++i;
				continue;
			}

			++i;
		}

		return std::vector<std::string>(duplicated.begin(), duplicated.end());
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

	// JSON string escaping. Written out rather than delegated to Wt::Json
	// because Wt's serialiser emits an object's members in its own container
	// order, and this file's whole purpose is a stable, diffable key order.
	std::string quote(const std::string& value)
	{
		std::string out;
		out.reserve(value.size() + 2);
		out.push_back('"');
		for(const unsigned char c: value)
		{
			switch(c)
			{
				case '"':
					out += "\\\"";
					break;
				case '\\':
					out += "\\\\";
					break;
				case '\n':
					out += "\\n";
					break;
				case '\r':
					out += "\\r";
					break;
				case '\t':
					out += "\\t";
					break;
				default:
					if(c < 0x20)
					{
						// Control characters have no literal form in JSON.
						// \u escapes rather than dropping them: a caption with
						// a stray control character must round-trip, not be
						// silently rewritten.
						static const char* const digits = "0123456789abcdef";
						out += "\\u00";
						out.push_back(digits[(c >> 4) & 0xF]);
						out.push_back(digits[c & 0xF]);
					}
					else
					{
						// UTF-8 continuation bytes pass through untouched: the
						// manifest is UTF-8 and JSON permits raw UTF-8 in
						// strings, so re-encoding names with non-ASCII
						// characters would be a change with no benefit.
						out.push_back(static_cast<char>(c));
					}
					break;
			}
		}
		out.push_back('"');
		return out;
	}

	// One "key": value pair at one indent level, with the trailing comma
	// managed by the caller through `last`.
	void emit(std::string& out, const char* key, const std::string& value, bool last)
	{
		out += "\t\t\t";
		out += quote(key);
		out += ": ";
		out += quote(value);
		out += last ? "\n" : ",\n";
	}

	void emit(std::string& out, const char* key, int value, bool last)
	{
		out += "\t\t\t";
		out += quote(key);
		out += ": ";
		out += std::to_string(value);
		out += last ? "\n" : ",\n";
	}

	void emit(std::string& out, const char* key, bool value, bool last)
	{
		out += "\t\t\t";
		out += quote(key);
		out += ": ";
		out += value ? "true" : "false";
		out += last ? "\n" : ",\n";
	}

	// A place's words, always all three and always last in their object, so
	// an entry's words read the same wherever they sit.
	void emit_words(std::string& out, const media::place_words& words)
	{
		emit(out, "alt", words.alt_text, false);
		emit(out, "credit", words.credit, false);
		emit(out, "decorative", words.decorative, true);
	}

	// An array of objects, or "[]" when empty. `write_entry` emits one
	// object's members; this owns the punctuation between them, which is the
	// part that is easy to get wrong by hand and impossible to get wrong twice.
	template<class Entry, class Writer>
	void emit_array(std::string&              out,
	                const char*               name,
	                const std::vector<Entry>& entries,
	                Writer                    write_entry,
	                bool                      last)
	{
		out += "\t";
		out += quote(name);
		out += ": ";
		if(entries.empty())
		{
			out += last ? "[]\n" : "[],\n";
			return;
		}

		out += "[\n";
		for(std::size_t i = 0; i < entries.size(); ++i)
		{
			out += "\t\t{\n";
			write_entry(out, entries[i]);
			out += "\t\t}";
			out += i + 1 == entries.size() ? "\n" : ",\n";
		}
		out += "\t]";
		out += last ? "\n" : ",\n";
	}
} // namespace

namespace media
{
	parse_result parse_manifest(const std::string& text, const std::string& source_name)
	{
		parse_result result;

		Wt::Json::Object root;
		try
		{
			Wt::Json::parse(text, root);
		}
		catch(const std::exception& e)
		{
			result.errors.push_back("media: " + source_name + " is not valid JSON: " + e.what());
			return result;
		}

		// Wt::Json has already collapsed a repeated top-level key to
		// whichever occurrence it saw last by the time `root` exists — a
		// whole category (a duplicated "staff", say) can vanish with no
		// exception and no trace, which is exactly the Finding 1 attack
		// shape (a clean scan silently taking down everyone in a category)
		// arriving through a door a parse exception never sees. Detected
		// from the source text, the only place the earlier occurrence is
		// still visible.
		for(const auto& key: find_duplicate_top_level_keys(text))
		{
			result.errors.push_back("media: " + source_name + " has a duplicated top-level key: \"" + key + "\"");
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
				asset_entry e;
				e.key      = get_string(*entry, "key");
				e.path     = get_string(*entry, "file");
				e.alt_text = get_string(*entry, "alt");
				e.credit   = get_string(*entry, "credit");
				e.width    = get_int(*entry, "width");
				e.height   = get_int(*entry, "height");
				result.document.assets.push_back(std::move(e));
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
				media_item_entry e;
				e.album     = get_string(*entry, "album");
				e.caption   = get_string(*entry, "caption");
				e.asset_key = get_string(*entry, "asset_key");
				e.year      = get_int(*entry, "year");
				e.ordinal   = get_int(*entry, "ordinal");
				e.words     = get_words(*entry);
				result.document.media_items.push_back(std::move(e));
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
				alumni_entry e;
				e.name      = get_string(*entry, "name");
				e.team_role = get_string(*entry, "team_role");
				e.note      = get_string(*entry, "note");
				e.asset_key = get_string(*entry, "asset_key");
				e.grad_year = get_int(*entry, "grad_year");
				e.published = get_bool(*entry, "published");
				e.words     = get_words(*entry);
				result.document.alumni.push_back(std::move(e));
			}
		}

		if(const Wt::Json::Array* const staff = array_field(root, "staff", result.errors); staff != nullptr)
		{
			for(const Wt::Json::Value& value: *staff)
			{
				const Wt::Json::Object* const entry = object_element(value, "staff", result.errors);
				if(entry == nullptr)
				{
					continue;
				}
				staff_entry e;
				e.name      = get_string(*entry, "name");
				e.role      = get_string(*entry, "role");
				e.email     = get_string(*entry, "email");
				e.asset_key = get_string(*entry, "asset_key");
				e.ordinal   = get_int(*entry, "ordinal");
				e.published = get_bool(*entry, "published");
				e.words     = get_words(*entry);
				result.document.staff.push_back(std::move(e));
			}
		}

		if(const Wt::Json::Array* const places = array_field(root, "places", result.errors); places != nullptr)
		{
			result.document.has_places_section = true;
			for(const Wt::Json::Value& value: *places)
			{
				const Wt::Json::Object* const entry = object_element(value, "places", result.errors);
				if(entry == nullptr)
				{
					continue;
				}
				const auto spelling = get_string(*entry, "place");
				const auto key      = parse_place_key(spelling);
				if(!key)
				{
					// A place key names a content row by id, never a person, so
					// it may reach the log as written.
					result.errors.push_back("media: place '" + spelling +
					                        "' is not a place key (section:<id>, robot:<id> or sponsor:<id>)");
					continue;
				}
				place_entry e;
				e.key       = *key;
				e.image_key = get_string(*entry, "image");
				e.words     = get_words(*entry);
				result.document.places.push_back(std::move(e));
			}
		}

		return result;
	}

	bool is_store_relative_path(std::string_view relative_path)
	{
		constexpr std::string_view img_prefix     = "img/";
		constexpr std::string_view pending_prefix = "pending/";

		std::string_view rest;
		if(relative_path.starts_with(img_prefix))
		{
			rest = relative_path.substr(img_prefix.size());
		}
		else if(relative_path.starts_with(pending_prefix))
		{
			rest = relative_path.substr(pending_prefix.size());
		}
		else
		{
			return false;
		}
		if(rest.empty())
		{
			return false;
		}

		std::size_t start = 0;
		while(true)
		{
			const auto end     = rest.find('/', start);
			const auto segment = rest.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
			if(segment.empty() || segment == "." || segment == ".." || segment.find('\\') != std::string_view::npos)
			{
				return false;
			}
			if(end == std::string_view::npos)
			{
				return true;
			}
			start = end + 1;
		}
	}

	std::vector<std::string> validate_manifest(const manifest_document&     candidate,
	                                           const std::filesystem::path& media_dir,
	                                           manifest_document&           accepted)
	{
		std::vector<std::string> errors;

		for(const auto& e: candidate.assets)
		{
			if(e.key.empty())
			{
				errors.push_back("media: asset with no key");
				continue;
			}
			// Assets are served from <media-dir>/img/ only (see
			// media_resource::safe_resolve). A "file" pointing outside that
			// tree would either 404 at render time or, worse, name something
			// that happens to resolve — so it fails loudly here instead.
			//
			// pending/ is the one other place an entry may name: an upload
			// whose entry is saved before its file is published to img/ (see
			// media_store.hpp). Nothing serves pending/, so such an entry
			// renders its alt text until the upload is finished — and the
			// manifest stays valid in between, which is the point.
			//
			// The whole path, not just its prefix: "img/../manifest.json"
			// passes a prefix check and names the manifest itself.
			if(!is_store_relative_path(e.path))
			{
				// The key, not the path, for the same reason as "not found"
				// below: a filename can name a person, and this reaches a log.
				errors.push_back("media: asset '" + e.key +
				                 "' file must be a plain path under img/ or pending/, with no '.', '..', empty or "
				                 "backslash segment");
				continue;
			}
			if(!std::filesystem::exists(media_dir / e.path))
			{
				// The key, not the path: an operator-chosen filename like
				// "jane-smith-2024.jpg" would otherwise land in a log line.
				errors.push_back("media: asset '" + e.key + "' file not found on disk");
				continue;
			}
			accepted.assets.push_back(e);
		}

		// One photo may sit in several albums, but never twice in the same one:
		// (asset_key, album) is an entry's identity everywhere else. First wins.
		std::set<std::pair<std::string, std::string>> seen_items;
		for(const auto& e: candidate.media_items)
		{
			if(e.asset_key.empty())
			{
				errors.push_back("media: media_item with no asset_key");
				continue;
			}
			if(!seen_items.insert({e.asset_key, e.album}).second)
			{
				errors.push_back("media: That image is already in " + e.album + ".");
				continue;
			}
			accepted.media_items.push_back(e);
		}

		for(const auto& e: candidate.alumni)
		{
			if(e.name.empty())
			{
				errors.push_back("media: alumni entry with no name");
				continue;
			}
			accepted.alumni.push_back(e);
		}

		// A same-(name, role) collision within one manifest would otherwise
		// silently overwrite an earlier entry's published flag — the one way an
		// unrelated edit could republish someone who opted out. Reported, not
		// merged: the first entry wins.
		std::set<std::pair<std::string, std::string>> seen_staff;
		for(const auto& e: candidate.staff)
		{
			if(e.name.empty())
			{
				errors.push_back("media: staff entry with no name");
				continue;
			}
			if(!seen_staff.insert({e.name, e.role}).second)
			{
				// The ordinal, not the name: this line reaches stderr and, from
				// there, the container log.
				errors.push_back("media: duplicate staff entry at ordinal " + std::to_string(e.ordinal) +
				                 " — the later entry would silently overwrite the earlier one, "
				                 "including its published flag");
				continue;
			}
			accepted.staff.push_back(e);
		}

		// The startup gate for descriptions refuses only a malformed place: an
		// entry that says nothing (blank alt text, Decorative unticked) has no
		// business in the list, and is dropped as an undescribed place, which
		// draws nothing. A place with no entry at all is undescribed too, and
		// fine: the site boots, and the worklist names it. A second entry for
		// one place would leave which words win to the reader; the first wins.
		accepted.has_places_section = candidate.has_places_section;
		std::set<place_key> seen_places;
		for(const auto& e: candidate.places)
		{
			if(!e.words.described())
			{
				errors.push_back("media: place '" + to_string(e.key) +
				                 "' has no alt text and is not marked decorative");
				continue;
			}
			if(!seen_places.insert(e.key).second)
			{
				errors.push_back("media: place '" + to_string(e.key) + "' is listed twice; the first entry is kept");
				continue;
			}
			accepted.places.push_back(e);
		}

		return errors;
	}

	std::string serialise_manifest(const manifest_document& document)
	{
		// Written out by hand rather than through Wt::Json::serialize, because
		// Wt emits an object's members in its own container order and this
		// file's whole purpose is a stable, hand-diffable one. The key order
		// below is fixed by this function, independent of any struct's
		// declaration order or any container's iteration order — that is what
		// "stable" means here. For assets, alumni and staff it happens to
		// match the field order declared in asset.hpp (and, for assets, what
		// scripts/provision-media.sh tells an operator to write by hand); for
		// media_items it does not (asset.hpp declares year, album, caption,
		// asset_key, ordinal; this emits album, asset_key, caption, year,
		// ordinal). Do not "fix" that mismatch — the emitted order below is
		// the file format now, and changing it would rewrite every manifest
		// on the next save.
		//
		// HAND-APPLIED FORMATTING IS LOST when the CMS saves. That is the
		// accepted cost of letting the CMS own writes.
		//
		// "places" goes last, and only when the document has it: a manifest
		// the alt-text-per-use migration has not run on is written back
		// without one, so the migration still finds it unmigrated.
		const bool  writes_places = document.has_places_section || !document.places.empty();
		std::string out           = "{\n";

		emit_array(out,
		           "assets",
		           document.assets,
		           [writes_places](std::string& buffer, const asset_entry& e)
		           {
			           emit(buffer, "key", e.key, false);
			           emit(buffer, "file", e.path, false);
			           // An image's own alt and credit, exactly as read, until the
			           // manifest is migrated: they are the only copy of the words
			           // the migration puts on each place, so a save before it ran
			           // (its own save refused, say) must not erase them. Once the
			           // manifest has "places", each place carries its words and
			           // an image writes none.
			           if(!writes_places)
			           {
				           emit(buffer, "alt", e.alt_text, false);
				           emit(buffer, "credit", e.credit, false);
			           }
			           emit(buffer, "width", e.width, false);
			           emit(buffer, "height", e.height, true);
		           },
		           false);

		emit_array(out,
		           "media_items",
		           document.media_items,
		           [](std::string& buffer, const media_item_entry& e)
		           {
			           emit(buffer, "album", e.album, false);
			           emit(buffer, "asset_key", e.asset_key, false);
			           emit(buffer, "caption", e.caption, false);
			           emit(buffer, "year", e.year, false);
			           emit(buffer, "ordinal", e.ordinal, false);
			           emit_words(buffer, e.words);
		           },
		           false);

		emit_array(out,
		           "alumni",
		           document.alumni,
		           [](std::string& buffer, const alumni_entry& e)
		           {
			           emit(buffer, "name", e.name, false);
			           emit(buffer, "grad_year", e.grad_year, false);
			           emit(buffer, "team_role", e.team_role, false);
			           emit(buffer, "note", e.note, false);
			           emit(buffer, "asset_key", e.asset_key, false);
			           emit(buffer, "published", e.published, false);
			           emit_words(buffer, e.words);
		           },
		           false);

		emit_array(out,
		           "staff",
		           document.staff,
		           [](std::string& buffer, const staff_entry& e)
		           {
			           emit(buffer, "name", e.name, false);
			           emit(buffer, "role", e.role, false);
			           emit(buffer, "email", e.email, false);
			           emit(buffer, "asset_key", e.asset_key, false);
			           emit(buffer, "ordinal", e.ordinal, false);
			           emit(buffer, "published", e.published, false);
			           emit_words(buffer, e.words);
		           },
		           !writes_places);

		if(writes_places)
		{
			emit_array(out,
			           "places",
			           document.places,
			           [](std::string& buffer, const place_entry& e)
			           {
				           emit(buffer, "place", to_string(e.key), false);
				           emit(buffer, "image", e.image_key, false);
				           emit_words(buffer, e.words);
			           },
			           true);
		}

		out += "}\n";
		return out;
	}
} // namespace media
