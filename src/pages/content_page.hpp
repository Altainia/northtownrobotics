#pragma once

#include <string_view>
#include <vector>

#include <Wt/WContainerWidget.h>

#include "content/page.hpp"
#include "media/image_source.hpp"
#include "widgets/section_renderers.hpp"
#include "widgets/render_context.hpp"

// One route's rendered content: the h1, then its sections in order.
class content_page: public Wt::WContainerWidget
{
public:
	// admin_notice is the banner for a page visitors cannot see, previewed by
	// someone holding administer_site (content::why_hidden_from_visitors);
	// empty draws none. Defaulted so forgetting it fails closed — toward no
	// banner on a live page rather than toward leaking a hidden one.
	content_page(const page_entry& page, const render_context& ctx, std::string_view admin_notice = {});

	// The given sections, in the order given, with their images through
	// `images`: a preview of a draft draws its own page and sections through
	// the draft's overlay (admin/draft_preview.hpp). The constructor above is
	// this with the page's live sections and the live image list.
	// `mode` is render_mode::preview inside an editor's preview: the contact
	// form and the member sign-in are drawn inert (section_renderers.hpp).
	content_page(const page_entry& page, const std::vector<section_entry>& sections, const render_context& ctx,
	             image_source& images, std::string_view admin_notice = {}, render_mode mode = render_mode::live);

private:
	void build(const page_entry& page, const std::vector<section_entry>& sections, const render_context& ctx,
	           image_source& images, std::string_view admin_notice, render_mode mode);
};
