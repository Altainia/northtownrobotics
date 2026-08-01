#pragma once

#include <Wt/WResource.h>

#include <filesystem>
#include <optional>
#include <string>

// Serves files from the media directory, which sits outside Wt's docroot and
// therefore cannot be served statically.
//
// In production Caddy serves /asset/img/* straight from disk and requests
// never reach this class; it exists so local development needs no reverse
// proxy, and so anything under /asset/ that Caddy does NOT recognise as an
// image path (see the Caddyfile) still lands here and gets refused.
//
// Invariant: assets are served from <media-dir>/img/ only. manifest.json —
// and anything else that lives directly in the media root — sits outside
// that tree on purpose. The manifest holds tier-2 person data (staff
// contacts, alumni entries, photo captions); serving it at a URL would
// defeat the entire reason that data is kept out of git in the first place.
// safe_resolve() enforces this by requiring the resolved path to fall under
// <root>/img, not merely under <root>.
class media_resource: public Wt::WResource
{
public:
	explicit media_resource(std::filesystem::path media_dir);
	~media_resource() override;

	// Resolve request_path under root, or nothing if it escapes <root>/img,
	// names a file that is not there, or resolves to something outside
	// <root>/img (e.g. manifest.json, which lives in root itself). The path
	// comes from the URL, so containment is the whole job.
	static std::optional<std::filesystem::path> safe_resolve(const std::filesystem::path& root,
	                                                         const std::string&           request_path);

	// Content-Type for a resolved path, by extension, case-insensitively (a
	// phone's camera commonly emits "IMG_1234.JPG"). Unrecognised extensions
	// fall back to application/octet-stream.
	static std::string mime_for(const std::filesystem::path& path);

protected:
	void handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response) override;

private:
	std::filesystem::path m_media_dir;
};
