#pragma once

#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEnvironment.h>

#include <functional>
#include <utility>

namespace ui
{
	// Holds a control that only works with JavaScript for a visitor whose
	// browser runs scripts, and words saying what to do instead for one whose
	// browser does not — never both, and never a control that cannot work.
	//
	// Progressive bootstrap means even a scripted visitor's FIRST response is
	// plain HTML, so environment().ajax() is false until Wt upgrades the page
	// and calls enableAjax() on every widget. The scripted content is built
	// now when Ajax is already on (a later rebuild of the screen), otherwise
	// on the upgrade, replacing the words; it is built once, and its signal
	// connections and doJavaScript() calls run with it. Same shape as
	// password_toggle_slot (form_field.cpp).
	//
	// The words are seen only for the moment between the plain-HTML response
	// and the upgrade, if at all: give them a class or id that
	// `html[data-scripted]` hides (_forms.scss), as #upload-nojs and
	// .script-needed are, and a scripted visitor never sees them at all.
	class scripted_slot: public Wt::WContainerWidget
	{
	public:
		using builder = std::function<void(Wt::WContainerWidget*)>;

		scripted_slot(builder build_scripted, const builder& build_unscripted):
		  m_build_scripted{std::move(build_scripted)}
		{
			if(Wt::WApplication::instance()->environment().ajax())
			{
				build();
				return;
			}
			build_unscripted(this);
		}

	protected:
		void enableAjax() override
		{
			Wt::WContainerWidget::enableAjax();
			build();
		}

	private:
		void build()
		{
			if(m_built)
			{
				return;
			}
			m_built = true;
			clear(); // the words, if they were there
			m_build_scripted(this);
		}

		builder m_build_scripted;
		bool    m_built{false};
	};
} // namespace ui
