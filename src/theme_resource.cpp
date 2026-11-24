#include "theme_resource.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>

#include <string>

#include "theme.hpp"

namespace
{
	constexpr auto one_year_seconds = 31536000;

	std::string set_cookie_value(theme::choice picked, bool secure)
	{
		std::string cookie{theme::cookie_name};
		cookie += '=';
		if(picked == theme::choice::auto_)
		{
			// Auto is the absence of the cookie, not a third stored value.
			cookie += "; Path=/; Max-Age=0; Expires=Thu, 01 Jan 1970 00:00:00 GMT";
		}
		else
		{
			cookie += theme::attribute_value(picked);
			cookie += "; Path=/; Max-Age=" + std::to_string(one_year_seconds);
		}
		// Deliberately not HttpOnly: theme.js writes the same cookie.
		cookie += "; SameSite=Lax";
		if(secure)
		{
			cookie += "; Secure";
		}
		return cookie;
	}
} // namespace

void theme_resource::handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response)
{
	// pathInfo is the part after the mount point: "/dark".
	std::string_view name{request.pathInfo()};
	if(!name.empty() && name.front() == '/')
	{
		name.remove_prefix(1);
	}

	const auto picked = theme::parse_choice(name);
	if(!picked.has_value())
	{
		response.setStatus(404);
		response.setMimeType("text/plain");
		response.out() << "Not found";
		return;
	}

	const auto* const return_to = request.getParameter("return");

	response.setStatus(303);
	response.addHeader("Set-Cookie", set_cookie_value(*picked, request.urlScheme() == "https"));
	response.addHeader("Location", theme::safe_return(return_to != nullptr ? *return_to : std::string{}));
	// A redirect that sets state must never be replayed from a cache.
	response.addHeader("Cache-Control", "no-store");
}
