#include "upload_guard.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "media/svg_clean.hpp"
#include "text.hpp"

namespace media
{
	std::optional<image_kind> sniff(std::string_view bytes)
	{
		// Compared as unsigned: char is signed on this platform, so a literal
		// comparison against '\x89' would be a comparison against a negative
		// number and silently never match.
		const auto at = [bytes](std::size_t index) -> unsigned char {
			return static_cast<unsigned char>(bytes[index]);
		};

		if(bytes.size() >= 8 && at(0) == 0x89 && at(1) == 'P' && at(2) == 'N' && at(3) == 'G' && at(4) == 0x0D &&
		   at(5) == 0x0A && at(6) == 0x1A && at(7) == 0x0A)
		{
			return image_kind::png;
		}

		// RIFF is a container: the form type at bytes 8-11 is what says WebP,
		// and a WAVE or AVI shares the first four bytes.
		if(bytes.size() >= 12 && bytes.substr(0, 4) == "RIFF" && bytes.substr(8, 4) == "WEBP")
		{
			return image_kind::webp;
		}

		// SOI followed by any marker. Matching the full JFIF signature would
		// reject an Exif JPEG, and every phone emits one or the other.
		if(bytes.size() >= 4 && at(0) == 0xFF && at(1) == 0xD8 && at(2) == 0xFF)
		{
			return image_kind::jpeg;
		}

		// A cheap claim, not a verdict: after an optional UTF-8 byte order
		// mark and whitespace the text begins as an SVG file does, and "<svg"
		// is within the first sniff_prefix_bytes. clean_svg is the verdict
		// for anything listed; for serving, the CSP makes a wrong claim
		// harmless. "<!DOCTYPE html>" and "<html>" do not begin that way.
		{
			auto text = bytes.substr(0, sniff_prefix_bytes);
			if(text.starts_with("\xEF\xBB\xBF"))
			{
				text.remove_prefix(3);
			}
			const auto first = text.find_first_not_of(" \t\r\n");
			if(first != std::string_view::npos)
			{
				const auto start = text.substr(first);
				if((start.starts_with("<?xml") || start.starts_with("<!--") || start.starts_with("<svg")) &&
				   start.find("<svg") != std::string_view::npos)
				{
					return image_kind::svg;
				}
			}
		}

		return std::nullopt;
	}

	std::string notes_sentence(const std::vector<std::string>& notes)
	{
		if(notes.empty())
		{
			return {};
		}
		return "Removed from the SVG: " + text::join(notes, "; ") + ".";
	}

	std::string extension_for(image_kind kind)
	{
		switch(kind)
		{
		case image_kind::png:
			return ".png";
		case image_kind::webp:
			return ".webp";
		case image_kind::svg:
			return ".svg";
		case image_kind::jpeg:
			break;
		}
		return ".jpg";
	}

	std::optional<std::string> filename_for(const std::string& asset_key, image_kind kind)
	{
		// text::slugify, which paths::slugify also forwards to. This used to be
		// its own copy of the same loop, under a comment reading "deliberately
		// not paths::slugify … the rule here is narrower". The dependency
		// objection was fair — this module is about image bytes and should not
		// include a header about URL paths — but "narrower" was not true: the
		// two loops were character-for-character identical, and the comment
		// asserting they differed is what would have stopped anyone noticing
		// when one of them changed. text.hpp is the shared home that answers the
		// objection without the duplication.
		//
		// Every run of anything that is not a letter or a digit becomes one
		// hyphen, and the result is trimmed. That is enough to make traversal,
		// separators and leading dots unrepresentable.
		const auto out = text::slugify(asset_key);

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

		const auto at = [input](std::size_t index) -> unsigned char {
			return static_cast<unsigned char>(input[index]);
		};

		std::string out{"\xFF\xD8", 2};
		std::size_t pos      = 2; // past SOI
		bool        saw_scan = false;
		bool        saw_eoi  = false;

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
				saw_eoi = true;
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
				// Ran out with no marker: the last byte is scan data too, and
				// the file is incomplete (no EOI), never "malformed" because
				// the walk stopped one byte short of the end.
				if(scan + 1 >= input.size())
				{
					scan = input.size();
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
			else if(marker == 0xEE && length >= 14 && input.substr(pos + 2, 5) == "Adobe")
			{
				// APP14 "Adobe": its transform byte is how a decoder knows
				// four components are (inverted) CMYK or YCCK, so dropping it
				// garbles the colours. Rebuilt from that byte alone (version
				// 100, no flags), so nothing else the segment held is carried.
				out += std::string{"\xFF\xEE\x00\x0E"
				                   "Adobe\x00\x64\x00\x00\x00\x00",
				                   15};
				out.push_back(input[pos + 2 + 11]);
			}
			// Everything else — every APPn, every COM — is dropped without
			// being copied anywhere. That is the whole point.

			pos += length;
		}

		if(!saw_scan)
		{
			return {{}, "That file has no image data in it and was not uploaded."};
		}
		if(!saw_eoi)
		{
			// A file that ran out before EOI. Refuse rather than close it
			// ourselves: an image we had to repair is an image we do not
			// understand.
			return {{}, "That JPEG is incomplete and was not uploaded."};
		}
		return {out, {}};
	}

