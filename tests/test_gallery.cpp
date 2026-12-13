#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <sstream>
#include <string>
#include <vector>

#include "media/image_source.hpp"
#include "media/media_db.hpp"
#include "widgets/gallery.hpp"

// The gallery a page's gallery section and a robot's page draw
// (widgets/gallery.hpp): its display, its count, each photo's frame, the
// strip's named region, Previous and Next, and the srcset.
namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	std::size_t count_of(const std::string& html, const std::string& needle)
	{
		std::size_t n = 0;
		for(auto at = html.find(needle); at != std::string::npos; at = html.find(needle, at + needle.size()))
		{
			++n;
		}
		return n;
	}

	// One album, "mixed", of the shapes a team's photos come in, every one
	// described, and an album of `n` squares, "n<n>".
	struct gallery_fixture
	{
		media_db media{":memory:"};

		gallery_fixture()
		{
			struct shape
			{
				const char* key;
				int         width;
				int         height;
				bool        copy;
			};
			int ordinal = 0;
			for(const auto& [key, width, height, copy]:
			    {shape{"phone", 1080, 2400, true}, shape{"panorama", 2400, 600, true},
			     shape{"landscape", 1600, 1200, true}, shape{"portrait", 1200, 1600, true},
			     shape{"small", 640, 480, false}})
			{
				media.upsert_asset({.key        = key,
				                    .path       = std::string{"img/"} + key + ".jpg",
				                    .width      = width,
				                    .height     = height,
				                    .small_copy = copy});
				media.upsert_media_item({.year      = 2024,
				                         .album     = "mixed",
				                         .caption   = std::string{"The "} + key,
				                         .asset_key = key,
				                         .ordinal   = ++ordinal,
				                         .words     = {.alt_text = std::string{"A "} + key + " photo"}});
			}
			for(const int n: {3, 4, 6, 7})
			{
				for(int i = 1; i <= n; ++i)
				{
					const auto key = "square-" + std::to_string(i);
					media.upsert_asset({.key = key, .path = "img/" + key + ".png", .width = 1000, .height = 1000});
					media.upsert_media_item({.year      = 2024,
					                         .album     = "n" + std::to_string(n),
					                         .asset_key = key,
					                         .ordinal   = i,
					                         .words     = {.alt_text = "Square " + std::to_string(i)}});
				}
			}
		}

		std::string draw(const std::string& album, content::gallery_display display)
		{
			live_images          images{media};
			Wt::WContainerWidget parent;
			ui::add_gallery(&parent, ui::gallery_photos(images, album, display), display, "gallery-9",
			                "gallery-9-heading", "2024");
			return render(parent);
		}
	};
} // namespace

TEST_CASE("a grid marks its display and count, and frames each photo by its shape", "[gallery]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	gallery_fixture            fx;

	const auto html = fx.draw("mixed", content::gallery_display::grid);
	CHECK(html.find("data-display=\"grid\"") != std::string::npos);
	CHECK(html.find("data-count=\"5\"") != std::string::npos);
	CHECK(count_of(html, "<figure") == 5);
	// Wider than 2:1 and taller than 1:2 are shown whole; the rest fill.
	CHECK(count_of(html, "gallery-photo is-contain") == 2);
	CHECK(count_of(html, "gallery-photo is-cover") == 3);
	const auto panorama = html.find("A panorama photo");
	const auto contain  = html.rfind("gallery-photo", panorama);
	CHECK(html.substr(contain, 30).find("is-contain") != std::string::npos);
	// A grid never scrolls: no region, no tab stop, no Previous or Next.
	CHECK(html.find("role=\"region\"") == std::string::npos);
	CHECK(html.find("data-gallery-step") == std::string::npos);
	CHECK(html.find("The landscape") != std::string::npos);
}

TEST_CASE("the 2:1 and 1:2 bounds themselves still fill the frame", "[gallery]")
{
	CHECK_FALSE(ui::shown_whole_in_grid(2000, 1000));
	CHECK_FALSE(ui::shown_whole_in_grid(1000, 2000));
	CHECK(ui::shown_whole_in_grid(2001, 1000));
	CHECK(ui::shown_whole_in_grid(999, 2000));
	CHECK_FALSE(ui::shown_whole_in_grid(0, 0));
}

TEST_CASE("a strip is a named, focusable region, each photo at its own shape", "[gallery]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	gallery_fixture  fx;

	const auto html = fx.draw("mixed", content::gallery_display::strip);
	CHECK(html.find("data-display=\"strip\"") != std::string::npos);
	CHECK(html.find("role=\"region\"") != std::string::npos);
	CHECK(html.find("aria-labelledby=\"gallery-9-heading\"") != std::string::npos);
	CHECK(html.find("tabindex=\"0\"") != std::string::npos);
	CHECK(html.find("id=\"gallery-9-track\"") != std::string::npos);
	// Each item carries its photo's shape, so the strip sizes it whole.
	CHECK(html.find("--ratio: 4;") != std::string::npos);    // the panorama, 2400 by 600
	CHECK(html.find("--ratio: 0.45;") != std::string::npos); // the phone, 1080 by 2400
	// Without scripts, no Previous or Next: the strip scrolls on its own.
	CHECK(html.find("data-gallery-step") == std::string::npos);
}

