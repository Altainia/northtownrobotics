#include "media_resource.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <utility>

std::string media_resource::mime_for(const std::filesystem::path& path)
{
	// Phones commonly emit "IMG_1234.JPG" — the extension check below is a
	// literal string match, so an uppercase extension would otherwise fall
	// through to the octet-stream default and the browser would refuse to
	// render it inline as an image.
	auto ext = path.extension().string();
	std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	if(ext == ".png")
	{
		return "image/png";
	}
	if(ext == ".jpg" || ext == ".jpeg")
	{
		return "image/jpeg";
	}
	if(ext == ".gif")
	{
		return "image/gif";
	}
	if(ext == ".webp")
	{
		return "image/webp";
	}
	if(ext == ".svg")
	{
		return "image/svg+xml";
	}
	if(ext == ".pdf")
	{
		return "application/pdf";
	}
	return "application/octet-stream";
}

media_resource::media_resource(std::filesystem::path media_dir): m_media_dir{std::move(media_dir)}
{
}

media_resource::~media_resource()
{
	beingDeleted();
}

std::optional<std::filesystem::path> media_resource::safe_resolve(const std::filesystem::path& root,
                                                                  const std::string&           request_path)
{
	if(request_path.empty())
	{
		return std::nullopt;
	}

	std::error_code ec;
	const auto      canonical_root = std::filesystem::weakly_canonical(root, ec);
	if(ec)
	{
		return std::nullopt;
	}

	// The served boundary is <root>/img, not <root> itself. A request path is
	// still resolved against the media root (asset paths recorded in the
	// manifest, and therefore the URLs built from them, already carry their
	// own "img/" segment — see asset_entry::path), but containment below is
	// checked against served_root, so nothing outside <root>/img — most
	// importantly manifest.json — can ever satisfy it.
	const auto served_root = std::filesystem::weakly_canonical(canonical_root / "img", ec);
	if(ec)
	{
		return std::nullopt;
	}

	// An absolute request path would make operator/ discard the root entirely.
	std::string relative = request_path;
	while(!relative.empty() && relative.front() == '/')
	{
		relative.erase(relative.begin());
	}
	if(relative.empty())
	{
		return std::nullopt;
	}

	const auto candidate = std::filesystem::weakly_canonical(canonical_root / relative, ec);
	if(ec)
	{
		return std::nullopt;
	}

	// Containment check after canonicalisation, so "img/../../x" is caught,
	// and against served_root (not canonical_root) so "img/../manifest.json"
	// — which cancels back out to the media root — is caught too.
	const auto root_str      = served_root.string();
	const auto candidate_str = candidate.string();
	if(candidate_str.size() <= root_str.size() || candidate_str.compare(0, root_str.size(), root_str) != 0 || candidate_str[root_str.size()] != std::filesystem::path::preferred_separator)
	{
		return std::nullopt;
	}

	if(!std::filesystem::is_regular_file(candidate, ec) || ec)
	{
		return std::nullopt;
	}

	return candidate;
}

void media_resource::handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response)
{
	// Set before any branch below — including the two 404 returns — so that
	// "on every media response" stays true for paths that never resolve to a
	// file, not only for the success path. A header set only after a
	// resolved-file check is the same mistake as one gated on content type:
	// safe today only because the 404 body is the fixed literal "Not found"
	// and never reflects request input, but silently reopened the moment
	// someone makes that body more informative — echoing the requested path,
	// say — on a response that would then carry neither header.
	//
	// SVG is servable and is made inert here rather than sanitised or
	// rejected: asset_image renders SVG through <img src>, which does not
	// execute script in any current browser, so the real vector is a direct
	// navigation to /asset/img/<key>.svg as a top-level document. 'sandbox'
	// with no allow-list gives that document a unique origin and no script.
	//
	// THIS IS HALF THE FIX. In production Caddy serves /asset/img/* straight
	// from disk and the request never reaches this code, so the same headers
	// are set in the Caddyfile. A Caddyfile that ships without them turns an
	// uploaded SVG into a stored XSS vector on the live domain —
	// docs/known-issues.md records it as a cutover blocker.
	response.addHeader("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; sandbox");
	response.addHeader("X-Content-Type-Options", "nosniff");

	const auto resolved = safe_resolve(m_media_dir, request.pathInfo());
	if(!resolved.has_value())
	{
		response.setStatus(404);
		response.setMimeType("text/plain");
		response.out() << "Not found";
		return;
	}

	std::ifstream file{*resolved, std::ios::binary};
	if(!file)
	{
		response.setStatus(404);
		response.setMimeType("text/plain");
		response.out() << "Not found";
		return;
	}

	response.setMimeType(media_resource::mime_for(*resolved));
	response.addHeader("Cache-Control", "public, max-age=3600");
	response.out() << file.rdbuf();
}
