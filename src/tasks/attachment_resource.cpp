#include "attachment_resource.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <utility>

namespace
{
	std::string lowercase(std::string_view text)
	{
		std::string out{text};
		std::transform(out.begin(), out.end(), out.begin(),
		  [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return out;
	}
} // namespace

attachment_resource::attachment_resource(std::filesystem::path media_dir): m_media_dir{std::move(media_dir)}
{
}

attachment_resource::~attachment_resource()
{
	beingDeleted();
}

std::string attachment_resource::stored_name_for(long long id, std::string_view kind)
{
	return std::to_string(id) + "." + std::string(kind);
}

// media_resource::safe_resolve is the model for this containment rule, and
// this is a deliberate reimplementation of its technique rather than a
// call to it: that function hard-codes its served boundary as "<root>/img"
// (canonical_root / "img", literally, in media_resource.cpp), so it cannot
// be pointed at "<root>/tasks" without editing media_resource itself --
// which this task's brief does not include in its file list. Reported
// rather than silently duplicated: the containment *rule* (canonicalise
// both sides, then require a path-separator-bounded prefix match against a
// specific subdirectory of root, not root itself) is copied exactly; only
// the fixed subdirectory name differs.
std::optional<std::filesystem::path> attachment_resource::safe_resolve(const std::filesystem::path& root,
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

	// The served boundary is <root>/tasks, not <root> itself -- see the
	// comment above.
	const auto served_root = std::filesystem::weakly_canonical(canonical_root / "tasks", ec);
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

	const auto candidate = std::filesystem::weakly_canonical(canonical_root / "tasks" / relative, ec);
	if(ec)
	{
		return std::nullopt;
	}

	// Containment check after canonicalisation, so "tasks/../../x" is
	// caught, with a path-separator boundary so a sibling directory that
	// merely starts with the same characters (e.g. "tasks-private") cannot
	// satisfy a naive prefix test.
	const auto root_str      = served_root.string();
	const auto candidate_str = candidate.string();
	if(candidate_str.size() <= root_str.size() || candidate_str.compare(0, root_str.size(), root_str) != 0 ||
	   candidate_str[root_str.size()] != std::filesystem::path::preferred_separator)
	{
		return std::nullopt;
	}

	if(!std::filesystem::is_regular_file(candidate, ec) || ec)
	{
		return std::nullopt;
	}

	return candidate;
}

bool attachment_resource::is_image_kind(std::string_view kind)
{
	return kind == "jpeg" || kind == "png";
}

std::string attachment_resource::mime_for_kind(std::string_view kind)
{
	if(kind == "jpeg")
	{
		return "image/jpeg";
	}
	if(kind == "png")
	{
		return "image/png";
	}
	if(kind == "pdf")
	{
		return "application/pdf";
	}
	if(kind == "csv")
	{
		return "text/csv";
	}
	if(kind == "txt")
	{
		return "text/plain";
	}
	// step, stl, f3d, and anything this layer has never heard of: no
	// browser-meaningful MIME type exists for the CAD formats, and
	// Content-Disposition: attachment makes the exact value moot.
	return "application/octet-stream";
}

std::optional<std::string> attachment_resource::sanitize_disposition_filename(std::string_view raw)
{
	std::string out;
	out.reserve(raw.size());
	for(const unsigned char c: raw)
	{
		if(c == '"' || c == '\\')
		{
			out.push_back('_');
			continue;
		}
		if(c < 0x20 || c == 0x7F)
		{
			// Control characters, CR and LF included: dropped outright
			// rather than substituted with something else, so nothing here
			// can ever start a second header line.
			continue;
		}
		if(c > 0x7E)
		{
			// Non-ASCII: replaced rather than attempting RFC 5987
			// filename* encoding, which this suggested-name-only feature
			// does not need.
			out.push_back('_');
			continue;
		}
		out.push_back(static_cast<char>(c));
	}
	// A generous cap, not a security boundary: keeps a pathological query
	// value from growing the response header section without bound.
	if(out.size() > 200)
	{
		out.resize(200);
	}
	if(out.empty())
	{
		return std::nullopt;
	}
	return out;
}

std::optional<std::string> attachment_resource::disposition_for_kind(std::string_view                  kind,
                                                                      const std::optional<std::string>& filename)
{
	if(is_image_kind(kind))
	{
		return std::nullopt;
	}
	if(filename.has_value())
	{
		return "attachment; filename=\"" + *filename + "\"";
	}
	return "attachment";
}

std::vector<std::pair<std::string, std::string>> attachment_resource::hardened_headers()
{
	return {
	  {"Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; sandbox"},
	  {"X-Content-Type-Options", "nosniff"},
	};
}

void attachment_resource::handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response)
{
	// Set before any branch below -- including the two 404 returns -- so
	// that "on every attachment response" stays true for paths that never
	// resolve to a file, not only for the success path. tier-2's first
	// draft of this pattern (media_resource) set these only on the success
	// path; docs/known-issues.md records why that was wrong.
	for(const auto& [name, value]: hardened_headers())
	{
		response.addHeader(name, value);
	}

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

	// The resolved file's own extension IS `kind`: stored_name_for builds
	// it as "<id>.<kind>" and nothing else ever writes into this
	// directory. Recovering kind this way means this resource never reads
	// display_name at all -- there is nothing here for a client-supplied
	// filename to inject into via Content-Type.
	auto ext = resolved->extension().string();
	if(!ext.empty() && ext.front() == '.')
	{
		ext.erase(ext.begin());
	}
	const auto kind = lowercase(ext);

	// The one place a client-influenced string can reach a header: an
	// optional "name" query parameter naming what the browser should
	// suggest saving the download as. Sanitized before it ever touches a
	// header -- see sanitize_disposition_filename's comment. Omitted
	// entirely (nullopt) if absent or if nothing survives sanitization, in
	// which case Content-Disposition falls back to the bare "attachment"
	// token this class's own header contract promises.
	std::optional<std::string> filename;
	if(const auto* name = request.getParameter("name"); name != nullptr)
	{
		filename = sanitize_disposition_filename(*name);
	}

	if(const auto disposition = disposition_for_kind(kind, filename); disposition.has_value())
	{
		response.addHeader("Content-Disposition", *disposition);
	}

	response.setMimeType(mime_for_kind(kind));
	response.out() << file.rdbuf();
}
