#pragma once

#include <cstdint>
#include <string>

// The CRC-32 and chunk-framing helpers a test builds PNG fixtures out of.
//
// Extracted out of test_upload_guard.cpp, which grew these considerably while
// covering strip_png's malformed and adversarial cases, so that
// test_media_editor.cpp — which only needs a couple of valid chunks to drive
// accept_upload — includes the one copy rather than hand-duplicating it. Each
// test file is its own executable, so there is no ODR concern in defining
// these directly (not `inline`) inside an anonymous namespace: every
// including translation unit gets its own private copy, exactly as
// admin_test_fixture.hpp's helpers do.
namespace
{
	// The CRC-32 PNG uses, so a test can build chunks a strict parser
	// accepts.
	std::uint32_t png_crc(const std::string& type_and_data)
	{
		static std::uint32_t table[256];
		static bool          built = false;
		if(!built)
		{
			for(std::uint32_t n = 0; n < 256; ++n)
			{
				std::uint32_t c = n;
				for(int k = 0; k < 8; ++k)
				{
					c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
				}
				table[n] = c;
			}
			built = true;
		}

		std::uint32_t crc = 0xFFFFFFFFu;
		for(const unsigned char byte: type_and_data)
		{
			crc = table[(crc ^ byte) & 0xFF] ^ (crc >> 8);
		}
		return crc ^ 0xFFFFFFFFu;
	}

	std::string be32(std::uint32_t value)
	{
		std::string out(4, '\0');
		out[0] = static_cast<char>((value >> 24) & 0xFF);
		out[1] = static_cast<char>((value >> 16) & 0xFF);
		out[2] = static_cast<char>((value >> 8) & 0xFF);
		out[3] = static_cast<char>(value & 0xFF);
		return out;
	}

	std::string png_chunk(const std::string& type, const std::string& data)
	{
		const auto body = type + data;
		return be32(static_cast<std::uint32_t>(data.size())) + body + be32(png_crc(body));
	}

	struct png_builder
	{
		std::string bytes{"\x89PNG\r\n\x1a\n", 8};

		png_builder& chunk(const std::string& type, const std::string& data)
		{
			bytes += png_chunk(type, data);
			return *this;
		}
	};

	// A 1x1 RGBA PNG a real decoder reads (shade is its grey level): the IDAT
	// is a stored-block zlib stream with its Adler-32. For tests that go through
	// media::shrink_image, which decodes; `before_idat` is extra chunks (an
	// eXIf, say) placed ahead of the pixel data.
	std::string decodable_png(std::uint8_t shade = 0x80, const std::string& before_idat = {})
	{
		const std::string pixel{'\0', static_cast<char>(shade), static_cast<char>(shade), static_cast<char>(shade),
		                        '\xff'};
		std::uint32_t     a = 1;
		std::uint32_t     b = 0;
		for(const unsigned char c: pixel)
		{
			a = (a + c) % 65521;
			b = (b + a) % 65521;
		}
		std::string zlib{"\x78\x01\x01\x05\x00\xfa\xff", 7};
		zlib += pixel;
		zlib += be32((b << 16) | a);

		png_builder builder;
		builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		builder.bytes += before_idat;
		builder.chunk("IDAT", zlib);
		builder.chunk("IEND", "");
		return builder.bytes;
	}
} // namespace
