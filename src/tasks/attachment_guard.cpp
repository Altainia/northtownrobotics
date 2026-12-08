#include "attachment_guard.hpp"

#include <algorithm>
#include <optional>
#include <ranges>
#include <stdexcept>

#include "media/file_types.hpp"
#include "media/image_shrink.hpp"
#include "text.hpp"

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
			return text::to_lower(base_name.substr(dot + 1));
		}

		// Not on the CAD/document allow-list below — a separate, narrower
		// question of "does this filename claim to be one of the image
		// formats an attachment may be," asked only once sniff() has already
		// said the bytes are not one.
		bool is_image_extension(const std::string& ext)
		{
			return ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "webp" || ext == "svg";
		}

		std::string kind_name(media::image_kind kind)
		{
			switch(kind)
			{
			case media::image_kind::jpeg:
				return "jpeg";
			case media::image_kind::png:
				return "png";
			case media::image_kind::webp:
				return "webp";
			case media::image_kind::svg:
				return "svg";
			}
			// Every kind is named above; a value outside the enum is a bug,
			// never a JPEG.
			throw std::logic_error{"kind_name: an image kind with no name"};
		}

		bool on_allow_list(const std::string& ext)
		{
			return media::is_file_kind(ext);
		}
	} // namespace

	std::expected<accepted_attachment, attachment_error>
	accept_attachment(const std::string& client_filename, std::string_view bytes, std::size_t max_non_image_bytes)
	{
		if(bytes.empty())
		{
			return std::unexpected(attachment_error{attachment_error::empty, {}});
		}

		const std::string display_name{base_name_of(client_filename)};

		// Type by magic bytes, never by extension. An image goes through the
		// site's own upload path — media::prepare_upload, the one function
		// /admin/media and the photo tray call — and takes its verdict and
		// its sentence as they are.
		if(const auto kind = media::sniff(bytes); kind.has_value())
		{
			auto prepared = media::prepare_upload(bytes);
			if(!prepared.error.empty())
			{
				const auto why = bytes.size() > media::max_received_bytes ? attachment_error::too_large
				                                                          : attachment_error::image_refused;
				return std::unexpected(attachment_error{why, std::move(prepared.error)});
			}
			return accepted_attachment{kind_name(prepared.kind), std::move(prepared.bytes), display_name,
			                           std::move(prepared.notes)};
		}

		const auto ext = extension_of(base_name_of(client_filename));
		if(!ext.has_value())
		{
			return std::unexpected(attachment_error{attachment_error::bad_name, {}});
		}

		if(is_image_extension(*ext))
		{
			// Claims to be an image and sniff just said it is not. Refused
			// outright: falling through to the allow-list below would store
			// it as an inert blob under a name that lies about it.
			return std::unexpected(attachment_error{attachment_error::not_an_image, {}});
		}

		if(!on_allow_list(*ext))
		{
			return std::unexpected(attachment_error{attachment_error::disallowed_type, {}});
		}

		// The board's limit, after the type: a refused type says so whatever
		// its size, and the size sentence is only ever about a file the board
		// would otherwise take.
		if(bytes.size() > max_non_image_bytes)
		{
			return std::unexpected(attachment_error{attachment_error::too_large, {}});
		}

		return accepted_attachment{*ext, std::string(bytes), display_name, {}};
	}
} // namespace tasks
