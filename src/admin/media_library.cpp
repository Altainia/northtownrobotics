#include "media_library.hpp"

#include <algorithm>
#include <charconv>
#include <ranges>
#include <system_error>
#include <tuple>

#include "admin/admin_routes.hpp"
#include "text.hpp"

namespace admin
{
	namespace
	{
		constexpr std::string_view in_segment   = "/in/";
		constexpr std::string_view sort_segment = "/sort/";
		constexpr std::string_view page_segment = "/page/";
		constexpr std::string_view find_segment = "/find/";

		// The chips' path words, in library_chip's order (all has none).
		constexpr std::array<std::pair<library_chip, std::string_view>, 4> chip_words{{
		  {library_chip::albums, "albums"},
		  {library_chip::pages, "pages"},
		  {library_chip::items, "items"},
		  {library_chip::unused, "unused"},
		}};

		constexpr std::array<std::pair<library_sort, std::string_view>, 2> sort_words{{
		  {library_sort::oldest, "oldest"},
		  {library_sort::key, "key"},
		}};

		// The next segment of `rest` after `segment`, consuming both; nullopt
		// (and `rest` untouched) when `rest` does not start with `segment`.
		std::optional<std::string_view> take(std::string_view& rest, std::string_view segment)
		{
			if(!rest.starts_with(segment))
			{
				return std::nullopt;
			}
			auto       after = rest.substr(segment.size());
			const auto slash = after.find('/');
			const auto word  = after.substr(0, slash);
			rest             = slash == std::string_view::npos ? std::string_view{} : after.substr(slash);
			return word;
		}

		// A page count as library_path writes it: 2 or more, no leading zero.
		std::optional<int> parse_pages(std::string_view word)
		{
			if(word.empty() || word.front() == '0')
			{
				return std::nullopt;
			}
			int        value = 0;
			const auto end   = word.data() + word.size();
			const auto res   = std::from_chars(word.data(), end, value);
			if(res.ec != std::errc{} || res.ptr != end || value < 2)
			{
				return std::nullopt;
			}
			return value;
		}

		std::string file_name(const std::string& path)
		{
			const auto slash = path.rfind('/');
			return slash == std::string::npos ? path : path.substr(slash + 1);
		}

		bool has_kind(const library_image& image, std::initializer_list<reference_kind> kinds)
		{
			return std::ranges::any_of(image.uses, [&kinds](const image_reference& use) {
				return std::ranges::find(kinds, use.kind) != kinds.end();
			});
		}

		// Everything a search reads, lower-cased.
		std::vector<std::string> haystacks(const library_image& image)
		{
			std::vector<std::string> out{text::to_lower(image.asset.key), text::to_lower(file_name(image.asset.path))};
			for(const auto& use: image.uses)
			{
				if(use.words.has_value())
				{
					out.push_back(text::to_lower(use.words->alt_text));
					out.push_back(text::to_lower(use.words->credit));
				}
			}
			for(const auto& caption: image.captions)
			{
				out.push_back(text::to_lower(caption));
			}
			return out;
		}

		std::vector<std::string> words_of(const std::string& query)
		{
			std::vector<std::string> out;
			std::string              word;
			for(const char c: query)
			{
				if(text::is_ascii_space(c))
				{
					if(!word.empty())
					{
						out.push_back(text::to_lower(word));
						word.clear();
					}
					continue;
				}
				word += c;
			}
			if(!word.empty())
			{
				out.push_back(text::to_lower(word));
			}
			return out;
		}
	} // namespace

	std::string_view chip_label(library_chip chip)
	{
		switch(chip)
		{
		case library_chip::all:
			return "All";
		case library_chip::albums:
			return "In albums";
		case library_chip::pages:
			return "On pages";
		case library_chip::items:
			return "Robots & sponsors";
		case library_chip::unused:
			return "Not used";
		}
		return "All";
	}

	std::string library_path(const library_view& view)
	{
		std::string path{path_for(screen::media)};
		if(const auto chip =
		     std::ranges::find(chip_words, view.chip, &std::pair<library_chip, std::string_view>::first);
		   chip != chip_words.end())
		{
			path += in_segment;
			path += chip->second;
		}
		if(const auto sort =
		     std::ranges::find(sort_words, view.sort, &std::pair<library_sort, std::string_view>::first);
		   sort != sort_words.end())
		{
			path += sort_segment;
			path += sort->second;
		}
		if(view.pages >= 2)
		{
			path += page_segment;
			path += std::to_string(view.pages);
		}
		if(const auto query = text::trim(view.query); !query.empty())
		{
			path += find_segment;
			path += query;
		}
		return path;
	}

