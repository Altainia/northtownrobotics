#pragma once

#include <Wt/WContainerWidget.h>

#include "content/page.hpp"
#include "widgets/render_context.hpp"

// One route's rendered content: the h1, then its sections in order.
class content_page: public Wt::WContainerWidget
{
public:
	// show_unpublished_banner marks a draft being previewed by someone
	// holding administer_site. Defaulted so every existing call site is
	// unchanged, and so forgetting it fails closed — toward not showing a
	// banner on a live page rather than toward leaking a draft.
	content_page(const page_entry& page, const render_context& ctx, bool show_unpublished_banner = false);
};
