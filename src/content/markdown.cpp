#include "markdown.hpp"

#include <cmark.h>

#include <cstdlib>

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

			explicit parsed_document(std::string_view markdown)
			  : root{cmark_parse_document(markdown.data(), markdown.size(), CMARK_OPT_DEFAULT | CMARK_OPT_SAFE)}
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
		if(list == nullptr || cmark_node_get_type(list) != CMARK_NODE_LIST || cmark_node_next(list) != nullptr
		   || cmark_node_get_list_type(list) != CMARK_BULLET_LIST)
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
} // namespace content
