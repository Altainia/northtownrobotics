#pragma once

#include <Wt/WApplication.h>

#include <memory>
#include <string>

#include "contact/contact_db.hpp"
#include "content/content_db.hpp"
#include "media/media_db.hpp"
#include "widgets/site_shell.hpp"

class northtown_app: public Wt::WApplication
{
public:
	northtown_app(const Wt::WEnvironment& env, const std::string& db_path);

private:
	std::unique_ptr<content_db> m_content;
	std::unique_ptr<media_db>   m_media;
	std::unique_ptr<contact_db> m_contact;
	std::string                 m_source_ip;
	site_shell*                 m_shell{nullptr};

	void handle_path(const std::string& path);
	void show_page(const page_entry& page);
	void show_not_found();
	void show_robot(const robot_entry& robot);
	bool try_robot_path(const std::string& path);
};
