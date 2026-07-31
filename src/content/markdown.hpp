#pragma once

#include <string>
#include <string_view>

namespace content
{
	// Render CommonMark to HTML on the server. Raw inline HTML is suppressed
	// (CMARK_OPT_SAFE), so the output is safe to hand to Wt::TextFormat::XHTML.
	std::string markdown_to_html(std::string_view markdown);
} // namespace content
