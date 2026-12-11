#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "admin/media_library.hpp"
#include "text.hpp"
#include "admin/media_worklist.hpp"
#include "temp_path.hpp"

namespace
{
	using admin::library_chip;
	using admin::library_image;
	using admin::library_sort;
	using admin::library_view;
	using admin::reference_kind;

	asset_entry asset(const std::string& key, const std::string& path)
	{
		asset_entry entry;
		entry.key  = key;
		entry.path = path;
		return entry;
	}

	admin::image_reference ref(reference_kind kind, const std::string& key, const std::string& label,
	                           const std::string& alt = {}, const std::string& credit = {})
	{
		admin::image_reference out{.kind = kind, .key = key, .label = label, .view_path = {}};
		media::place_words     words;
		words.alt_text = alt;
		words.credit   = credit;
		out.words      = words;
		return out;
	}

	// Six images: two in album 2014 (one only there), one on a page section
	// with the alt text "Kickoff crowd", one a robot's hero, one a sponsor's
	// logo and one nothing uses. Each file is written with its own time, one
	// hour apart, in the order they are listed: the first is the oldest.
	struct fixture
	{
		std::filesystem::path               root{test_support::unique_temp_path("media-library")};
		media::manifest_document            doc;
		std::vector<admin::image_reference> refs;

		fixture()
		{
			std::filesystem::create_directories(root / "img");
			const std::vector<std::pair<std::string, std::string>> files{
			  {"2014.gallery.1", "img/team-photo.jpg"},   {"2014.gallery.2", "img/pit.jpg"},
			  {"frc.about.photo", "img/about.jpg"},       {"robot.tim.hero", "img/tim.jpg"},
			  {"sponsor.acme.logo", "img/acme-logo.png"}, {"old.banner", "img/banner.png"},
			};
			const auto base = std::filesystem::file_time_type::clock::now() - std::chrono::hours{24};
			int        n    = 0;
			for(const auto& [key, path]: files)
			{
				std::ofstream{root / path} << key;
				std::filesystem::last_write_time(root / path, base + std::chrono::hours{n++});
				doc.assets.push_back(asset(key, path));
			}

			media_item_entry one;
			one.album     = "2014";
			one.asset_key = "2014.gallery.1";
			one.caption   = "Team at the regional";
			doc.media_items.push_back(one);
			media_item_entry two;
			two.album     = "2014";
			two.asset_key = "2014.gallery.2";
			doc.media_items.push_back(two);

			refs.push_back(ref(reference_kind::gallery_entry, "2014.gallery.1", "Album 2014"));
			refs.push_back(ref(reference_kind::gallery_entry, "2014.gallery.2", "Album 2014"));
			// The pit photo is also on a page.
			refs.push_back(ref(reference_kind::section, "2014.gallery.2", "Page: Home, section 3"));
			refs.push_back(ref(reference_kind::section, "frc.about.photo", "Page: FRC, section 2", "Kickoff crowd"));
			refs.push_back(ref(reference_kind::robot, "robot.tim.hero", "Robot: Tim (2016)", "", "Photo by Sam"));
			refs.push_back(ref(reference_kind::sponsor, "sponsor.acme.logo", "Sponsor: Acme"));
		}

		std::vector<library_image> images() const { return admin::library_images(doc, refs, root); }

		std::vector<std::string> keys(library_chip chip, const std::string& query = {}) const
		{
			std::vector<std::string> out;
			for(const auto& image: images())
			{
				if(admin::library_matches(image, chip, query))
				{
					out.push_back(image.asset.key);
				}
			}
			std::ranges::sort(out);
			return out;
		}
	};

	using keys = std::vector<std::string>;
} // namespace

TEST_CASE("each chip selects the images it names", "[media_library]")
{
	const fixture f;
	CHECK(f.keys(library_chip::all).size() == 6);
	CHECK(f.keys(library_chip::albums) == keys{"2014.gallery.1", "2014.gallery.2"});
	CHECK(f.keys(library_chip::pages) == keys{"2014.gallery.2", "frc.about.photo"});
	CHECK(f.keys(library_chip::items) == keys{"robot.tim.hero", "sponsor.acme.logo"});
	CHECK(f.keys(library_chip::unused) == keys{"old.banner"});
}

