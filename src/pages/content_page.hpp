#pragma once

#include <Wt/WContainerWidget.h>

#include "content/page.hpp"
#include "widgets/render_context.hpp"

// One route's rendered content: the h1, then its sections in order.
class content_page: public Wt::WContainerWidget
{
public:
	content_page(const page_entry& page, const render_context& ctx);
};
