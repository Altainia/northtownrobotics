#pragma once

#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>

#include <string>

class northtown_app: public Wt::WApplication
{
public:
	explicit northtown_app(const Wt::WEnvironment& env);

private:
	Wt::WContainerWidget* m_content{nullptr};

	void handle_path(const std::string& path);
};
