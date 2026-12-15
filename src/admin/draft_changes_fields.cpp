#include <Wt/Json/Array.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Serializer.h>
#include <Wt/Json/Value.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "admin/draft_changes.hpp"
#include "admin/draft_changes_parts.hpp"
#include "diff/md_runs.hpp"
#include "diff/word_diff.hpp"

// A field's change, a photo's words and a place's one image
// (draft_changes.hpp), and the reading of a snapshot as a JSON object rather
// than through the entity readers, so a key no reader knows (an older or
// newer snapshot's) is still compared and shown.
namespace admin::changes_detail
{
	field_change text_change(std::string field, std::string before, std::string after, bool markdown)
	{
		field_change out{.field = std::move(field), .markdown = markdown};
		out.spacing_only = diff::whitespace_only(before, after);
		if(markdown)
		{
			out.text = diff::md_diff(before, after);
			// A list made or lost, a code block, a paragraph split: the same
			// words, drawn differently, which the reader sees.
			out.spacing_only = out.spacing_only && out.text.format_notes.empty();
		}
		else
		{
			out.text.runs = diff::word_diff(before, after);
		}
		out.before = std::move(before);
		out.after  = std::move(after);
		return out;
	}

	std::string yes_no(bool value)
	{
		return value ? "Yes" : "No";
	}

	std::vector<field_change> words_changes(const std::optional<photo_words>& before,
	                                        const std::optional<photo_words>& after)
	{
		std::vector<field_change> out;
		const auto                one = [&out](const char* name, const std::string& was, const std::string& now) {
      if(was != now)
      {
        out.push_back(text_change(name, was, now, false));
      }
		};
		if(before.has_value() && after.has_value())
		{
			if(before->caption.has_value() || after->caption.has_value())
			{
				one("Caption", before->caption.value_or(""), after->caption.value_or(""));
			}
			one("Alt text", before->words.alt_text, after->words.alt_text);
			one("Credit", before->words.credit, after->words.credit);
			one("Decorative", yes_no(before->words.decorative), yes_no(after->words.decorative));
			return out;
		}
		const auto& side = before.has_value() ? before : after;
		if(!side.has_value())
		{
			return out;
		}
		// Every one the photo has, on its own side.
		const auto has = [&](const char* name, const std::string& value) {
			if(!value.empty())
			{
				out.push_back(before.has_value() ? text_change(name, value, "", false)
				                                 : text_change(name, "", value, false));
			}
		};
		has("Caption", side->caption.value_or(""));
		has("Alt text", side->words.alt_text);
		has("Credit", side->words.credit);
		has("Decorative", side->words.decorative ? yes_no(true) : std::string{});
		return out;
	}

	Wt::Json::Object parse_object(const std::string& text)
	{
		Wt::Json::Object out;
		if(text.empty())
		{
			return out;
		}
		try
		{
			Wt::Json::parse(text, out);
		}
		catch(const std::exception&)
		{
			return {};
		}
		return out;
	}

	namespace
	{
		// A value as a person reads it: text as it is, Yes or No, a number
		// without a needless ".0"; anything else as JSON.
		std::string value_text(const Wt::Json::Value& value)
		{
			switch(value.type())
			{
			case Wt::Json::Type::Null:
				return {};
			case Wt::Json::Type::String:
				return value.toString().orIfNull("");
			case Wt::Json::Type::Bool:
				return yes_no(value.toBool().orIfNull(false));
			case Wt::Json::Type::Number:
			{
				const double number = value.toNumber().orIfNull(0);
				if(std::trunc(number) == number && std::abs(number) < 1e15)
				{
					return std::format("{}", static_cast<long long>(number));
				}
				return std::format("{}", number);
			}
			case Wt::Json::Type::Object:
				return Wt::Json::serialize(static_cast<const Wt::Json::Object&>(value), 0);
			case Wt::Json::Type::Array:
				return Wt::Json::serialize(static_cast<const Wt::Json::Array&>(value), 0);
			}
			return {};
		}

		// A JSON key as a field's name: "sort_order" is "Sort order".
		std::string sentence_case(std::string key)
		{
			std::ranges::replace(key, '_', ' ');
			if(!key.empty() && key.front() >= 'a' && key.front() <= 'z')
			{
				key.front() = static_cast<char>(key.front() - 'a' + 'A');
			}
			return key;
		}
	} // namespace

	std::string text_at(const Wt::Json::Object& obj, const std::string& key)
	{
		return obj.contains(key) ? value_text(obj.get(key)) : std::string{};
	}

	void compare_fields(const Wt::Json::Object& live, const Wt::Json::Object& draft,
	                    const std::vector<field_spec>& specs, const std::set<std::string>& skip,
	                    std::vector<field_change>& out)
	{
		std::set<std::string> handled = skip;
		for(const auto& spec: specs)
		{
			const std::string key{spec.key};
			handled.insert(key);
			auto before = text_at(live, key);
			auto after  = text_at(draft, key);
			if(before != after)
			{
				out.push_back(text_change(std::string{spec.name}, std::move(before), std::move(after), spec.markdown));
			}
		}
		std::set<std::string> others;
		for(const auto* obj: {&live, &draft})
		{
			for(const auto& [key, value]: *obj)
			{
				if(!handled.contains(key))
				{
					others.insert(key);
				}
			}
		}
		for(const auto& key: others)
		{
			auto before = text_at(live, key);
			auto after  = text_at(draft, key);
			if(before != after)
			{
				out.push_back(text_change(sentence_case(key), std::move(before), std::move(after), false));
			}
		}
	}

	namespace
	{
		// The words a payload holds for `key` at `where`, if any.
		std::optional<media::place_words> placed(const draft_payload& payload, std::string_view where,
		                                         const std::string& key)
		{
			const auto it = std::ranges::find_if(payload.placements,
			                                     [&](const placement& p) { return p.where == where && p.key == key; });
			if(it == payload.placements.end())
			{
				return std::nullopt;
			}
			return it->words();
		}

	} // namespace

	std::optional<photo_change> image_change(const draft_payload& live, const draft_payload& draft,
	                                         std::string_view where, const std::string& before_key,
	                                         const std::string& after_key, std::string id)
	{
		if(before_key.empty() && after_key.empty())
		{
			return std::nullopt;
		}
		const auto live_words  = before_key.empty() ? std::nullopt : placed(live, where, before_key);
		auto       draft_words = after_key.empty() ? std::nullopt : placed(draft, where, after_key);
		if(!draft_words.has_value() && after_key == before_key)
		{
			draft_words = live_words;
		}
		const auto as_words = [](const std::optional<media::place_words>& w) {
			return photo_words{.caption = std::nullopt, .words = w.value_or(media::place_words{})};
		};
		photo_change out{.before_key   = before_key,
		                 .after_key    = after_key,
		                 .id           = std::move(id),
		                 .before_words = live_words,
		                 .after_words  = draft_words};
		if(before_key == after_key)
		{
			out.kind  = change_kind::words_changed;
			out.words = words_changes(as_words(live_words), as_words(draft_words));
			if(out.words.empty())
			{
				return std::nullopt;
			}
		}
		else if(before_key.empty())
		{
			out.kind  = change_kind::added;
			out.words = words_changes(std::nullopt, as_words(draft_words));
		}
		else if(after_key.empty())
		{
			out.kind  = change_kind::removed;
			out.words = words_changes(as_words(live_words), std::nullopt);
		}
		else
		{
			out.kind  = change_kind::replaced;
			out.words = words_changes(as_words(live_words), as_words(draft_words));
		}
		return out;
	}
} // namespace admin::changes_detail
