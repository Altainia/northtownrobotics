#include "markdown.hpp"

#include <cmark.h>

#include <cstdlib>
#include <set>

namespace content
{
	std::string markdown_to_html(std::string_view markdown)
	{
		if(markdown.empty())
		{
			return {};
		}

		// Raw HTML and dangerous link schemes are suppressed by NOT passing
		// CMARK_OPT_UNSAFE — that is what actually gates them. On cmark 0.30.2,
		// "safe" rendering is CMARK_OPT_DEFAULT's own behaviour; CMARK_OPT_SAFE
		// is a no-op flag kept below only because it documents the intent
		// in-line for a reader who has not memorised that inversion, not
		// because it changes anything cmark does.
		char* const rendered =
		  cmark_markdown_to_html(markdown.data(), markdown.size(), CMARK_OPT_DEFAULT | CMARK_OPT_SAFE);
		if(rendered == nullptr)
		{
			return {};
		}

		std::string out{rendered};
		std::free(rendered);
		return out;
	}

	namespace
	{
		// The parsed document, freed on scope exit. Same options as
		// markdown_to_html, so both read the same tree.
		struct parsed_document
		{
			cmark_node* root;

			explicit parsed_document(std::string_view markdown):
			  root{cmark_parse_document(markdown.data(), markdown.size(), CMARK_OPT_DEFAULT | CMARK_OPT_SAFE)}
			{
			}
			~parsed_document()
			{
				if(root != nullptr)
				{
					cmark_node_free(root);
				}
			}
			parsed_document(const parsed_document&)            = delete;
			parsed_document& operator=(const parsed_document&) = delete;
		};

		// A paragraph holding exactly one link, whose text is plain: text,
		// soft breaks and emphasis are allowed inside it, an image is not.
		bool is_lone_link(cmark_node* paragraph)
		{
			if(cmark_node_get_type(paragraph) != CMARK_NODE_PARAGRAPH)
			{
				return false;
			}
			cmark_node* const link = cmark_node_first_child(paragraph);
			if(link == nullptr || cmark_node_get_type(link) != CMARK_NODE_LINK || cmark_node_next(link) != nullptr)
			{
				return false;
			}
			if(cmark_node_first_child(link) == nullptr)
			{
				return false;
			}

			cmark_iter* const iter = cmark_iter_new(link);
			bool              ok   = true;
			for(auto event = cmark_iter_next(iter); event != CMARK_EVENT_DONE; event = cmark_iter_next(iter))
			{
				const auto type = cmark_node_get_type(cmark_iter_get_node(iter));
				if(type == CMARK_NODE_IMAGE || type == CMARK_NODE_HTML_INLINE)
				{
					ok = false;
					break;
				}
			}
			cmark_iter_free(iter);
			return ok;
		}
	} // namespace

	std::size_t count_images(std::string_view markdown)
	{
		if(markdown.empty())
		{
			return 0;
		}
		const parsed_document doc{markdown};
		if(doc.root == nullptr)
		{
			return 0;
		}

		std::size_t       count = 0;
		cmark_iter* const iter  = cmark_iter_new(doc.root);
		for(auto event = cmark_iter_next(iter); event != CMARK_EVENT_DONE; event = cmark_iter_next(iter))
		{
			if(event == CMARK_EVENT_ENTER && cmark_node_get_type(cmark_iter_get_node(iter)) == CMARK_NODE_IMAGE)
			{
				++count;
			}
		}
		cmark_iter_free(iter);
		return count;
	}

	bool is_link_list(std::string_view markdown)
	{
		if(markdown.empty())
		{
			return false;
		}
		const parsed_document doc{markdown};
		if(doc.root == nullptr)
		{
			return false;
		}

		cmark_node* const list = cmark_node_first_child(doc.root);
		if(list == nullptr || cmark_node_get_type(list) != CMARK_NODE_LIST || cmark_node_next(list) != nullptr ||
		   cmark_node_get_list_type(list) != CMARK_BULLET_LIST)
		{
			return false;
		}

		cmark_node* item = cmark_node_first_child(list);
		if(item == nullptr)
		{
			return false;
		}
		for(; item != nullptr; item = cmark_node_next(item))
		{
			cmark_node* const paragraph = cmark_node_first_child(item);
			if(paragraph == nullptr || cmark_node_next(paragraph) != nullptr || !is_lone_link(paragraph))
			{
				return false;
			}
		}
		return true;
	}

	std::string keep_link_items(std::string_view markdown, const std::function<bool(std::string_view url)>& keep)
	{
		if(!is_link_list(markdown))
		{
			return std::string{markdown};
		}
		const parsed_document doc{markdown};

		// 1-based source lines to leave out. is_link_list has already said
		// the document is one bullet list of items each holding one
		// paragraph holding one link.
		std::set<int>     dropped;
		cmark_node* const list = cmark_node_first_child(doc.root);
		for(cmark_node* item = cmark_node_first_child(list); item != nullptr; item = cmark_node_next(item))
		{
			cmark_node* const link = cmark_node_first_child(cmark_node_first_child(item));
			const char* const url  = cmark_node_get_url(link);
			if(keep(url == nullptr ? std::string_view{} : std::string_view{url}))
			{
				continue;
			}
			for(int line = cmark_node_get_start_line(item); line <= cmark_node_get_end_line(item); ++line)
			{
				dropped.insert(line);
			}
		}
		if(dropped.empty())
		{
			return std::string{markdown};
		}

		// cmark's lines: a line ends at "\n", "\r\n" or a lone "\r", so its
		// line numbers count all three. Splitting on "\n" alone put a body
		// typed with lone "\r" endings on one "line", and dropped the lot.
		std::string out;
		int         line  = 1;
		std::size_t start = 0;
		while(start < markdown.size())
		{
			const auto end  = markdown.find_first_of("\r\n", start);
			auto       stop = end == std::string_view::npos ? markdown.size() : end + 1;
			if(end != std::string_view::npos && markdown[end] == '\r' && stop < markdown.size() &&
			   markdown[stop] == '\n')
			{
				++stop;
			}
			if(!dropped.contains(line))
			{
				out.append(markdown.substr(start, stop - start));
			}
			start = stop;
			++line;
		}
		return out;
	}
} // namespace content
