#include "northtown_app.hpp"

#include <Wt/WText.h>

northtown_app::northtown_app(const Wt::WEnvironment& env)
    : Wt::WApplication{env}
{
	setTitle("Northtown Robotics");
	useStyleSheet("/css/northtown.css?v=" BUILD_VERSION);

	m_content = root()->addNew<Wt::WContainerWidget>();

	internalPathChanged().connect(this, [this] { handle_path(internalPath()); });
	handle_path(internalPath());
}

void northtown_app::handle_path(const std::string& path)
{
	m_content->clear();
	m_content->addNew<Wt::WText>("Northtown Robotics");
}