	namespace
	{
		std::uint32_t crc32_png(const char* data, std::size_t size)
		{
			// Wt serves sessions from a thread pool, so two coaches uploading
			// at the same time is the ordinary case, not an edge case. A
			// `static bool built` guarding a `static uint32_t table[256]` is a
			// non-atomic check-then-set: one thread can observe `built == true`
			// against a table another thread has only partially written,
			// compute a wrong CRC from it, and refuse a perfectly good
			// photograph as "damaged" — quietly, with no crash to point at it.
			// A function-local `static const` initialised by an
			// immediately-invoked lambda is a magic static: the standard
			// guarantees its initialisation is thread-safe and happens
			// exactly once, which removes the flag entirely rather than
			// trying to guard it.
			static const std::array<std::uint32_t, 256> table = [] {
				std::array<std::uint32_t, 256> built{};
				for(std::uint32_t n = 0; n < 256; ++n)
				{
					std::uint32_t c = n;
					for(int k = 0; k < 8; ++k)
					{
						c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
					}
					built[n] = c;
				}
				return built;
			}();

			std::uint32_t crc = 0xFFFFFFFFu;
			for(std::size_t i = 0; i < size; ++i)
			{
				crc = table[(crc ^ static_cast<unsigned char>(data[i])) & 0xFF] ^ (crc >> 8);
			}
			return crc ^ 0xFFFFFFFFu;
		}

		// Kept because dropping it changes the picture. Everything else is
		// metadata by elimination, which is the safe direction to be wrong in:
		// a chunk type invented tomorrow is dropped by default.
		bool is_image_critical_png_chunk(std::string_view type)
		{
			return type == "IHDR" || type == "PLTE" || type == "IDAT" || type == "IEND" || type == "tRNS";
		}

		// Colour chunks: numbers that change how the picture looks, each of a
		// fixed size with no room for text, kept only at that size. iCCP is
		// not one of them: an ICC profile carries free-text names (a device's
		// among them), so it goes with the rest; docs/known-issues.md.
		bool is_kept_png_colour_chunk(std::string_view type, std::uint32_t length)
		{
			return (type == "sRGB" && length == 1) || (type == "gAMA" && length == 4) ||
			       (type == "cHRM" && length == 32) || (type == "cICP" && length == 4);
		}
	} // namespace

	strip_result strip_png(std::string_view input)
	{
		if(sniff(input) != image_kind::png)
		{
			return {{}, "That file is not a PNG."};
		}

		std::string out{"\x89PNG\r\n\x1a\n", 8};
		std::size_t pos      = 8;
		bool        saw_ihdr = false;
		bool        saw_idat = false;
		bool        saw_iend = false;

		while(pos < input.size())
		{
			// length:4 | type:4 | data:length | crc:4
			if(pos + 8 > input.size())
			{
				return {{}, "That PNG ends in the middle of a chunk and was not uploaded."};
			}

			const auto at = [input](std::size_t index) -> std::uint32_t {
				return static_cast<unsigned char>(input[index]);
			};
			const std::uint32_t length = (at(pos) << 24) | (at(pos + 1) << 16) | (at(pos + 2) << 8) | at(pos + 3);

			// A chunk needs length(4) + type(4) + data(length) + crc(4) bytes
			// from pos — 12 + length, not 8 + length. Checked as two steps,
			// both before anything is added: `pos + 8 <= input.size()` is
			// already known from the guard above, but input.size() - pos could
			// still be under 12 (a file truncated inside what would be the
			// trailing CRC), and subtracting 12 from that directly would wrap
			// around and produce a small, passing sum, just as a near-maximal
			// length would against an unguarded addition.
			if(input.size() - pos < 12 || length > input.size() - pos - 12)
			{
				return {{}, "That PNG's internal lengths do not add up and was not uploaded."};
			}

			// Cast before adding: length is uint32_t, and 4 + length or
			// 8 + length + 4 done in uint32_t arithmetic wraps at
			// length >= 0xFFFFFFF8, at a different threshold for body_size
			// than for the copy below, so the CRC'd range and the copied
			// range would silently disagree. Unreachable against the 8 MiB
			// upload cap, but casting removes the class of bug for nothing.
			const std::size_t      body_start = pos + 4; // type, then data
			const std::size_t      body_size  = 4 + static_cast<std::size_t>(length);
			const std::string_view type       = input.substr(body_start, 4);
			const std::size_t      crc_at     = body_start + body_size;

			const std::uint32_t declared =
			  (at(crc_at) << 24) | (at(crc_at + 1) << 16) | (at(crc_at + 2) << 8) | at(crc_at + 3);
			// Verified, not recomputed: chunks are copied whole, including
			// their CRC, so the bytes stay valid. Verifying is what makes
			// "a malformed image is refused" real — a chunk copied with a
			// stale CRC produces a file every decoder rejects, discovered by a
			// visitor rather than at upload.
			if(crc32_png(input.data() + body_start, body_size) != declared)
			{
				return {{},
				        "That PNG is damaged — one of its internal checksums does not match — and was not "
				        "uploaded."};
			}

			if(type == "IHDR")
			{
				saw_ihdr = true;
			}
			else if(type == "IDAT")
			{
				saw_idat = true;
			}

			if(is_image_critical_png_chunk(type) || is_kept_png_colour_chunk(type, length))
			{
				out += input.substr(pos, 8 + static_cast<std::size_t>(length) + 4);
			}

			pos = crc_at + 4;

			if(type == "IEND")
			{
				saw_iend = true;
				// Anything after IEND is trailing junk — a favourite place to
				// hide a payload — and is discarded with everything else.
				break;
			}
		}

		if(!saw_ihdr)
		{
			return {{}, "That PNG has no header chunk and was not uploaded."};
		}
		if(!saw_idat)
		{
			return {{}, "That file has no image data in it and was not uploaded."};
		}
		if(!saw_iend)
		{
			return {{}, "That PNG is incomplete and was not uploaded."};
		}
		return {out, {}};
	}

