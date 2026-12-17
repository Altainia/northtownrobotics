#pragma once

// Finding a widget by its DOM id and pressing a button, for widget tests that
// drive the real controls. Shared by admin_test_fixture.hpp and the task
// widgets' own tests.

#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

namespace
{
	// The widget carrying a given DOM id, or null.
	//
	// Wt's own find() searches objectName, not id, and these screens set ids
	// because ids are what a <label for>, an aria-describedby and an e2e
	// selector all address. Walking the tree is what lets a test drive the real
	// controls — type into the field a coach types into, press the button a
	// coach presses — rather than assert on rendered HTML and hope the wiring
	// behind it does what the markup implies.
	template<class T>
	T* find_by_id(Wt::WWidget& root, const std::string& id)
	{
		if(root.id() == id)
		{
			return dynamic_cast<T*>(&root);
		}
		for(auto* const child: root.children())
		{
			if(child == nullptr)
			{
				continue;
			}
			if(auto* const found = find_by_id<T>(*child, id); found != nullptr)
			{
				return found;
			}
		}
		return nullptr;
	}

	// Presses the control a coach would press. Note that a handler which
	// rebuilds its own container invalidates every pointer found before the
	// click, so anything needed afterwards has to be found again.
	[[maybe_unused]] void click(Wt::WWidget& root, const std::string& id)
	{
		auto* const button = find_by_id<Wt::WPushButton>(root, id);
		REQUIRE(button != nullptr);
		button->clicked().emit(Wt::WMouseEvent{});
	}
} // namespace
