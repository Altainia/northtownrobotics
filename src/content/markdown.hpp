#pragma once

#include <string>
#include <string_view>

namespace content
{
	// Render CommonMark to HTML on the server. Raw inline HTML and dangerous
	// link schemes are suppressed because CMARK_OPT_UNSAFE is never passed —
	// on cmark 0.30.2 that is what actually gates them; CMARK_OPT_DEFAULT is
	// "safe" on its own. The output is safe to hand to Wt::TextFormat::XHTML.
	std::string markdown_to_html(std::string_view markdown);
} // namespace content