TEST_CASE("Not used is what the Unused worklist counts", "[media_library]")
{
	const fixture f;
	keys          unused;
	for(const auto& image: admin::find_unused_images(f.refs, f.doc))
	{
		unused.push_back(image.key);
	}
	CHECK(f.keys(library_chip::unused) == unused);
}

TEST_CASE("a search finds an image by its key, its file name and the words of its places", "[media_library]")
{
	const fixture f;
	CHECK(f.keys(library_chip::all, "kickoff") == keys{"frc.about.photo"});
	// Every word, in any order and case, each found anywhere.
	CHECK(f.keys(library_chip::all, "crowd KICK") == keys{"frc.about.photo"});
	CHECK(f.keys(library_chip::all, "kickoff tim").empty());
	// The file name, not the folder.
	CHECK(f.keys(library_chip::all, "acme-logo") == keys{"sponsor.acme.logo"});
	CHECK(f.keys(library_chip::all, "img").empty());
	// An album caption and a credit.
	CHECK(f.keys(library_chip::all, "regional") == keys{"2014.gallery.1"});
	CHECK(f.keys(library_chip::all, "sam") == keys{"robot.tim.hero"});
	// The key.
	CHECK(f.keys(library_chip::all, "BANNER") == keys{"old.banner"});
	CHECK(f.keys(library_chip::all, "zzz").empty());
	// A search and a chip together.
	CHECK(f.keys(library_chip::albums, "pit") == keys{"2014.gallery.2"});
	CHECK(f.keys(library_chip::unused, "pit").empty());
	// Blank is no search.
	CHECK(f.keys(library_chip::all, "   ").size() == 6);
}

TEST_CASE("the library sorts newest first, oldest first or by key", "[media_library]")
{
	const fixture f;
	auto          images = f.images();
	const auto    order  = [&images] {
    keys out;
    for(const auto& image: images)
    {
      out.push_back(image.asset.key);
    }
    return out;
	};

	admin::library_sort_images(images, library_sort::newest);
	CHECK(order() == keys{"old.banner", "sponsor.acme.logo", "robot.tim.hero", "frc.about.photo", "2014.gallery.2",
	                      "2014.gallery.1"});
	admin::library_sort_images(images, library_sort::oldest);
	CHECK(order() == keys{"2014.gallery.1", "2014.gallery.2", "frc.about.photo", "robot.tim.hero",
	                      "sponsor.acme.logo", "old.banner"});
	admin::library_sort_images(images, library_sort::key);
	CHECK(order() == keys{"2014.gallery.1", "2014.gallery.2", "frc.about.photo", "old.banner", "robot.tim.hero",
	                      "sponsor.acme.logo"});
}

TEST_CASE("images added at the same moment sort by key", "[media_library]")
{
	fixture    f;
	const auto when = std::filesystem::last_write_time(f.root / "img/about.jpg");
	std::filesystem::last_write_time(f.root / "img/tim.jpg", when);
	auto images = f.images();
	admin::library_sort_images(images, library_sort::newest);
	const auto at = [&images](const std::string& key) {
		return std::ranges::find(images, key, [](const library_image& i) { return i.asset.key; }) - images.begin();
	};
	CHECK(at("frc.about.photo") < at("robot.tim.hero"));
	admin::library_sort_images(images, library_sort::oldest);
	CHECK(at("frc.about.photo") < at("robot.tim.hero"));
}

TEST_CASE("an image whose file cannot be read is still listed, as the oldest", "[media_library]")
{
	fixture f;
	std::filesystem::remove(f.root / "img/banner.png");
	auto images = f.images();
	REQUIRE(images.size() == 6);
	admin::library_sort_images(images, library_sort::oldest);
	CHECK(images.front().asset.key == "old.banner");
}

