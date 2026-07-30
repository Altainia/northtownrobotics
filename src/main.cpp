#include <Wt/WApplication.h>
#include <Wt/WServer.h>

#include <exception>
#include <iostream>

#include "northtown_app.hpp"

int main(int argc, char** argv)
{
	try
	{
		Wt::WServer server{argc, argv};

		server.addEntryPoint(Wt::EntryPointType::Application,
		                     [](const Wt::WEnvironment& env) { return std::make_unique<northtown_app>(env); });

		server.run();
	}
	catch(const std::exception& e)
	{
		std::cerr << "fatal: " << e.what() << "\n";
		return 1;
	}
	return 0;
}
