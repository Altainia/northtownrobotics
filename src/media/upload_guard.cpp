#include "upload_guard.hpp"

#include <cctype>

namespace media
{
	std::optional<image_kind> sniff(std::string_view bytes)
	{
		// Compared as unsigned: char is signed on this platform, so a literal
		// comparison against '\x89' would be a comparison against a negative
		// number and silently never match.
		const auto at = [bytes](std::size_t index) -> unsigned char
		{
			return static_cast<unsigned char>(bytes[index]);
		};

		if(bytes.size() >= 8 && at(0) == 0x89 && at(1) == 'P' && at(2) == 'N' && at(3) == 'G' && at(4) == 0x0D &&
		   at(5) == 0x0A && at(6) == 0x1A && at(7) == 0x0A)
		{
			return image_kind::png;
		}

		// SOI followed by any marker. Matching the full JFIF signature would
		// reject an Exif JPEG, and every phone emits one or the other.
		if(bytes.size() >= 4 && at(0) == 0xFF && at(1) == 0xD8 && at(2) == 0xFF)
		{
			return image_kind::jpeg;
		}

		return std::nullopt;
	}

	std::string extension_for(image_kind kind)
	{
		return kind == image_kind::png ? ".png" : ".jpg";
	}

	std::optional<std::string> filename_for(const std::string& asset_key, image_kind kind)
	{
		// Deliberately not paths::slugify: this must not grow a dependency on a
		// header about URL paths, and the rule here is narrower — every run of
		// anything that is not a letter or a digit becomes one hyphen, and the
		// result is trimmed. That is enough to make traversal, separators and
		// leading dots unrepresentable.
		std::string out;
		out.reserve(asset_key.size());
		bool pending_hyphen = false;
		for(const unsigned char c: asset_key)
		{
			if(std::isalnum(c) != 0)
			{
				if(pending_hyphen && !out.empty())
				{
					out.push_back('-');
				}
				pending_hyphen = false;
				out.push_back(static_cast<char>(std::tolower(c)));
			}
			else
			{
				pending_hyphen = true;
			}
		}

		// An asset key that is empty or entirely punctuation slugifies to an
		// empty stem. Returning it anyway would produce a bare extension like
		// ".png" — a hidden file with no name on disk — which is not a
		// filename, it is a different failure wearing a filename's shape.
		if(out.empty())
		{
			return std::nullopt;
		}

		return out + extension_for(kind);
	}

} // namespace media
