#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>

#include "contact/contact_db.hpp"
#include "contact/contact_guard.hpp"
#include "content/page.hpp"

// Renders section type "contact_form".
//
// The only input surface in this sub-project. Forms are where accessibility
// most often fails, so every control has a real <label>, errors are associated
// by aria-describedby, the error summary takes focus on failure, and success
// is announced through a live region.
std::unique_ptr<Wt::WWidget> make_contact_form_section(const section_entry&   section,
                                                       contact_db&            store,
                                                       contact::rate_limiter& limiter,
                                                       const std::string&     source_ip);
