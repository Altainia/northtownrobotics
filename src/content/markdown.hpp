#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>

namespace content
{
	// Render CommonMark to HTML on the server. Raw inline HTML and dangerous
	// link schemes are suppressed because CMARK_OPT_UNSAFE is never passed —
	// on cmark 0.30.2 that is what actually gates them; CMARK_OPT_DEFAULT is
	// "safe" on its own. The output is safe to hand to Wt::TextFormat::XHTML.
	std::string markdown_to_html(std::string_view markdown);

	// How many images `markdown` draws when rendered by markdown_to_html:
	// image nodes only, never raw HTML (which is suppressed). A section's
	// layout asks this, so it must agree with what the page shows.
	std::size_t count_images(std::string_view markdown);

	// True when `markdown` is exactly one bullet list whose every item is one
	// link and nothing else, its text plain, no image inside it: "Our robots".
	// Such a body is drawn as a compact list of links, not as cards. Only the
	// shape is judged; the links themselves are still rendered by
	// markdown_to_html, so its scheme rules hold.
	bool is_link_list(std::string_view markdown);

	// `markdown` without the items of a link list (is_link_list) whose link
	// `keep` refuses, given the link's destination as written. The source
	// lines of each refused item are removed and every other byte is kept,
	// so what remains renders exactly as it did. Anything that is not a link
	// list is returned unchanged: only "Our robots"' shape is ever thinned,
	// never prose that happens to hold a link.
	std::string keep_link_items(std::string_view markdown, const std::function<bool(std::string_view url)>& keep);
} // namespace content
