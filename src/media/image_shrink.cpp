#include "media/image_shrink.hpp"

#include <vips/vips.h>

#include <cstddef>
#include <mutex>
#include <utility>

#include "media/small_copy.hpp"
#include "media/upload_guard.hpp"

namespace
{
	// Owns one GObject reference.
	struct vips_ref
	{
		void* object{nullptr};
		vips_ref() = default;
		explicit vips_ref(void* o): object(o) {}
		vips_ref(const vips_ref&)            = delete;
		vips_ref& operator=(const vips_ref&) = delete;
		~vips_ref()
		{
			if(object != nullptr)
			{
				g_object_unref(object);
			}
		}
	};

	struct vips_buffer
	{
		void*       data{nullptr};
		std::size_t size{0};
		vips_buffer() = default;
		vips_buffer(const vips_buffer&)            = delete;
		vips_buffer& operator=(const vips_buffer&) = delete;
		~vips_buffer()
		{
			if(data != nullptr)
			{
				g_free(data);
			}
		}
	};

	media::shrink_result refused(std::string message)
	{
		media::shrink_result result;
		result.error = std::move(message);
		return result;
	}

	const char* const unreadable =
	  "That image could not be read, so it was not resized. It may be damaged or in an unusual format.";
} // namespace

namespace media
{
	void init_vips()
	{
		static std::once_flag once;
		std::call_once(once, [] { VIPS_INIT("northtown"); });
	}

	namespace
	{
		// shrink_image's whole pipeline, to `long_side`: the header-only
		// pixel bound, then thumbnail (orientation, sRGB, scaled down only)
		// and the format's own save with no metadata.
		shrink_result resize_raster(std::string_view bytes, int long_side)
		{
		try
		{
			init_vips();

			const auto kind = sniff(bytes);
			if(!kind.has_value() || *kind == image_kind::svg)
			{
				return refused("Only a JPEG, PNG or WebP photograph can be resized.");
			}

			// Header only: the loader reads the dimensions and decodes nothing
			// until a pixel is asked for.
			int width  = 0;
			int height = 0;
			{
				vips_ref header{vips_image_new_from_buffer(bytes.data(), bytes.size(), "", "access",
				                                           VIPS_ACCESS_SEQUENTIAL, nullptr)};
				if(header.object == nullptr)
				{
					vips_error_clear();
					return refused(unreadable);
				}
				width  = vips_image_get_width(static_cast<VipsImage*>(header.object));
				height = vips_image_get_height(static_cast<VipsImage*>(header.object));
			}
			if(width <= 0 || height <= 0 || static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) > max_pixels)
			{
				return refused("That image is larger than 100 megapixels, which is more than the site can resize. "
				               "Nothing was uploaded.");
			}

			// thumbnail applies the orientation tag, converts to sRGB when the file
			// carries a profile, and scales down only (VIPS_SIZE_DOWN), all while
			// streaming the decode.
			VipsImage* resized = nullptr;
			if(vips_thumbnail_buffer(const_cast<char*>(bytes.data()), bytes.size(), &resized, long_side,
			                         "height", long_side, "size", VIPS_SIZE_DOWN, "export_profile", "srgb",
			                         nullptr) != 0
			   || resized == nullptr)
			{
				vips_error_clear();
				return refused(unreadable);
			}
			vips_ref image{resized};

			vips_buffer out;
			int         saved = -1;
			switch(*kind)
			{
				case image_kind::jpeg:
					saved = vips_jpegsave_buffer(resized, &out.data, &out.size, "Q", 85, "strip", TRUE, nullptr);
					break;
				case image_kind::png:
					saved = vips_pngsave_buffer(resized, &out.data, &out.size, "strip", TRUE, nullptr);
					break;
				case image_kind::webp:
					saved = vips_webpsave_buffer(resized, &out.data, &out.size, "Q", 85, "strip", TRUE, nullptr);
					break;
				case image_kind::svg:
					break;
			}
			if(saved != 0 || out.data == nullptr)
			{
				vips_error_clear();
				return refused(unreadable);
			}

			shrink_result result;
			result.bytes.assign(static_cast<const char*>(out.data), out.size);
			result.width  = vips_image_get_width(resized);
			result.height = vips_image_get_height(resized);
			return result;
		}
		catch(...)
		{
			return refused(unreadable);
		}
		}
	} // namespace

	shrink_result shrink_image(std::string_view bytes)
	{
		return resize_raster(bytes, shrink_long_side);
	}

	shrink_result make_small_copy(std::string_view bytes)
	{
		return resize_raster(bytes, small_copy_long_side);
	}

	std::optional<image_dimensions> image_size(std::string_view bytes)
	{
		try
		{
			init_vips();
			const auto kind = sniff(bytes);
			if(!kind.has_value() || *kind == image_kind::svg)
			{
				return std::nullopt;
			}
			vips_ref header{vips_image_new_from_buffer(bytes.data(), bytes.size(), "", "access",
			                                           VIPS_ACCESS_SEQUENTIAL, nullptr)};
			if(header.object == nullptr)
			{
				vips_error_clear();
				return std::nullopt;
			}
			auto* const image = static_cast<VipsImage*>(header.object);
			image_dimensions out{vips_image_get_width(image), vips_image_get_height(image)};
			if(out.width <= 0 || out.height <= 0)
			{
				return std::nullopt;
			}
			// vips_image_get_int on the orientation field, which every
			// libvips has (vips_image_get_orientation_swap is newer than
			// some): 5 to 8 are drawn turned a quarter.
			int orientation = 1;
			if(vips_image_get_typeof(image, VIPS_META_ORIENTATION) != 0 &&
			   vips_image_get_int(image, VIPS_META_ORIENTATION, &orientation) == 0 && orientation >= 5 &&
			   orientation <= 8)
			{
				std::swap(out.width, out.height);
			}
			return out;
		}
		catch(...)
		{
			return std::nullopt;
		}
	}

	prepared_upload prepare_upload(std::string_view bytes)
	{
		prepared_upload out;
		if(bytes.size() > max_received_bytes)
		{
			out.error = "That file is larger than 40 MB. Nothing was uploaded.";
			return out;
		}
		const auto kind = sniff(bytes);
		if(!kind.has_value())
		{
			out.error = "That file is not a JPEG, PNG, WebP or SVG. The name it was given does not decide this — the "
			            "contents do.";
			return out;
		}
		out.kind = *kind;
		// strip_metadata is the gate for every kind: for a raster it is the
		// structure check (a truncated JPEG, a PNG whose checksum does not
		// match), which libvips would otherwise decode leniently and store
		// padded grey. Only an SVG keeps its output, the cleaner's rebuild.
		auto gated = strip_metadata(bytes);
		if(!gated.error.empty())
		{
			out.error = gated.error;
			return out;
		}
		if(*kind == image_kind::svg)
		{
			out.notes = std::move(gated.notes);
			out.bytes = std::move(gated.bytes);
			return out;
		}
		// What is stored is shrink's re-encode of the ORIGINAL bytes: the
		// stripped ones lost the orientation and profile it needs.
		gated = {};
		auto shrunk = shrink_image(bytes);
		if(!shrunk.error.empty())
		{
			out.error = shrunk.error;
			return out;
		}
		if(shrunk.bytes.size() > max_upload_bytes)
		{
			out.error = "This photo is still over 8 MB after resizing. Nothing was uploaded.";
			return out;
		}
		out.bytes  = std::move(shrunk.bytes);
		out.width  = shrunk.width;
		out.height = shrunk.height;
		return out;
	}
} // namespace media