TEST_CASE("library paths round-trip, one spelling each", "[media_library]")
{
	CHECK(admin::library_path({}) == "/admin/media");
	CHECK(admin::library_view_from("") == library_view{});

	for(const auto chip:
	    {library_chip::all, library_chip::albums, library_chip::pages, library_chip::items, library_chip::unused})
	{
		for(const auto sort: {library_sort::newest, library_sort::oldest, library_sort::key})
		{
			for(int pages = 1; pages <= 3; ++pages)
			{
				for(const std::string query: {"", "kickoff", "a/b c", "100% ?#"})
				{
					const library_view view{.chip = chip, .sort = sort, .pages = pages, .query = query};
					const auto         path = admin::library_path(view);
					REQUIRE(path.starts_with("/admin/media"));
					const auto back = admin::library_view_from(std::string_view{path}.substr(12));
					REQUIRE(back.has_value());
					CHECK(*back == view);
				}
			}
		}
	}

	CHECK(
	  admin::library_path({.chip = library_chip::albums, .sort = library_sort::key, .pages = 2, .query = "x y"}) ==
	  "/admin/media/in/albums/sort/key/page/2/find/x y");
	CHECK(admin::library_path({.chip = library_chip::items}) == "/admin/media/in/items");
	CHECK(admin::library_path({.chip = library_chip::unused}) == "/admin/media/in/unused");
	CHECK(admin::library_path({.chip = library_chip::pages}) == "/admin/media/in/pages");
	CHECK(admin::library_path({.sort = library_sort::oldest}) == "/admin/media/sort/oldest");

	// A query is trimmed; a blank one is none.
	CHECK(admin::library_path({.query = "  "}) == "/admin/media");

	for(const std::string_view bad:
	    {"/in/x", "/in/all", "/sort/newest", "/sort/x", "/page/1", "/page/0", "/page/x", "/page/02", "/find/",
	     "/find/  ", "/foo", "/", "/in/albums/", "/sort/key/in/albums", "/find/x/sort/key", "in/albums"})
	{
		INFO(bad);
		const auto view = admin::library_view_from(bad);
		if(bad == "/find/x/sort/key")
		{
			// The query is the rest of the path, slashes and all.
			REQUIRE(view.has_value());
			CHECK(view->query == "x/sort/key");
			continue;
		}
		CHECK_FALSE(view.has_value());
	}
}

TEST_CASE("a tile's line says where the image is used", "[media_library]")
{
	library_image image;
	CHECK(admin::library_usage_line(image) == "Not used");
	image.uses.push_back(ref(reference_kind::section, "k", "Page: FRC, section 2"));
	CHECK(admin::library_usage_line(image) == "Page: FRC, section 2");
	image.uses.push_back(ref(reference_kind::robot, "k", "Robot: Tim (2016)"));
	image.uses.push_back(ref(reference_kind::gallery_entry, "k", "Album 2014"));
	CHECK(admin::library_usage_line(image) == "Page: FRC, section 2 · 2 more");
}

TEST_CASE("an image's uses and captions are its own", "[media_library]")
{
	const fixture f;
	const auto    images = f.images();
	const auto pit = std::ranges::find(images, "2014.gallery.2", [](const library_image& i) { return i.asset.key; });
	REQUIRE(pit != images.end());
	CHECK(pit->uses.size() == 2);
	CHECK_FALSE(pit->unused);
	const auto one = std::ranges::find(images, "2014.gallery.1", [](const library_image& i) { return i.asset.key; });
	REQUIRE(one != images.end());
	CHECK(one->captions == std::vector<std::string>{"Team at the regional"});
	const auto banner = std::ranges::find(images, "old.banner", [](const library_image& i) { return i.asset.key; });
	REQUIRE(banner != images.end());
	CHECK(banner->unused);
}

TEST_CASE("the searchable text is lower-cased once, when the library is read", "[media_library]")
{
	const fixture f;
	const auto    images = f.images();
	const auto banner = std::ranges::find(images, "old.banner", [](const library_image& i) { return i.asset.key; });
	REQUIRE(banner != images.end());
	CHECK(std::ranges::contains(banner->searchable, "old.banner"));
	for(const auto& image: images)
	{
		for(const auto& text: image.searchable)
		{
			CHECK(text == text::to_lower(text));
		}
	}
	// A keystroke reads only that: an image with none matches no word.
	library_image bare;
	bare.asset.key = "Banner";
	CHECK_FALSE(admin::library_matches(bare, library_chip::all, "banner"));
	CHECK(admin::library_matches(bare, library_chip::all, ""));
}