	std::optional<library_view> library_view_from(std::string_view rest)
	{
		library_view view;
		if(const auto word = take(rest, in_segment); word.has_value())
		{
			const auto chip = std::ranges::find(chip_words, *word, &std::pair<library_chip, std::string_view>::second);
			if(chip == chip_words.end())
			{
				return std::nullopt;
			}
			view.chip = chip->first;
		}
		if(const auto word = take(rest, sort_segment); word.has_value())
		{
			const auto sort = std::ranges::find(sort_words, *word, &std::pair<library_sort, std::string_view>::second);
			if(sort == sort_words.end())
			{
				return std::nullopt;
			}
			view.sort = sort->first;
		}
		if(const auto word = take(rest, page_segment); word.has_value())
		{
			const auto pages = parse_pages(*word);
			if(!pages.has_value())
			{
				return std::nullopt;
			}
			view.pages = *pages;
		}
		if(rest.starts_with(find_segment))
		{
			const auto query = rest.substr(find_segment.size());
			// One spelling: what library_path writes, trimmed and not blank.
			if(query.empty() || text::trim(query) != query)
			{
				return std::nullopt;
			}
			view.query = std::string{query};
			rest       = {};
		}
		if(!rest.empty())
		{
			return std::nullopt;
		}
		return view;
	}

	std::vector<library_image> library_images(const media::manifest_document&     doc,
	                                          const std::vector<image_reference>& refs,
	                                          const std::filesystem::path&        media_dir)
	{
		std::vector<library_image> out;
		out.reserve(doc.assets.size());
		for(const auto& asset: doc.assets)
		{
			library_image image;
			image.asset = asset;
			std::error_code failed;
			const auto      when = std::filesystem::last_write_time(media_dir / asset.path, failed);
			if(!failed)
			{
				image.added = when;
			}
			for(const auto& use: refs)
			{
				if(use.key == asset.key)
				{
					image.uses.push_back(use);
				}
			}
			for(const auto& item: doc.media_items)
			{
				if(item.asset_key == asset.key && !item.caption.empty())
				{
					image.captions.push_back(item.caption);
				}
			}
			image.unused     = image.uses.empty();
			image.searchable = haystacks(image);
			out.push_back(std::move(image));
		}
		return out;
	}

	bool library_matches(const library_image& image, library_chip chip, const std::string& query)
	{
		switch(chip)
		{
		case library_chip::all:
			break;
		case library_chip::albums:
			if(!has_kind(image, {reference_kind::gallery_entry}))
			{
				return false;
			}
			break;
		case library_chip::pages:
			if(!has_kind(image, {reference_kind::section}))
			{
				return false;
			}
			break;
		case library_chip::items:
			if(!has_kind(image, {reference_kind::robot, reference_kind::sponsor}))
			{
				return false;
			}
			break;
		case library_chip::unused:
			if(!image.unused)
			{
				return false;
			}
			break;
		}

		const auto words = words_of(query);
		if(words.empty())
		{
			return true;
		}
		const auto& texts = image.searchable;
		return std::ranges::all_of(words, [&texts](const std::string& word) {
			return std::ranges::any_of(
			  texts, [&word](const std::string& text) { return text.find(word) != std::string::npos; });
		});
	}

	void library_sort_images(std::vector<library_image>& images, library_sort sort)
	{
		switch(sort)
		{
		case library_sort::newest:
			std::ranges::sort(images, [](const library_image& a, const library_image& b) {
				return std::tie(b.added, a.asset.key) < std::tie(a.added, b.asset.key);
			});
			return;
		case library_sort::oldest:
			std::ranges::sort(images, [](const library_image& a, const library_image& b) {
				return std::tie(a.added, a.asset.key) < std::tie(b.added, b.asset.key);
			});
			return;
		case library_sort::key:
			std::ranges::sort(images, {}, [](const library_image& i) -> const std::string& { return i.asset.key; });
			return;
		}
	}

	std::string library_usage_line(const library_image& image)
	{
		if(image.uses.empty())
		{
			return "Not used";
		}
		auto line = image.uses.front().label;
		if(image.uses.size() > 1)
		{
			line += " · " + std::to_string(image.uses.size() - 1) + " more";
		}
		return line;
	}
} // namespace admin
