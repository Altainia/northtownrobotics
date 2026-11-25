#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// RIFF/WEBP byte strings built from named chunks, so a case can say what it
// is building rather than carry an opaque blob. The payloads are synthetic:
// strip_webp walks chunks and never decodes VP8, so nothing here needs to be
// a picture. Defined in an anonymous namespace, not `inline`, for the reason
// png_fixtures.hpp gives: each test file is its own executable.
namespace
{
	std::string le32(std::uint32_t value)
	{
		std::string out(4, '\0');
		out[0] = static_cast<char>(value & 0xFF);
		out[1] = static_cast<char>((value >> 8) & 0xFF);
		out[2] = static_cast<char>((value >> 16) & 0xFF);
		out[3] = static_cast<char>((value >> 24) & 0xFF);
		return out;
	}

	std::uint32_t read_le32(const std::string& bytes, std::size_t at)
	{
		return static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at])) |
		       (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 1])) << 8) |
		       (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 2])) << 16) |
		       (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 3])) << 24);
	}

	// fourcc | size (LE) | payload | one zero pad byte when size is odd.
	std::string webp_chunk(const std::string& fourcc, const std::string& payload)
	{
		auto out = fourcc + le32(static_cast<std::uint32_t>(payload.size())) + payload;
		if(payload.size() % 2 != 0)
		{
			out.push_back('\0');
		}
		return out;
	}

	// The RIFF header around an already-framed body, with a correct size.
	std::string riff_webp(const std::string& body)
	{
		return "RIFF" + le32(static_cast<std::uint32_t>(body.size() + 4)) + "WEBP" + body;
	}

	std::string webp_file(const std::vector<std::pair<std::string, std::string>>& chunks)
	{
		std::string body;
		for(const auto& [fourcc, payload]: chunks)
		{
			body += webp_chunk(fourcc, payload);
		}
		return riff_webp(body);
	}

	// A VP8X payload: flags, three reserved bytes, then a 1x1 canvas.
	std::string vp8x_payload(unsigned char flags)
	{
		return std::string(1, static_cast<char>(flags)) + std::string(3, '\0') + std::string(6, '\0');
	}

	// An ANMF payload: a 16-byte frame header, then the frame's own chunks.
	std::string anmf_payload(const std::vector<std::pair<std::string, std::string>>& chunks)
	{
		std::string out(16, '\0');
		for(const auto& [fourcc, payload]: chunks)
		{
			out += webp_chunk(fourcc, payload);
		}
		return out;
	}

	// The top-level fourccs of a well-formed WebP, in order. Trusts its input:
	// it reads only what strip_webp has already produced.
	std::vector<std::string> webp_fourccs(const std::string& bytes)
	{
		std::vector<std::string> out;
		std::size_t              pos = 12;
		while(pos + 8 <= bytes.size())
		{
			out.push_back(bytes.substr(pos, 4));
			const auto size = read_le32(bytes, pos + 4);
			pos += 8 + size + (size % 2);
		}
		return out;
	}
} // namespace
