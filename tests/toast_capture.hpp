#pragma once

// A toast area in a unit test's application, as site_shell builds one on
// every page, so what a screen confirms through status_region::announce
// (ui::toast) can be read: the live region's words, and the toasts drawn.
// Construct it after the Wt::WApplication and before the screen under test.

#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <string>
#include <vector>

#include "widgets/toast.hpp"

namespace test_support
{
	class toast_capture
	{
	public:
		toast_capture(): m_area{Wt::WApplication::instance()->root()->addNew<ui::toast_area>()} {}

		// The live region's words as a person reads them: the repeat mark
		// (trailing no-break spaces) removed. Empty when nothing was said.
		std::string said() const
		{
			auto       value = m_area->live()->text().toUTF8();
			const auto nbsp  = std::string{" "};
			while(value.ends_with(nbsp))
			{
				value.erase(value.size() - nbsp.size());
			}
			return value;
		}

		// The live region's words exactly, repeat mark included.
		std::string raw() const { return m_area->live()->text().toUTF8(); }

		// The words of every toast drawn, oldest first.
		std::vector<std::string> shown() const
		{
			std::vector<std::string> out;
			collect(m_area, out);
			return out;
		}

		bool shows(const std::string& words) const
		{
			for(const auto& s: shown())
			{
				if(s == words)
				{
					return true;
				}
			}
			return false;
		}

		void clear() { m_area->clear(); }

		ui::toast_area* area() const { return m_area; }

	private:
		static void collect(Wt::WWidget* widget, std::vector<std::string>& out)
		{
			if(auto* const text = dynamic_cast<Wt::WText*>(widget); text != nullptr && text->hasStyleClass("toast-text"))
			{
				// The prototype's words are empty and never a toast.
				if(!text->text().empty())
				{
					out.push_back(text->text().toUTF8());
				}
				return;
			}
			if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
			{
				for(int i = 0; i < container->count(); ++i)
				{
					collect(container->widget(i), out);
				}
			}
		}

		ui::toast_area* m_area;
	};
	// What the current application's toast area last said (the repeat mark
	// removed), or empty when there is no area: for a helper that reads a
	// screen's confirmation without holding the capture.
	inline std::string toast_said()
	{
		auto* const app  = Wt::WApplication::instance();
		auto* const area = app != nullptr ? dynamic_cast<ui::toast_area*>(app->findWidget("toasts")) : nullptr;
		if(area == nullptr)
		{
			return {};
		}
		auto       value = area->live()->text().toUTF8();
		const auto nbsp  = std::string{"\u00a0"};
		while(value.ends_with(nbsp))
		{
			value.erase(value.size() - nbsp.size());
		}
		return value;
	}
} // namespace test_support
