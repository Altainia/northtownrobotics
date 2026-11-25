#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>

#include <catch2/catch_test_macros.hpp>

#include "admin/key_chooser.hpp"
#include "admin_test_fixture.hpp"

namespace
{
	std::vector<admin::missing_image> missing_rows()
	{
		// Deliberately out of order: the chooser lists what it is given, and
		// find_missing_images is what sorts.
		return {
		  {.key  = "alpha.hero",
		   .uses = {{.kind = admin::reference_kind::section, .key = "alpha.hero", .label = "Page: FRC, section 2"},
		            {.kind = admin::reference_kind::robot, .key = "alpha.hero", .label = "Robot: Tim (2025)"}}},
		  {.key  = "beta.logo",
		   .uses = {{.kind = admin::reference_kind::sponsor, .key = "beta.logo", .label = "Sponsor: Beta"}}},
		};
	}

	Wt::WComboBox* select_of(Wt::WContainerWidget& root)
	{
		return find_by_id<Wt::WComboBox>(root, "alpha-key-select");
	}

	Wt::WLineEdit* other_of(Wt::WContainerWidget& root)
	{
		return find_by_id<Wt::WLineEdit>(root, "alpha-key-other");
	}

	std::string item(Wt::WComboBox& box, int i)
	{
		return box.itemText(i).toUTF8();
	}
} // namespace

TEST_CASE("options are the placeholder, every missing key, then Another key…", "[key_chooser]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;
	const auto                 rows = missing_rows();
	admin::key_chooser         chooser{&root, "alpha", rows, ""};

	auto* const box = select_of(root);
	REQUIRE(box != nullptr);
	REQUIRE(box->count() == 4);
	CHECK(item(*box, 0) == "Choose a key…");
	CHECK(item(*box, 1) == "alpha.hero — Page: FRC, section 2; Robot: Tim (2025)");
	CHECK(item(*box, 2) == "beta.logo — Sponsor: Beta");
	CHECK(item(*box, 3) == "Another key…");
}

TEST_CASE("a prefill that is a missing key selects it", "[key_chooser]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;
	const auto                 rows = missing_rows();
	admin::key_chooser         chooser{&root, "alpha", rows, "beta.logo"};

	CHECK(select_of(root)->currentIndex() == 2);
	CHECK(chooser.key() == "beta.logo");
	CHECK(other_of(root)->parent()->isHidden());
}

TEST_CASE("any other prefill selects Another key… with the field filled and shown", "[key_chooser]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;
	const auto                 rows = missing_rows();
	admin::key_chooser         chooser{&root, "alpha", rows, "  found.photo "};

	CHECK(select_of(root)->currentIndex() == 3);
	CHECK(other_of(root)->valueText().toUTF8() == "found.photo");
	CHECK_FALSE(other_of(root)->parent()->isHidden());
	CHECK(chooser.key() == "found.photo");
	CHECK(chooser.focus_target() == other_of(root));
}

TEST_CASE("an empty prefill selects the placeholder and key() is empty", "[key_chooser]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;
	const auto                 rows = missing_rows();
	admin::key_chooser         chooser{&root, "alpha", rows, ""};

	CHECK(select_of(root)->currentIndex() == 0);
	CHECK(chooser.key().empty());
	CHECK(other_of(root)->parent()->isHidden());
	CHECK(chooser.focus_target() == select_of(root));
}

TEST_CASE("Another key… with an empty or blank field gives no key; a typed one is trimmed", "[key_chooser]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;
	const auto                 rows = missing_rows();
	admin::key_chooser         chooser{&root, "alpha", rows, ""};

	select_of(root)->setCurrentIndex(3);
	other_of(root)->setValueText("   ");
	CHECK(chooser.key().empty());
	other_of(root)->setValueText("  x.y ");
	CHECK(chooser.key() == "x.y");
	// A stale value in the hidden field is not the key of a missing choice.
	select_of(root)->setCurrentIndex(1);
	CHECK(chooser.key() == "alpha.hero");
}

TEST_CASE("with nothing missing the options are the placeholder and Another key…", "[key_chooser]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;
	admin::key_chooser         chooser{&root, "alpha", {}, ""};

	CHECK(select_of(root)->count() == 2);
}

namespace
{
	// The text of the <label> whose buddy is `control`.
	std::string label_for(Wt::WWidget& root, const Wt::WWidget* control)
	{
		if(auto* const label = dynamic_cast<Wt::WLabel*>(&root); label != nullptr && label->buddy() == control)
		{
			return label->text().toUTF8();
		}
		for(auto* const child: root.children())
		{
			if(child != nullptr)
			{
				if(auto found = label_for(*child, control); !found.empty())
				{
					return found;
				}
			}
		}
		return {};
	}
} // namespace

TEST_CASE("the select and the revealed text field have different accessible names", "[key_chooser]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       root;
	const auto                 rows = missing_rows();
	admin::key_chooser         chooser{&root, "alpha", rows, "fresh.key"};

	// Two controls under one name read to a screen reader as the same one.
	CHECK(label_for(root, select_of(root)).starts_with("Key "));
	CHECK(label_for(root, other_of(root)) == "New key");
}
