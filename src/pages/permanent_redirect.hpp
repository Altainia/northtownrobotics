#pragma once

#include <Wt/WResource.h>

#include <string>

// Emits a real HTTP 301 for a retired URL.
//
// This exists because WApplication::setInternalPath() does NOT redirect: it
// rewrites the path inside an already-running session, emitting no Location
// header and no 3xx status, so the old URL answers 200 with the new page's
// content. Wt's own post-redirect-get path cannot help either — changeInternalPath
// sets renderedInternalPath_ and newInternalPath_ equal in one statement, and the
// redirect branch is gated on them differing.
//
// Mounted as a server resource, this runs before any session is created, so a
// crawler following a retired URL sees the redirect rather than duplicate content.
class permanent_redirect: public Wt::WResource
{
public:
	explicit permanent_redirect(std::string target);
	~permanent_redirect() override;

protected:
	void handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response) override;

private:
	std::string m_target;
};
