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

		// CMARK_OPT_SAFE suppresses raw HTML and dangerous link schemes.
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
} // namespace content
