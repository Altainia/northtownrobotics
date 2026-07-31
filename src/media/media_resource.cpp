#include "media_resource.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>

#include <fstream>
#include <utility>

namespace
{
	std::string mime_for(const std::filesystem::path& path)
	{
		const auto ext = path.extension().string();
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
} // namespace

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

	// Containment check after canonicalisation, so "img/../../x" is caught.
	const auto root_str      = canonical_root.string();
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

	response.setMimeType(mime_for(*resolved));
	response.addHeader("Cache-Control", "public, max-age=3600");
	response.out() << file.rdbuf();
}
