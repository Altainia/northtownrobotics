#include <Wt/WDateTime.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "contact/contact_db.hpp"
#include "contact/contact_in_use.hpp"
#include "content/content_db.hpp"

// contact::contact_in_use: the question the mail icon and the inbox both ask.
// Contact is in use when a page live on the site holds a contact form, or
// when any message exists at all, handled or not.

namespace
{
	page_entry make_page(const std::string& slug, bool published)
	{
		page_entry page;
		page.slug      = slug;
		page.title     = "Contact us";
		page.nav_label = "Contact";
		page.nav_order = 1;
		page.published = published;
		return page;
	}

	long long add_section(content_db& content, long long page_id, const std::string& type)
	{
		section_entry section;
		section.page_id = page_id;
		section.ordinal = 1;
		section.type    = type;
		section.heading = "Write to us";
		return content.add_section(section);
	}

	contact_submission_entry message()
	{
		contact_submission_entry entry;
		entry.name        = "A. Parent";
		entry.email       = "parent@example.invalid";
		entry.subject     = "Joining the team";
		entry.body        = "How does my student join?";
		entry.received_at = Wt::WDateTime::currentDateTime();
		entry.source_ip   = "203.0.113.10";
		return entry;
	}
} // namespace

TEST_CASE("false with no live contact form and no messages", "[contact_in_use]")
{
	content_db content{":memory:"};
	contact_db contact{":memory:"};

	// A live page with other sections is not a contact form.
	const auto page_id = content.add_page(make_page("about", true));
	add_section(content, page_id, "text");

	CHECK_FALSE(contact::contact_in_use(content, contact));
}

TEST_CASE("true with a live page holding contact_form", "[contact_in_use]")
{
	content_db content{":memory:"};
	contact_db contact{":memory:"};

	const auto page_id = content.add_page(make_page("contact", true));
	add_section(content, page_id, "text");
	add_section(content, page_id, "contact_form");

	CHECK(contact::contact_in_use(content, contact));
}

TEST_CASE("false when that page is Not on site", "[contact_in_use]")
{
	content_db content{":memory:"};
	contact_db contact{":memory:"};

	const auto page_id = content.add_page(make_page("contact", false));
	add_section(content, page_id, "contact_form");

	CHECK_FALSE(contact::contact_in_use(content, contact));

	SECTION("and turns true once it is published, false again once unpublished")
	{
		auto page      = make_page("contact", true);
		page.id        = page_id;
		REQUIRE(content.update_page(page));
		CHECK(contact::contact_in_use(content, contact));

		page.published = false;
		REQUIRE(content.update_page(page));
		CHECK_FALSE(contact::contact_in_use(content, contact));
	}
}

TEST_CASE("true with one handled message and no form", "[contact_in_use]")
{
	content_db content{":memory:"};
	contact_db contact{":memory:"};

	const auto id = contact.record(message());
	REQUIRE(contact.set_handled(id, true));

	CHECK(contact::contact_in_use(content, contact));

	SECTION("and false again once the last message is deleted")
	{
		REQUIRE(contact.remove_submission(id));
		CHECK_FALSE(contact::contact_in_use(content, contact));
	}
}

TEST_CASE("false when the only live contact page is titled with a NEEDS-INPUT marker", "[contact_in_use]")
{
	// Such a page is the ordinary 404 to a visitor (content::is_for_visitors),
	// so nobody can reach its form.
	content_db content{":memory:"};
	contact_db contact{":memory:"};

	auto page  = make_page("contact", true);
	page.title = "NEEDS-INPUT: the contact page's title";
	page.id    = content.add_page(page);
	add_section(content, page.id, "contact_form");

	CHECK_FALSE(contact::contact_in_use(content, contact));

	// A second, real contact page is enough on its own.
	const auto real = content.add_page(make_page("write-to-us", true));
	add_section(content, real, "contact_form");
	CHECK(contact::contact_in_use(content, contact));
}

TEST_CASE("a marker later in a real title still counts", "[contact_in_use]")
{
	// Only a title that starts with the marker is one (content::is_needs_input).
	content_db content{":memory:"};
	contact_db contact{":memory:"};

	auto page  = make_page("contact", true);
	page.title = "Contact us (was NEEDS-INPUT)";
	page.id    = content.add_page(page);
	add_section(content, page.id, "contact_form");
	// Two forms on the one page are still one page.
	add_section(content, page.id, "contact_form");

	CHECK(contact::contact_in_use(content, contact));
}

TEST_CASE("a marker nav label still counts: the page is reachable by its address", "[contact_in_use]")
{
	// nav::build leaves it out of the nav, but /contact still answers.
	content_db content{":memory:"};
	contact_db contact{":memory:"};

	auto page      = make_page("contact", true);
	page.nav_label = "NEEDS-INPUT nav label";
	page.id        = content.add_page(page);
	add_section(content, page.id, "contact_form");

	CHECK(contact::contact_in_use(content, contact));
}
