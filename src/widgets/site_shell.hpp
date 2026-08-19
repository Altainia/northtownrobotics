#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WWidget.h>

#include <memory>
#include <string>
#include <vector>

#include "nav_model.hpp"

// The page chrome: skip link, header, navigation, <main>, footer.
// Every page renders inside content().
class site_shell: public Wt::WContainerWidget
{
public:
	// An already-built widget placed in the header, or nullptr.
	//
	// Deliberately opaque: site_shell renders every page on this site,
	// including public ones, and giving it a session and a task_db would put
	// a tasks query on the home page and the contact form. northtown_app
	// knows the session and decides whether to construct anything; the shell
	// only finds a place for it. The default keeps every existing
	// construction site — test_nav_model and every page test — compiling
	// unchanged.
	explicit site_shell(std::vector<nav_item> items, std::unique_ptr<Wt::WWidget> header_extra = nullptr);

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
