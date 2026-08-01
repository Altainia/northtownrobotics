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
} // namespace content
