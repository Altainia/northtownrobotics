#pragma once

#include <string_view>

#include <Wt/WContainerWidget.h>

#include "content/page.hpp"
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
};
