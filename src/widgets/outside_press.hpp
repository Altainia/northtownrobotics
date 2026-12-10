#pragma once

#include <Wt/WApplication.h>
#include <Wt/WJavaScript.h>
#include <Wt/WObject.h>
#include <Wt/WWidget.h>

#include <stdexcept>
#include <string>

// A press outside something that is open — a panel, a menu — closing it.
//
// One pointerdown listener on the document, in the capture phase, installed by
// arm() when the thing opens and removed by disarm() on every other close
// route (and by the destructor: a listener that outlives its widget must not
// fire into a dead one). A press inside `inside` is ignored, so pressing the
// control that opened it to close it does not close it twice; a press
// anywhere else removes the listener, then emits pressed() — once — which the
// owner connects to its close. Focus is left where the press put it.
//
// The server keeps the open/closed state: pressed() is a JSignal, so the
// close happens there and the browser's copy follows, exactly as for any
// other click. The listener is sent with doJavaScript in reply to the press
// that opened the thing, so it is not a JSlot and reaches the browser after a
// page load too (CLAUDE.md's JSlot hazard).
//
// `window_key` names the window property the listener is kept under: arming a
// second time with the same key replaces the first listener. One key per
// kind of thing that opens (the bell's ntNotifOutside, the board's move menus'
// ntMoveOutside, the task page's "⋯" menu's ntTaskMoreOutside), so one open
// menu's listener never removes the bell's.
//
// Written once for the notification bell, and factored here when the board's
// "⋯" menu needed the same: a second hand-written copy is the one that forgets
// the disarm on some close route.
namespace ui
{
	class outside_press
	{
	public:
		outside_press(Wt::WObject* owner, const std::string& signal_name, std::string window_key):
		  m_pressed{owner, signal_name}, m_key{std::move(window_key)}
		{
			// Written into script unescaped, so only letters.
			if(m_key.empty() ||
			   m_key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos)
			{
				throw std::invalid_argument("ui::outside_press: window_key must be letters only");
			}
		}

		~outside_press() { disarm(); }

		outside_press(const outside_press&)            = delete;
		outside_press& operator=(const outside_press&) = delete;

		// Emitted by the browser on a press outside `inside` while armed.
		// Public so a test can stand in for the browser.
		Wt::JSignal<>& pressed() { return m_pressed; }

		// True while the listener is installed in the browser, as far as the
		// server knows. For tests, which cannot see queued JavaScript.
		bool armed() const { return m_armed; }

		// With `focus_leaving`, focus moving to anything outside `inside`
		// (Tab or Shift+Tab out of a list) counts as a press outside too.
		void arm(Wt::WWidget& inside, bool focus_leaving = false)
		{
			m_armed                = true;
			const std::string slot = "window." + m_key;
			const std::string add  = std::string{"document.addEventListener('pointerdown',h,true);"} +
			                        (focus_leaving ? "document.addEventListener('focusin',h,true);" : "");
			inside.doJavaScript("(function(){"
			                    "if(" +
			                    slot + "){" + remove_script(slot) +
			                    "}"
			                    "var h=function(e){"
			                    "var el=" +
			                    inside.jsRef() +
			                    ";"
			                    "if(el&&el.contains(e.target)){return;}"
			                    "document.removeEventListener('pointerdown',h,true);"
			                    "document.removeEventListener('focusin',h,true);"
			                    "if(" +
			                    slot + "===h){" + slot +
			                    "=null;}"
			                    "if(!el){return;}" +
			                    m_pressed.createCall({}) + "};" + slot + "=h;" + add + "})();");
		}

		void disarm()
		{
			if(!m_armed)
			{
				return;
			}
			m_armed = false;
			if(auto* const app = Wt::WApplication::instance())
			{
				const std::string slot = "window." + m_key;
				app->doJavaScript("(function(){if(" + slot + "){" + remove_script(slot) + slot + "=null;}})();");
			}
		}

	private:
		static std::string remove_script(const std::string& slot)
		{
			return "document.removeEventListener('pointerdown'," + slot +
			       ",true);"
			       "document.removeEventListener('focusin'," +
			       slot + ",true);";
		}

		Wt::JSignal<> m_pressed;
		std::string   m_key;
		bool          m_armed{false};
	};
} // namespace ui