	namespace
	{
		std::uint32_t le32_at(std::string_view bytes, std::size_t index)
		{
			const auto at = [bytes](std::size_t i) -> std::uint32_t { return static_cast<unsigned char>(bytes[i]); };
			return at(index) | (at(index + 1) << 8) | (at(index + 2) << 16) | (at(index + 3) << 24);
		}

		void append_le32(std::string& out, std::size_t value)
		{
			for(int shift = 0; shift < 32; shift += 8)
			{
				out.push_back(static_cast<char>((value >> shift) & 0xFF));
			}
		}

		// fourcc | size | payload | a zero pad byte when the size is odd.
		void append_chunk(std::string& out, std::string_view fourcc, std::string_view payload)
		{
			out += fourcc;
			append_le32(out, payload.size());
			out += payload;
			if(payload.size() % 2 != 0)
			{
				out.push_back('\0');
			}
		}

		struct riff_chunk
		{
			std::string_view fourcc;
			std::string_view payload;
		};

		// Splits a run of RIFF chunks, or names the rule it broke. Used for the
		// top level and again inside each ANMF, so a frame's own chunks are held
		// to exactly the same arithmetic as the file's.
		std::string split_chunks(std::string_view body, std::vector<riff_chunk>& out)
		{
			std::size_t pos = 0;
			while(pos < body.size())
			{
				if(body.size() - pos < 8)
				{
					return "That WebP ends in the middle of a chunk and was not uploaded.";
				}
				const std::uint32_t size = le32_at(body, pos + 4);
				// Compared against what remains, never added to pos first: a
				// size near 0xFFFFFFFF would wrap an addition into a small,
				// passing sum.
				const std::size_t remaining = body.size() - pos - 8;
				if(size > remaining)
				{
					return "That WebP's internal lengths do not add up and was not uploaded.";
				}
				// Odd sizes are followed by one pad byte, and the pad is part of
				// the chunk: a last chunk without it is a file cut short.
				if(size % 2 != 0 && size == remaining)
				{
					return "That WebP is missing a padding byte its format requires and was not uploaded.";
				}
				out.push_back({body.substr(pos, 4), body.substr(pos + 8, size)});
				pos += 8 + static_cast<std::size_t>(size) + (size % 2);
			}
			return {};
		}

		bool is_picture_chunk(std::string_view fourcc)
		{
			return fourcc == "VP8 " || fourcc == "VP8L";
		}

		// The extended-format chunks, meaningless without a VP8X to declare
		// them.
		bool needs_vp8x(std::string_view fourcc)
		{
			return fourcc == "ALPH" || fourcc == "ANIM" || fourcc == "ANMF";
		}

		// Kept at the top level because dropping any of them changes the
		// picture. Everything else — ICCP, EXIF, XMP, and every chunk type
		// invented tomorrow — is dropped by default, the safe direction to be
		// wrong in.
		bool is_image_critical_webp_chunk(std::string_view fourcc)
		{
			return fourcc == "VP8X" || is_picture_chunk(fourcc) || needs_vp8x(fourcc);
		}