TEST_CASE("Previous and Next exist only with scripts, and name the gallery they move through", "[gallery]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	REQUIRE(app.environment().ajax());
	gallery_fixture fx;

	const auto html = fx.draw("mixed", content::gallery_display::strip);
	CHECK(html.find("data-gallery-step=\"-1\"") != std::string::npos);
	CHECK(html.find("data-gallery-step=\"1\"") != std::string::npos);
	CHECK(html.find("aria-controls=\"gallery-9-track\"") != std::string::npos);
	// The strip starts at its first photo: Previous has nowhere to go yet.
	CHECK(count_of(html, "aria-disabled=\"true\"") == 1);
	// Icon-only arrows: the name is read whole, the tooltip is the short form.
	CHECK(count_of(html, "icon-button") == 2);
	CHECK(html.find("class=\"visually-hidden\">Previous photo in 2024<") != std::string::npos);
	CHECK(html.find("class=\"visually-hidden\">Next photo in 2024<") != std::string::npos);
	CHECK(html.find("class=\"icon-tooltip\" aria-hidden=\"true\">Previous photo<") != std::string::npos);
	CHECK(html.find("class=\"icon-tooltip\" aria-hidden=\"true\">Next photo<") != std::string::npos);
	// Nothing moves by itself.
	CHECK(html.find("autoplay") == std::string::npos);
}

TEST_CASE("Automatic marks how many photos there are for the stylesheet to choose by", "[gallery]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	gallery_fixture            fx;

	const auto three = fx.draw("n3", content::gallery_display::automatic);
	CHECK(three.find("data-display=\"automatic\"") != std::string::npos);
	CHECK(three.find("data-count=\"3\"") != std::string::npos);
	CHECK(three.find("gallery-some") == std::string::npos);
	CHECK(three.find("gallery-many") == std::string::npos);
	// Never a strip at any width: no region.
	CHECK(three.find("role=\"region\"") == std::string::npos);

	const auto four = fx.draw("n4", content::gallery_display::automatic);
	CHECK(four.find("gallery-some") != std::string::npos);
	CHECK(four.find("gallery-many") == std::string::npos);
	CHECK(four.find("role=\"region\"") != std::string::npos);

	const auto six = fx.draw("n6", content::gallery_display::automatic);
	CHECK(six.find("gallery-some") != std::string::npos);
	CHECK(six.find("gallery-many") == std::string::npos);

	const auto seven = fx.draw("n7", content::gallery_display::automatic);
	CHECK(seven.find("gallery-many") != std::string::npos);
}

TEST_CASE("each <img> with a recorded smaller copy offers it and the original in a srcset", "[gallery]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	gallery_fixture            fx;

	const auto html = fx.draw("mixed", content::gallery_display::grid);
	CHECK(html.find("srcset=\"/asset/img/phone.800.jpg 360w, /asset/img/phone.jpg 1080w\"") != std::string::npos);
	CHECK(html.find("srcset=\"/asset/img/panorama.800.jpg 800w, /asset/img/panorama.jpg 2400w\"") !=
	      std::string::npos);
	CHECK(count_of(html, "srcset=") == 4);
	CHECK(count_of(html, "sizes=") == 4);
	// A photo no larger than the copy has none to offer.
	const auto small = html.find("/asset/img/small.jpg");
	REQUIRE(small != std::string::npos);
	CHECK(html.find("small.800") == std::string::npos);
}

TEST_CASE("a panorama in a strip is sized at most two and a half heights wide", "[gallery]")
{
	// The stylesheet caps a strip's photo at $strip-widest heights, so its
	// sizes do too: the 4:1 panorama at 50rem on a wide screen, not the
	// strip's whole 67rem; a phone's strip is narrower than the cap.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	gallery_fixture            fx;

	const auto html     = fx.draw("mixed", content::gallery_display::strip);
	const auto panorama = html.find("panorama.800.jpg");
	REQUIRE(panorama != std::string::npos);
	const auto tag_end = html.find('>', panorama);
	const auto img     = html.rfind("<img", panorama);
	CHECK(html.substr(img, tag_end - img).find("sizes=\"(min-width: 48rem) 50rem, 24rem\"") != std::string::npos);
}

TEST_CASE("a gallery of no photos draws nothing", "[gallery]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	gallery_fixture            fx;

	CHECK(fx.draw("no-such-album", content::gallery_display::strip).find("gallery") == std::string::npos);
}
