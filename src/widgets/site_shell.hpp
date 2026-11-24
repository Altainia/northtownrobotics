#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WWidget.h>

#include <string>
#include <vector>

#include "nav_model.hpp"

// The page chrome: skip link, header, navigation, <main>, footer.
// Every page renders inside content().
class site_shell: public Wt::WContainerWidget
{
public:
	explicit site_shell(std::vector<nav_item> items);

	// The header's second landmark, <nav aria-label="Member">, after the public
	// menu and outside it: where controls for a signed-in visitor go.
	//
	// Deliberately empty and opaque here: site_shell renders every page on this
	// site, including public ones, and giving it a session and a task_db would
	// put a tasks query on the home page and the contact form. northtown_app
	// knows the session and fills it in. It is hidden until show_member_area(true),
	// so a signed-out visitor's screen reader announces no empty landmark.
	Wt::WContainerWidget* member_area()
	{
		return m_member_area;
	}

	void show_member_area(bool shown);

	// The <main> landmark. Page controllers add their sections here.
	Wt::WContainerWidget* content()
	{
		return m_main;
	}

	// Marks one nav link as the current page (aria-current="page").
	void set_active(const std::string& slug);

private:
	std::vector<nav_item>     m_items;
	Wt::WContainerWidget*     m_main{nullptr};
	Wt::WContainerWidget*     m_member_area{nullptr};
	std::vector<Wt::WAnchor*> m_links;
};
