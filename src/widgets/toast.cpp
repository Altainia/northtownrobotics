#include "widgets/toast.hpp"

#include <Wt/WApplication.h>
#include <Wt/WPushButton.h>

#include <algorithm>

#include "widgets/icons.hpp"
#include "widgets/ui_text.hpp"

namespace
{
	// U+00A0, appended to repeated words in the live region, as
	// status_region::announce does: text set to what it already holds sends
	// the browser nothing, so the second "Saved." would never be heard.
	constexpr std::string_view repeat_mark{" "};

	// A toast's words and its X, in `toast`. The X sits in its own span: an
	// icon button carries no class of its own (tests/js/test_button_system.mjs),
	// so the hook, .toast-dismiss, is its holder.
	Wt::WPushButton* fill_toast(Wt::WContainerWidget* toast, std::string_view message)
	{
		toast->setStyleClass("toast");
		auto* const text = ui::add_text(toast, message, "toast-text");
		// A copy for sight: the live region has already said it.
		text->setAttributeValue("aria-hidden", "true");

		auto* const holder = toast->addNew<Wt::WContainerWidget>();
		holder->setHtmlTagName("span");
		holder->setStyleClass("toast-dismiss");
		auto* const dismiss = ui::add_icon_button(holder, ui::icon::close, "Dismiss notification", "Dismiss");
		dismiss->setAttributeValue("data-toast-action", "dismiss");
		return dismiss;
	}

	std::string current_path()
	{
		auto* const app = Wt::WApplication::instance();
		return app != nullptr ? app->internalPath() : std::string{};
	}
} // namespace

namespace ui
{
	toast_area::toast_area()
	{
		setId("toasts");
		// ui::toast finds the area by this name (WApplication::findWidget).
		setObjectName("toasts");
		setStyleClass("toasts");

		// The one live region, before the list, built with the page.
		m_live = addNew<Wt::WText>();
		m_live->setId("toasts-live");
		m_live->setTextFormat(Wt::TextFormat::Plain);
		m_live->setInline(false);
		m_live->setStyleClass("visually-hidden");
		m_live->setAttributeValue("role", "status");
		m_live->setAttributeValue("aria-live", "polite");

		// toast.js makes this a popover="manual" in the top layer; without
		// JavaScript it is a fixed box at the foot of the page.
		m_list = addNew<Wt::WContainerWidget>();
		m_list->setId("toast-list");
		m_list->setStyleClass("toast-list");

		// What toast.js copies for a toast it raises itself (ntrToast.show,
		// no server round trip), so its X is drawn by the icon helpers too.
		// Never shown; the copy's ids are taken off.
		auto* const prototype = addNew<Wt::WContainerWidget>();
		prototype->setId("toast-prototype");
		fill_toast(prototype, "");
		// Not .toast: nothing that counts or finds toasts may find it.
		prototype->setStyleClass("toast-prototype");
		prototype->setAttributeValue("hidden", "hidden");
		prototype->setAttributeValue("data-toast-prototype", "");

		// A navigation takes the toasts raised before it. Each remembers the
		// path it was raised on, so one raised on arrival at the new page
		// (a notice carried there) stays, whichever slot runs first.
		if(auto* const app = Wt::WApplication::instance())
		{
			app->internalPathChanged().connect(this, [this](const std::string& path) { drop_before(path); });
		}
	}

	void toast_area::show_message(std::string_view message)
	{
		m_retired.clear();
		const auto said = m_live->text().toUTF8();
		ui::set_plain_text(m_live,
		                   said == message ? std::string{message} + std::string{repeat_mark} : std::string{message});

		// The same words already shown: that toast goes, and the new one is
		// the restarted copy, at the end.
		const auto same = std::ranges::find_if(m_entries, [&](const entry& e) { return e.text == message; });
		if(same != m_entries.end())
		{
			remove_entry(same->widget);
		}
		while(m_entries.size() >= max_shown)
		{
			remove_entry(m_entries.front().widget);
		}

		auto* const toast = m_list->addNew<Wt::WContainerWidget>();
		toast->setAttributeValue("data-toast", "");
		auto* const dismiss = fill_toast(toast, message);
		// toast.js has already hidden it and moved the focus; without
		// JavaScript this post (a submit, so no type="button") is how it goes.
		dismiss->clicked().connect(this, [this, toast] { remove_entry(toast); });

		m_entries.push_back(entry{std::string{message}, current_path(), toast});
	}

	void toast_area::clear()
	{
		while(!m_entries.empty())
		{
			remove_entry(m_entries.front().widget);
		}
		ui::set_plain_text(m_live, "");
	}

	void toast_area::remove_entry(Wt::WContainerWidget* widget)
	{
		const auto at = std::ranges::find_if(m_entries, [&](const entry& e) { return e.widget == widget; });
		if(at == m_entries.end())
		{
			return;
		}
		m_entries.erase(at);
		// Kept, not destroyed: the X's own click may be what removes it, and
		// a widget must not be destroyed inside its own signal. Released by
		// the next toast.
		m_retired.push_back(m_list->removeWidget(widget));
	}

	void toast_area::drop_before(const std::string& path)
	{
		std::vector<Wt::WContainerWidget*> gone;
		for(const auto& e: m_entries)
		{
			if(e.path != path)
			{
				gone.push_back(e.widget);
			}
		}
		for(auto* const widget: gone)
		{
			remove_entry(widget);
		}
	}

	void toast(std::string_view message)
	{
		auto* const app = Wt::WApplication::instance();
		if(app == nullptr)
		{
			return;
		}
		if(auto* const area = dynamic_cast<toast_area*>(app->findWidget("toasts")))
		{
			area->show_message(message);
		}
	}
} // namespace ui
