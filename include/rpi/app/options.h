#pragma once

#include <string>
#include "node_config.h"

namespace rpi {

/// @brief Values from the command line. Defaults are used for options that are not given.
struct Options
{
	std::string uart_device = configuration::uart_device;
	std::string can_device = configuration::can_device;
	int seconds = 0; // 0 = no time limit
	bool verbose = false;
	int command_source = -1; // actuator for --set, -1 = no --set
	int command_value = 0; // 0 or 1
};

/// @brief Read the command line into options.
/// Prints the usage and returns false if an option is unknown or its value is wrong.
bool parse_options(int argc, char** argv, Options& options);

}
