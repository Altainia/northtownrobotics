#include "unlisted_resource.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>

#include <array>
#include <system_error>

#include "auth/capability.hpp"
#include "auth/session_cookie.hpp"
#include "auth/user_db.hpp"
#include "media/manifest_document.hpp"
#include "media/media_scanner.hpp"
#include "media/media_store.hpp"
#include "media/upload_guard.hpp"
#include "text.hpp"

namespace
{
	// True when `candidate` lies strictly inside `root`, with a separator
	// boundary so "img-private" never passes for "img". Both canonical.
	bool strictly_inside(const std::filesystem::path& root, const std::filesystem::path& candidate)
	{
		const auto root_str      = root.string();
		const auto candidate_str = candidate.string();
		return candidate_str.size() > root_str.size() && candidate_str.compare(0, root_str.size(), root_str) == 0 &&
		       candidate_str[root_str.size()] == std::filesystem::path::preferred_separator;
	}

	// The manifest as it is on disk at this instant, or nullopt when what is
	// listed cannot be told: it exists but cannot be read, or does not parse.
	// No manifest at all is an empty list, as manifest_writer::load and the
	// dashboard read it. Never cached: a file listed a moment ago must stop
	// being previewable the moment it is.
	std::optional<media::manifest_document> current_manifest(const std::filesystem::path& media_dir)
	{
		const auto      path = media_dir / media::manifest_filename;
		std::error_code ec;
		const bool      exists = std::filesystem::exists(path, ec);
		if(ec)
		{
			return std::nullopt;
		}
		if(!exists)
		{
			return media::manifest_document{};
		}

		const auto text = text::read_file(path);
		if(!text.has_value())
		{
			return std::nullopt;
		}
		// The source name never reaches anything: the errors are discarded.
		auto parsed = media::parse_manifest(*text, "the image list");
		if(!parsed.errors.empty())
		{
			return std::nullopt;
		}
		return std::move(parsed.document);
	}

	std::string mime_for(media::image_kind kind)
	{
		return kind == media::image_kind::png ? "image/png" : "image/jpeg";
	}
} // namespace

unlisted_resource::unlisted_resource(std::filesystem::path media_dir, std::string db_path):
  m_media_dir{std::move(media_dir)}, m_db_path{std::move(db_path)}
{
}

unlisted_resource::~unlisted_resource()
{
	beingDeleted();
}

bool unlisted_resource::authorized(const auth::session_data& session)
{
	return session.logged_in && auth::can(session.capabilities, auth::capability::administer_site);
}

std::vector<std::pair<std::string, std::string>> unlisted_resource::hardened_headers()
{
	return {
	  // Not public, max-age=3600 as /asset/ sends: a picture nobody chose to
	  // publish must not linger in a browser cache or reach a shared one.
	  {"Cache-Control", "no-store, private"},
	  {"Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; sandbox"},
	  {"X-Content-Type-Options", "nosniff"},
	};
}

std::optional<unlisted_resource::preview> unlisted_resource::resolve(const std::filesystem::path& media_dir,
                                                                     std::string_view             request_path)
{
	// One leading '/', as pathInfo() gives it. Exactly one: "//img/x" is then
	// "/img/x", which the rule below refuses, rather than being trimmed into
	// something that passes.
	if(request_path.starts_with('/'))
	{
		request_path.remove_prefix(1);
	}

	// The one path rule (img/ or pending/, no empty, "." or ".." segment, no
	// backslash): what validate_manifest and media::store_file apply too.
	const std::string relative{request_path};
	if(!media::is_store_relative_path(relative))
	{
		return std::nullopt;
	}

	// Containment after canonicalisation, against the directory the path
	// itself names — so a symlink in img/ pointing anywhere else, the media
	// root included, is refused. media_resource::safe_resolve's technique; it
	// hard-codes img/, and pending/ is served here too.
	const std::string_view top = relative.starts_with("img/") ? "img" : media::pending_dirname;
	std::error_code        ec;
	const auto             canonical_root = std::filesystem::weakly_canonical(media_dir, ec);
	if(ec)
	{
		return std::nullopt;
	}
	const auto served_root = std::filesystem::weakly_canonical(canonical_root / top, ec);
	if(ec)
	{
		return std::nullopt;
	}
	const auto candidate = std::filesystem::weakly_canonical(canonical_root / relative, ec);
	if(ec || !strictly_inside(served_root, candidate))
	{
		return std::nullopt;
	}
	if(!std::filesystem::is_regular_file(candidate, ec) || ec)
	{
		return std::nullopt;
	}

	// Unlisted NOW. Compared as canonical files rather than as strings, so
	// neither a symlink to a listed image, nor an entry spelling its path
	// oddly, nor a decoded %00 ("img/listed.png\0x": the kernel stops at the
	// NUL, so the file opened would be img/listed.png while the string
	// matches no entry) makes a listed file previewable here. Every entry
	// counts, valid or not, an unfinished pending/ upload included.
	const auto doc = current_manifest(media_dir);
	if(!doc.has_value())
	{
		return std::nullopt;
	}
	for(const auto& asset: doc->assets)
	{
		std::error_code entry_error;
		const auto      named = std::filesystem::weakly_canonical(canonical_root / asset.path, entry_error);
		if(asset.path == relative || (!entry_error && named == candidate))
		{
			return std::nullopt;
		}
	}

	// A picture the site accepts, by its bytes, read from the handle that is
	// then served.
	preview out;
	out.stream.open(candidate, std::ios::binary);
	if(!out.stream)
	{
		return std::nullopt;
	}
	std::array<char, 8> head{};
	out.stream.read(head.data(), static_cast<std::streamsize>(head.size()));
	const auto kind = media::sniff(std::string_view{head.data(), static_cast<std::size_t>(out.stream.gcount())});
	if(!kind.has_value())
	{
		return std::nullopt;
	}
	out.stream.clear();
	out.stream.seekg(0);
	if(!out.stream)
	{
		return std::nullopt;
	}
	out.mime = mime_for(*kind);
	return out;
}

void unlisted_resource::refuse(Wt::Http::Response& response)
{
	response.setStatus(404);
	response.setMimeType("text/plain");
	response.out() << "Not found";
}

void unlisted_resource::handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response)
{
	// Before any branch, so every refusal carries them too.
	for(const auto& [name, value]: hardened_headers())
	{
		response.addHeader(name, value);
	}

	// A fresh read-only lookup per request, for the reasons
	// attachment_resource::handleRequest gives: httpd threads, and no schema
	// DDL on a hot path.
	auth::session_data session;
	if(const auto* raw_token = request.getCookieValue(std::string{auth::session_cookie_name}); raw_token != nullptr)
	{
		auth::user_db users{m_db_path, auth::read_only_session_lookup};
		users.verify_session_token(*raw_token, session);
	}
	if(!authorized(session))
	{
		refuse(response);
		return;
	}

	auto served = resolve(m_media_dir, request.pathInfo());
	if(!served.has_value())
	{
		refuse(response);
		return;
	}

	response.setMimeType(served->mime);
	response.out() << served->stream.rdbuf();
}
