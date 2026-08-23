#include "attachment_guard.hpp"

#include <algorithm>
#include <cctype>
#include <optional>

namespace tasks
{
	namespace
	{
		// Directory components, from either a Unix or a Windows client, must
		// not travel into a stored filename: "../../etc/passwd" and
		// "C:\\evil\\x.step" both keep only what follows the last separator.
		std::string_view base_name_of(std::string_view filename)
		{
			const auto sep = filename.find_last_of("/\\");
			return sep == std::string_view::npos ? filename : filename.substr(sep + 1);
		}

		std::string lowercase(std::string_view text)
		{
			std::string out{text};
			std::transform(out.begin(), out.end(), out.begin(),
			  [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return out;
		}

		// The extension after base_name's LAST '.', lowercased. std::nullopt
		// when there is no usable stem or extension: no dot at all, a dot at
		// position 0 (a hidden file with an empty stem, ".step"), or a dot as
		// the last character (an empty extension, "part.").
		std::optional<std::string> extension_of(std::string_view base_name)
		{
			const auto dot = base_name.find_last_of('.');
			if(dot == std::string_view::npos || dot == 0 || dot == base_name.size() - 1)
			{
				return std::nullopt;
			}
			return lowercase(base_name.substr(dot + 1));
		}

		// Not on the CAD/document allow-list below — a separate, narrower
		// question of "does this filename claim to be one of the two image
		// formats sniff() recognises," asked only once sniff() has already
		// said the bytes are not one.
		bool is_image_extension(const std::string& ext)
		{
			return ext == "jpg" || ext == "jpeg" || ext == "png";
		}

		bool on_allow_list(const std::string& ext)
		{
			return std::find(allowed_extensions.begin(), allowed_extensions.end(), ext) != allowed_extensions.end();
		}
	} // namespace

	bool is_allowed_extension(std::string_view filename)
	{
		const auto ext = extension_of(base_name_of(filename));
		return ext.has_value() && on_allow_list(*ext);
	}

	std::expected<accepted_attachment, attachment_error>
	accept_attachment(const std::string& client_filename, std::string_view bytes)
	{
		if(bytes.empty())
		{
			return std::unexpected(attachment_error::empty);
		}
		if(bytes.size() > max_attachment_bytes)
		{
			return std::unexpected(attachment_error::too_large);
		}

		const std::string display_name{base_name_of(client_filename)};

		// Type by magic bytes, never by extension. Sniff runs before the
		// extension is ever looked at, so a real image is stripped and
		// stored as what it is, whatever name it carries.
		if(const auto kind = media::sniff(bytes); kind.has_value())
		{
			const auto stripped = media::strip_metadata(bytes);
			if(!stripped.error.empty())
			{
				// The signature matched but the bytes past it did not
				// decode — malformed, not merely differently-typed.
				return std::unexpected(attachment_error::not_an_image);
			}
			const std::string kind_name = *kind == media::image_kind::png ? "png" : "jpeg";
			return accepted_attachment{kind_name, stripped.bytes, display_name};
		}

		const auto ext = extension_of(base_name_of(client_filename));
		if(!ext.has_value())
		{
			return std::unexpected(attachment_error::bad_name);
		}

		if(is_image_extension(*ext))
		{
			// Claims to be a JPEG or PNG and sniff just said it is not.
			// Refused outright: falling through to the allow-list below
			// would store it as an inert blob under a name that lies about
			// it.
			return std::unexpected(attachment_error::not_an_image);
		}

		if(!on_allow_list(*ext))
		{
			return std::unexpected(attachment_error::disallowed_type);
		}

		return accepted_attachment{*ext, std::string(bytes), display_name};
	}
} // namespace tasks
