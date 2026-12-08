#pragma once

#include <fstream>
#include <string>

#include "temp_path.hpp"

namespace test_support
{
	// A wt_config.xml holding the three google-oauth2 settings, for a
	// WTestEnvironment whose WServer reads them as the real server does:
	// Wt::Test::WTestEnvironment env{"", google_config_file()}.
	inline std::string google_config_file(const std::string& redirect_endpoint = "https://example.org/oauth2callback",
	                                      bool quiet_oidc_log = true)
	{
		const auto    path = unique_temp_path("ntr-google-config").string() + ".xml";
		std::ofstream out{path};
		out << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
		       "<server><application-settings location=\"*\">\n"
		    << (quiet_oidc_log ? "<log-config>* -debug -*:Auth.OidcService</log-config>\n" : "")
		    << "<properties>\n"
		       "<property name=\"google-oauth2-client-id\">test-client</property>\n"
		       "<property name=\"google-oauth2-client-secret\">test-secret</property>\n"
		       "<property name=\"google-oauth2-redirect-endpoint\">"
		    << redirect_endpoint
		    << "</property>\n"
		       "</properties></application-settings></server>\n";
		return path;
	}
} // namespace test_support
