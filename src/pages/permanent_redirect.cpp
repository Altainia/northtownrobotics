#include "permanent_redirect.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>

#include <utility>

permanent_redirect::permanent_redirect(std::string target): m_target{std::move(target)}
{
}

permanent_redirect::~permanent_redirect()
{
	beingDeleted();
}

void permanent_redirect::handleRequest(const Wt::Http::Request& /*request*/, Wt::Http::Response& response)
{
	response.setStatus(301);
	response.addHeader("Location", m_target);
	// A permanent move is safe to cache, and caching it keeps the retired URLs
	// from costing a round trip forever.
	response.addHeader("Cache-Control", "public, max-age=86400");
}
