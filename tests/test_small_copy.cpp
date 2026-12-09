#include <catch2/catch_test_macros.hpp>

#include "media/small_copy.hpp"

TEST_CASE("a raster under img/ has its copy beside it, named .800", "[small_copy]")
{
	CHECK(media::small_copy_path("img/robot-tim.jpg") == "img/robot-tim.800.jpg");
	CHECK(media::small_copy_path("img/2026-12-01-1.PNG") == "img/2026-12-01-1.800.PNG");
	CHECK(media::small_copy_path("img/year/photo.webp") == "img/year/photo.800.webp");
	CHECK(media::small_copy_path("img/a.jpeg") == "img/a.800.jpeg");
	// No copy for an SVG, a pending/ file, a copy, or a name with no stem.
	CHECK_FALSE(media::small_copy_path("img/logo.svg").has_value());
	CHECK_FALSE(media::small_copy_path("pending/robot-tim.jpg").has_value());
	CHECK_FALSE(media::small_copy_path("img/robot-tim.800.jpg").has_value());
	CHECK_FALSE(media::small_copy_path("img/.jpg").has_value());
	CHECK_FALSE(media::small_copy_path("img/noextension").has_value());
	CHECK_FALSE(media::small_copy_path("img/dir.jpg/file").has_value());
}

TEST_CASE("a copy's path names its original, and nothing else does", "[small_copy]")
{
	CHECK(media::original_of_small_copy("img/robot-tim.800.jpg") == "img/robot-tim.jpg");
	CHECK(media::original_of_small_copy("img/year/photo.800.webp") == "img/year/photo.webp");
	CHECK_FALSE(media::original_of_small_copy("img/robot-tim.jpg").has_value());
	CHECK_FALSE(media::original_of_small_copy("img/logo.800.svg").has_value());
	CHECK_FALSE(media::original_of_small_copy("pending/robot-tim.800.jpg").has_value());
	// A copy of a copy is not a name anything makes.
	CHECK_FALSE(media::original_of_small_copy("img/a.800.800.jpg").has_value());
}

TEST_CASE("only an image larger than 800 on its long side gets a copy, 800 on that side", "[small_copy]")
{
	CHECK_FALSE(media::wants_small_copy(800, 600));
	CHECK_FALSE(media::wants_small_copy(0, 0));
	CHECK(media::wants_small_copy(801, 10));
	CHECK(media::wants_small_copy(10, 2400));

	const auto wide = media::small_copy_size(2400, 600);
	CHECK(wide.width == 800);
	CHECK(wide.height == 200);
	const auto tall = media::small_copy_size(1080, 2400);
	CHECK(tall.width == 360);
	CHECK(tall.height == 800);
	const auto small = media::small_copy_size(640, 480);
	CHECK(small.width == 640);
	CHECK(small.height == 480);
}
