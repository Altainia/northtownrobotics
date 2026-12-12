#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "admin/people_order.hpp"

using admin::move_to;

namespace
{
	staff_entry coach(std::string name, int ordinal)
	{
		staff_entry s;
		s.name    = std::move(name);
		s.role    = "Coach";
		s.ordinal = ordinal;
		return s;
	}

	alumni_entry grad(std::string name, int year)
	{
		alumni_entry a;
		a.name      = std::move(name);
		a.grad_year = year;
		return a;
	}

	std::vector<std::string> staff_names_in_order(const std::vector<staff_entry>& staff)
	{
		std::vector<std::string> out;
		for(const auto i: admin::staff_order(staff))
		{
			out.push_back(staff[i].name);
		}
		return out;
	}

	std::vector<std::string> alumni_names(const std::vector<alumni_entry>& alumni)
	{
		std::vector<std::string> out;
		for(const auto& a: alumni)
		{
			out.push_back(a.name);
		}
		return out;
	}

	std::vector<int> ordinals_in_order(const std::vector<staff_entry>& staff)
	{
		std::vector<int> out;
		for(const auto i: admin::staff_order(staff))
		{
			out.push_back(staff[i].ordinal);
		}
		return out;
	}
} // namespace

TEST_CASE("staff are ordered by ordinal, then name", "[people_order]")
{
	const std::vector<staff_entry> staff{coach("Bo", 2), coach("Amy", 1), coach("Cy", 2), coach("Al", 2)};
	CHECK(admin::staff_order(staff) == std::vector<std::size_t>{1, 3, 0, 2});
	CHECK(admin::staff_order({}).empty());
}

TEST_CASE("alumni groups run newest first with No year last", "[people_order]")
{
	const std::vector<alumni_entry> alumni{grad("A", 0), grad("B", 2020), grad("C", 2024), grad("D", 2020),
	                                       grad("E", 0)};
	const auto                      groups = admin::alumni_groups(alumni);
	REQUIRE(groups.size() == 3);
	CHECK(groups[0].grad_year == 2024);
	CHECK(groups[0].indices == std::vector<std::size_t>{2});
	CHECK(groups[1].grad_year == 2020);
	CHECK(groups[1].indices == std::vector<std::size_t>{1, 3});
	CHECK(groups[2].grad_year == 0);
	CHECK(groups[2].indices == std::vector<std::size_t>{0, 4});
	CHECK(admin::alumni_groups({}).empty());

	CHECK(admin::alumni_group_label(2024) == "Class of 2024");
	CHECK(admin::alumni_group_label(0) == "No year");
}

TEST_CASE("an out-of-order alumni array is grouped without losing anyone", "[people_order]")
{
	std::vector<alumni_entry> alumni{grad("A", 0), grad("B", 2020), grad("C", 2024), grad("D", 2020), grad("E", 0)};
	const auto                before = alumni;
	const auto                map    = admin::group_alumni(alumni);

	CHECK(alumni_names(alumni) == std::vector<std::string>{"C", "B", "D", "A", "E"});
	REQUIRE(map.size() == before.size());
	auto sorted = map;
	std::ranges::sort(sorted);
	CHECK(sorted == std::vector<std::size_t>{0, 1, 2, 3, 4});
	for(std::size_t old = 0; old < before.size(); ++old)
	{
		CHECK(alumni[map[old]].name == before[old].name);
	}

	// Already grouped: unchanged.
	const auto again = admin::group_alumni(alumni);
	CHECK(again == std::vector<std::size_t>{0, 1, 2, 3, 4});
}

TEST_CASE("target_of stays in range", "[people_order]")
{
	CHECK(admin::target_of(move_to::first, 3, 5) == 0);
	CHECK(admin::target_of(move_to::last, 1, 5) == 4);
	CHECK(admin::target_of(move_to::earlier, 3, 5) == 2);
	CHECK(admin::target_of(move_to::earlier, 0, 5) == 0);
	CHECK(admin::target_of(move_to::later, 3, 5) == 4);
	CHECK(admin::target_of(move_to::later, 4, 5) == 4);
	CHECK(admin::target_of(move_to::later, 9, 5) == 4);
	CHECK(admin::target_of(move_to::last, 0, 0) == 0);
}

TEST_CASE("each staff move renumbers the ordinals 1 to N", "[people_order]")
{
	// Array order differs from the drawn order on purpose, and the ordinals
	// are tied and sparse: A(1) B(5) C(5) D(9), drawn A B C D.
	const std::vector<staff_entry> start{coach("C", 5), coach("A", 1), coach("D", 9), coach("B", 5)};
	const std::vector<int>         one_to_n{1, 2, 3, 4};

	SECTION("from the middle to first")
	{
		auto staff = start;
		admin::move_staff(staff, 3, admin::target_of(move_to::first, 1, 4)); // B
		CHECK(staff_names_in_order(staff) == std::vector<std::string>{"B", "A", "C", "D"});
		CHECK(ordinals_in_order(staff) == one_to_n);
	}
	SECTION("from the middle, earlier")
	{
		auto staff = start;
		admin::move_staff(staff, 0, admin::target_of(move_to::earlier, 2, 4)); // C
		CHECK(staff_names_in_order(staff) == std::vector<std::string>{"A", "C", "B", "D"});
		CHECK(ordinals_in_order(staff) == one_to_n);
	}
	SECTION("from the middle, later")
	{
		auto staff = start;
		admin::move_staff(staff, 3, admin::target_of(move_to::later, 1, 4)); // B
		CHECK(staff_names_in_order(staff) == std::vector<std::string>{"A", "C", "B", "D"});
		CHECK(ordinals_in_order(staff) == one_to_n);
	}
	SECTION("from the first to last")
	{
		auto staff = start;
		admin::move_staff(staff, 1, admin::target_of(move_to::last, 0, 4)); // A
		CHECK(staff_names_in_order(staff) == std::vector<std::string>{"B", "C", "D", "A"});
		CHECK(ordinals_in_order(staff) == one_to_n);
	}
	SECTION("from the last to first")
	{
		auto staff = start;
		admin::move_staff(staff, 2, 0); // D
		CHECK(staff_names_in_order(staff) == std::vector<std::string>{"D", "A", "B", "C"});
		CHECK(ordinals_in_order(staff) == one_to_n);
	}
	SECTION("a move that stays put still renumbers")
	{
		auto staff = start;
		admin::move_staff(staff, 1, 0); // A, already first
		CHECK(staff_names_in_order(staff) == std::vector<std::string>{"A", "B", "C", "D"});
		CHECK(ordinals_in_order(staff) == one_to_n);
	}

	// The array itself is never reordered: an index names the same person.
	auto staff = start;
	admin::move_staff(staff, 2, 0);
	CHECK(staff[0].name == "C");
	CHECK(staff[1].name == "A");
	CHECK(staff[2].name == "D");
	CHECK(staff[3].name == "B");
}

