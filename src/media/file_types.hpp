#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "text.hpp"

// The one list of file types the site stores and serves outside its image
// list: task attachments today, the team documents page next. Header-only,
// no Wt. The list is closed on purpose: growing it is a deliberate edit
// here, never an absent check, because it is the line between hosting a
// robotics team's files and hosting arbitrary bytes at a URL members open.
namespace media
{
	// Non-image kinds: a lower-case extension without the dot.
	inline constexpr std::array<std::string_view, 9> file_kinds{"pdf", "docx", "xlsx", "pptx", "csv",
	                                                            "txt", "step", "stl",  "f3d"};
	// The image kinds the site's pipeline sniffs; never taken from a name.
	inline constexpr std::array<std::string_view, 4> image_file_kinds{"jpeg", "png", "webp", "svg"};

	constexpr bool is_file_kind(std::string_view kind)
	{
		for(const auto k: file_kinds)
		{
			if(k == kind)
			{
				return true;
			}
		}
		return false;
	}

	constexpr bool is_served_kind(std::string_view kind)
	{
		if(is_file_kind(kind))
		{
			return true;
		}
		for(const auto k: image_file_kinds)
		{
			if(k == kind)
			{
				return true;
			}
		}
		return false;
	}

	// The file kind a client's file name claims, from its last extension
	// (any case), or nothing: no extension, no stem, or an extension that is
	// not in file_kinds. ".jpg" is nothing too, because an image is judged by
	// its bytes, never its name.
	inline std::optional<std::string> file_kind_for_name(std::string_view client_filename)
	{
		const auto sep  = client_filename.find_last_of("/\\");
		const auto base = sep == std::string_view::npos ? client_filename : client_filename.substr(sep + 1);
		const auto dot  = base.find_last_of('.');
		if(dot == std::string_view::npos || dot == 0 || dot == base.size() - 1)
		{
			return std::nullopt;
		}
		auto ext = text::to_lower(base.substr(dot + 1));
		if(!is_file_kind(ext))
		{
			return std::nullopt;
		}
		return ext;
	}

	// Content-Type for a kind, never for a filename. CAD formats and anything
	// unknown are application/octet-stream.
	constexpr std::string_view mime_for_kind(std::string_view kind)
	{
		if(kind == "jpeg")
		{
			return "image/jpeg";
		}
		if(kind == "png")
		{
			return "image/png";
		}
		if(kind == "webp")
		{
			return "image/webp";
		}
		if(kind == "svg")
		{
			return "image/svg+xml";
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
		if(kind == "docx")
		{
			return "application/vnd.openxmlformats-officedocument.wordprocessingml.document";
		}
		if(kind == "xlsx")
		{
			return "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet";
		}
		if(kind == "pptx")
		{
			return "application/vnd.openxmlformats-officedocument.presentationml.presentation";
		}
		return "application/octet-stream";
	}

	// What a person reads for a kind; "File" for one not listed.
	constexpr std::string_view type_label(std::string_view kind)
	{
		if(kind == "pdf")
		{
			return "PDF";
		}
		if(kind == "docx")
		{
			return "Word";
		}
		if(kind == "xlsx")
		{
			return "Excel";
		}
		if(kind == "pptx")
		{
			return "PowerPoint";
		}
		if(kind == "csv")
		{
			return "CSV";
		}
		if(kind == "txt")
		{
			return "Text";
		}
		if(kind == "step")
		{
			return "STEP";
		}
		if(kind == "stl")
		{
			return "STL";
		}
		if(kind == "f3d")
		{
			return "F3D";
		}
		if(kind == "jpeg")
		{
			return "JPEG";
		}
		if(kind == "png")
		{
			return "PNG";
		}
		if(kind == "webp")
		{
			return "WebP";
		}
		if(kind == "svg")
		{
			return "SVG";
		}
		return "File";
	}

	// The labels of `kinds`, in that order, ", " between them and `last`
	// before the final one: kind_list(image_file_kinds, " or ") is "JPEG,
	// PNG, WebP or SVG". Every sentence that says what is accepted is built
	// from this, so it can never name a list other than the one enforced.
	inline std::string kind_list(std::span<const std::string_view> kinds, std::string_view last)
	{
		std::string out;
		for(std::size_t i = 0; i < kinds.size(); ++i)
		{
			if(i > 0)
			{
				out += i + 1 == kinds.size() ? last : std::string_view{", "};
			}
			out += type_label(kinds[i]);
		}
		return out;
	}

	// An extension (without the dot, any case) an image kind is written with:
	// each of image_file_kinds, and "jpg", JPEG's other spelling. Asked only
	// once the bytes have said they are not an image, to tell a misnamed file
	// from one of another kind.
	inline bool is_image_extension(std::string_view ext)
	{
		const auto lower = text::to_lower(ext);
		if(lower == "jpg")
		{
			return true;
		}
		for(const auto k: image_file_kinds)
		{
			if(k == lower)
			{
				return true;
			}
		}
		return false;
	}
} // namespace media
