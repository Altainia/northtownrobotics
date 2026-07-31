#pragma once

#include <Wt/WContainerWidget.h>

// A 404 rendered inside the site shell. This site faces the public, so an
// unknown path must never surface a Wt exception trace.
class not_found_page: public Wt::WContainerWidget
{
public:
	not_found_page();
};
