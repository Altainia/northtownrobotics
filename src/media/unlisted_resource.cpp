#include "unlisted_resource.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>

#include <string>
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
		switch(kind)
		{
		case media::image_kind::png:
			return "image/png";
		case media::image_kind::webp:
			return "image/webp";
		case media::image_kind::svg:
			return "image/svg+xml";
		case media::image_kind::jpeg:
			break;
		}
		return "image/jpeg";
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
	// root included, is refused. media::resolve_within is the one copy of
	// that rule for files no entry names; delete and adopt use it too.
	const std::string_view top       = relative.starts_with("img/") ? "img" : media::pending_dirname;
	const auto             candidate = media::resolve_within(media_dir, top, relative);
	std::error_code        ec;
	if(!candidate.has_value() || !std::filesystem::is_regular_file(*candidate, ec) || ec)
	{
		return std::nullopt;
	}

	// Unlisted NOW, by spelling and as a canonical file (media::entry_naming),
	// so neither a symlink to a listed image, nor an entry spelling its path
	// oddly, nor a decoded %00 ("img/listed.png\0x": the kernel stops at the
	// NUL, so the file opened would be img/listed.png while the string
	// matches no entry) makes a listed file previewable here.
	const auto doc = current_manifest(media_dir);
	if(!doc.has_value() || media::entry_naming(*doc, media_dir, relative).has_value())
	{
		return std::nullopt;
	}

	// A picture the site accepts, by its bytes, read from the handle that is
	// then served.
	preview out;
	out.stream.open(*candidate, std::ios::binary);
	if(!out.stream)
	{
		return std::nullopt;
	}
	std::string head(media::sniff_prefix_bytes, '\0');
	out.stream.read(head.data(), static_cast<std::streamsize>(head.size()));
	head.resize(static_cast<std::size_t>(out.stream.gcount()));
	const auto kind = media::sniff(head);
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
	if(const auto* raw_token = request.getCookieValue(std::string{auth::session_cookie_name_for(request.urlScheme() == "https")}); raw_token != nullptr)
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