TEST_CASE("an alumnus moves only within their year", "[people_order]")
{
	// Out of year order on purpose: the move groups first.
	std::vector<alumni_entry> alumni{grad("X", 2019), grad("A", 2020), grad("B", 2020), grad("C", 2020),
	                                 grad("N", 0)};

	// C to first within 2020.
	auto at = admin::move_alumnus(alumni, 3, 0);
	CHECK(alumni_names(alumni) == std::vector<std::string>{"C", "A", "B", "X", "N"});
	CHECK(at == 0);
	CHECK(alumni[at].name == "C");

	// A past the end of its run is clamped to the end of 2020, never into 2019.
	at = admin::move_alumnus(alumni, 1, 99);
	CHECK(alumni_names(alumni) == std::vector<std::string>{"C", "B", "A", "X", "N"});
	CHECK(at == 2);

	// The only one in a year stays.
	at = admin::move_alumnus(alumni, 3, 0);
	CHECK(alumni_names(alumni) == std::vector<std::string>{"C", "B", "A", "X", "N"});
	CHECK(at == 3);

	// An ungrouped array is grouped by the move, and the mover found again.
	std::vector<alumni_entry> jumbled{grad("N", 0), grad("A", 2020), grad("Z", 2024), grad("B", 2020)};
	at = admin::move_alumnus(jumbled, 3, 0); // B to first of 2020
	CHECK(alumni_names(jumbled) == std::vector<std::string>{"Z", "B", "A", "N"});
	CHECK(at == 1);
}

TEST_CASE("a changed year puts the alumnus last in the new year", "[people_order]")
{
	std::vector<alumni_entry> alumni{grad("Z", 2024), grad("A", 2020), grad("B", 2020), grad("N", 0)};

	auto at = admin::move_alumnus_to_year(alumni, 0, 2020);
	CHECK(alumni_names(alumni) == std::vector<std::string>{"A", "B", "Z", "N"});
	CHECK(at == 2);
	CHECK(alumni[at].grad_year == 2020);

	at = admin::move_alumnus_to_year(alumni, 0, 0);
	CHECK(alumni_names(alumni) == std::vector<std::string>{"B", "Z", "N", "A"});
	CHECK(at == 3);

	at = admin::move_alumnus_to_year(alumni, 3, 2031);
	CHECK(alumni_names(alumni) == std::vector<std::string>{"A", "B", "Z", "N"});
	CHECK(at == 0);
	CHECK(alumni[0].grad_year == 2031);
}

TEST_CASE("a new alumnus's place is the end of their year", "[people_order]")
{
	const std::vector<alumni_entry> alumni{grad("Z", 2024), grad("A", 2020), grad("B", 2020), grad("N", 0)};
	CHECK(admin::alumni_insert_at(alumni, 2024) == 1);
	CHECK(admin::alumni_insert_at(alumni, 2020) == 3);
	CHECK(admin::alumni_insert_at(alumni, 2022) == 1);
	CHECK(admin::alumni_insert_at(alumni, 0) == 4);
	CHECK(admin::alumni_insert_at({}, 2020) == 0);
}

TEST_CASE("the position sentences", "[people_order]")
{
	const std::vector<std::string> names{"A", "B", "C"};
	CHECK(admin::staff_position_sentence(names, 0) == "Position 1 of 3 — first, before “B”");
	CHECK(admin::staff_position_sentence(names, 1) == "Position 2 of 3 — after “A”, before “C”");
	CHECK(admin::staff_position_sentence(names, 2) == "Position 3 of 3 — last, after “B”");
	CHECK(admin::staff_position_sentence({"A"}, 0) == "The only coach");
	CHECK(admin::staff_position_sentence(names, 3).empty());

	CHECK(admin::alumni_position_sentence(names, 1, 2024) ==
	      "Position 2 of 3 in Class of 2024 — after “A”, before “C”");
	CHECK(admin::alumni_position_sentence(names, 0, 2024) == "Position 1 of 3 in Class of 2024 — first, before “B”");
	CHECK(admin::alumni_position_sentence(names, 2, 2024) == "Position 3 of 3 in Class of 2024 — last, after “B”");
	CHECK(admin::alumni_position_sentence(names, 1, 0) == "Position 2 of 3 with no year — after “A”, before “C”");
	CHECK(admin::alumni_position_sentence({"A"}, 0, 2024) == "The only alumnus in Class of 2024");
	CHECK(admin::alumni_position_sentence({"A"}, 0, 0) == "The only alumnus with no year");
}
