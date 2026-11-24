#pragma once

#include <Wt/WResource.h>

// GET /theme/<dark|auto|light>?return=<path>: sets (or, for auto, clears) the
// northtown_theme cookie and answers 303 to a guarded return path. Stateless
// on purpose -- no Wt session is created just to set a cookie -- and mounted
// the way /attachment/ is, so it never reaches page lookup. See theme.hpp
// for the choice parsing and the open-redirect guard.
class theme_resource final : public Wt::WResource
{
  public:
	~theme_resource() override { beingDeleted(); }

	void handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response) override;
};
