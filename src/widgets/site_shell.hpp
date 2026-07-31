#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>

#include <string>
#include <vector>

#include "nav_model.hpp"

// The page chrome: skip link, header, navigation, <main>, footer.
// Every page renders inside content().
class site_shell: public Wt::WContainerWidget
{
public:
	explicit site_shell(std::vector<nav_item> items);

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
	std::vector<Wt::WAnchor*> m_links;
};