		// The 16-byte frame header, then the frame's own ALPH and picture
		// chunks, with anything else nested there dropped like a top-level
		// unknown. Empty `rebuilt` and a sentence when the frame is malformed.
		std::string rebuild_frame(std::string_view payload, std::string& rebuilt)
		{
			constexpr std::size_t frame_header = 16;
			if(payload.size() < frame_header)
			{
				return "That WebP has an animation frame too short to hold its own header and was not uploaded.";
			}
			std::vector<riff_chunk> inner;
			if(auto error = split_chunks(payload.substr(frame_header), inner); !error.empty())
			{
				return error;
			}
			rebuilt.assign(payload.substr(0, frame_header));
			bool saw_picture = false;
			for(const auto& chunk: inner)
			{
				if(is_picture_chunk(chunk.fourcc) || chunk.fourcc == "ALPH")
				{
					saw_picture = saw_picture || is_picture_chunk(chunk.fourcc);
					append_chunk(rebuilt, chunk.fourcc, chunk.payload);
				}
			}
			if(!saw_picture)
			{
				return "That WebP has an animation frame with no picture in it and was not uploaded.";
			}
			return {};
		}
	} // namespace

	strip_result strip_webp(std::string_view input)
	{
		if(sniff(input) != image_kind::webp)
		{
			return {{}, "That file is not a WebP."};
		}

		// The RIFF size counts everything after its own eight bytes. Equal, not
		// "at least": a shorter claim leaves trailing bytes nothing accounts
		// for, a longer one is a file cut short.
		if(le32_at(input, 4) != input.size() - 8)
		{
			return {{}, "That WebP's declared size does not match the file and was not uploaded."};
		}

		std::vector<riff_chunk> chunks;
		if(auto error = split_chunks(input.substr(12), chunks); !error.empty())
		{
			return {{}, std::move(error)};
		}

		const bool  extended = !chunks.empty() && chunks.front().fourcc == "VP8X";
		std::string body;
		bool        saw_picture = false;
		for(std::size_t i = 0; i < chunks.size(); ++i)
		{
			const auto& [fourcc, payload] = chunks[i];
			if(fourcc == "VP8X" && i != 0)
			{
				return {{},
				        "That WebP's VP8X header is not its first chunk, as the format requires, and was not "
				        "uploaded."};
			}
			if(needs_vp8x(fourcc) && !extended)
			{
				return {{},
				        "That WebP has animation or transparency chunks without the VP8X header that declares "
				        "them, and was not uploaded."};
			}
			if(!is_image_critical_webp_chunk(fourcc))
			{
				continue; // ICCP, EXIF, XMP, unknown: never copied anywhere.
			}

			if(fourcc == "VP8X")
			{
				if(payload.size() < 10)
				{
					return {{}, "That WebP's VP8X header is too short and was not uploaded."};
				}
				// ICC (bit 5), EXIF (bit 3) and XMP (bit 2) describe chunks that
				// are not in the output, whether or not they were in the input.
				constexpr unsigned char dropped_flags = 0x20 | 0x08 | 0x04;
				std::string             rewritten{payload};
				rewritten[0] = static_cast<char>(static_cast<unsigned char>(rewritten[0]) & ~dropped_flags);
				append_chunk(body, fourcc, rewritten);
			}
			else if(fourcc == "ANMF")
			{
				std::string frame;
				if(auto error = rebuild_frame(payload, frame); !error.empty())
				{
					return {{}, std::move(error)};
				}
				saw_picture = true;
				append_chunk(body, fourcc, frame);
			}
			else
			{
				saw_picture = saw_picture || is_picture_chunk(fourcc);
				append_chunk(body, fourcc, payload);
			}
		}

		if(!saw_picture)
		{
			return {{}, "That file has no image data in it and was not uploaded."};
		}

		std::string out{"RIFF"};
		append_le32(out, body.size() + 4);
		out += "WEBP";
		out += body;
		return {out, {}};
	}

	strip_result strip_metadata(std::string_view input)
	{
		const auto kind = sniff(input);
		if(!kind.has_value())
		{
			return {{},
			        "That file is not a JPEG, PNG, WebP or SVG. The name it was given does not decide this — "
			        "the contents do."};
		}
		switch(*kind)
		{
		case image_kind::png:
			return strip_png(input);
		case image_kind::webp:
			return strip_webp(input);
		case image_kind::svg:
			return clean_svg(input);
		case image_kind::jpeg:
			break;
		}
		return strip_jpeg(input);
	}

} // namespace media
