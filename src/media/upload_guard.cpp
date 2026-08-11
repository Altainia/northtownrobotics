#include "upload_guard.hpp"

#include <cctype>
#include <cstddef>
#include <string>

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

	namespace
	{
		// Markers with no length field and no payload.
		bool is_standalone_marker(unsigned char marker)
		{
			// RST0-RST7, SOI, EOI, TEM.
			return (marker >= 0xD0 && marker <= 0xD9) || marker == 0x01;
		}

		// Kept because dropping it produces a file that does not decode.
		// Everything not named here is metadata by elimination — which is the
		// safe direction to be wrong in: a new APPn marker invented tomorrow is
		// dropped by default rather than passed through by default.
		bool is_image_critical_jpeg_segment(unsigned char marker)
		{
			if(marker == 0xC4 || marker == 0xDB || marker == 0xDD || marker == 0xDA)
			{
				return true; // DHT, DQT, DRI, SOS
			}
			// SOF0-SOF15. C4 is DHT, C8 is JPG and CC is DAC — none of them a
			// frame header, and the first is already accepted above.
			if(marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC)
			{
				return true;
			}
			return false;
		}
	} // namespace

	strip_result strip_jpeg(std::string_view input)
	{
		if(sniff(input) != image_kind::jpeg)
		{
			return {{}, "That file is not a JPEG."};
		}

		const auto at = [input](std::size_t index) -> unsigned char
		{
			return static_cast<unsigned char>(input[index]);
		};

		std::string out{"\xFF\xD8", 2};
		std::size_t pos      = 2; // past SOI
		bool        saw_scan = false;

		while(pos < input.size())
		{
			// Fill bytes before a marker are legal and real encoders emit them.
			if(at(pos) != 0xFF)
			{
				return {{}, "That JPEG is malformed and was not uploaded."};
			}
			while(pos < input.size() && at(pos) == 0xFF)
			{
				++pos;
			}
			if(pos >= input.size())
			{
				return {{}, "That JPEG ends in the middle of a marker and was not uploaded."};
			}

			const unsigned char marker = at(pos);
			++pos;

			if(marker == 0xD9) // EOI
			{
				out += std::string{"\xFF\xD9", 2};
				// Anything after EOI is trailing junk — a favourite place to
				// hide a payload — and is discarded with everything else.
				break;
			}

			if(is_standalone_marker(marker))
			{
				// RSTn outside a scan is meaningless; inside one it is copied
				// with the entropy data below, not here.
				continue;
			}

			if(pos + 2 > input.size())
			{
				return {{}, "That JPEG ends in the middle of a segment and was not uploaded."};
			}
			const std::size_t length = (static_cast<std::size_t>(at(pos)) << 8) | at(pos + 1);
			// The length counts its own two bytes, so anything below 2 is
			// impossible and anything past the end is a claim about memory this
			// file does not own.
			if(length < 2 || pos + length > input.size())
			{
				return {{}, "That JPEG's internal lengths do not add up and was not uploaded."};
			}

			if(marker == 0xDA) // SOS: header, then entropy data to EOI
			{
				saw_scan = true;
				out.push_back('\xFF');
				out.push_back(static_cast<char>(marker));
				out += input.substr(pos, length);

				std::size_t scan = pos + length;
				// Copy entropy-coded data verbatim until EOI. A 0xFF inside it
				// is escaped as FF 00, and RSTn markers are legal within it, so
				// neither ends the scan.
				while(scan + 1 < input.size())
				{
					if(at(scan) == 0xFF && at(scan + 1) != 0x00 && !(at(scan + 1) >= 0xD0 && at(scan + 1) <= 0xD7))
					{
						break;
					}
					++scan;
				}
				out += input.substr(pos + length, scan - (pos + length));
				pos = scan;
				continue;
			}

			if(is_image_critical_jpeg_segment(marker))
			{
				out.push_back('\xFF');
				out.push_back(static_cast<char>(marker));
				out += input.substr(pos, length);
			}
			// Everything else — every APPn, every COM — is dropped without
			// being copied anywhere. That is the whole point.

			pos += length;
		}

		if(!saw_scan)
		{
			return {{}, "That file has no image data in it and was not uploaded."};
		}
		if(out.size() < 2 || out.compare(out.size() - 2, 2, std::string{"\xFF\xD9", 2}) != 0)
		{
			// A file that ran out before EOI. Refuse rather than close it
			// ourselves: an image we had to repair is an image we do not
			// understand.
			return {{}, "That JPEG is incomplete and was not uploaded."};
		}
		return {out, {}};
	}

} // namespace media
