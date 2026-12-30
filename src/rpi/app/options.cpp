#include "rpi/app/options.h"

#include <charconv>
#include <iostream>
#include <string_view>

namespace rpi {
namespace {

// Convert text to a whole number. Returns false if anything is left over, e.g. "10s".
bool number(const char* text, int& value)
{
	const std::string_view input(text);
	const auto result = std::from_chars(input.data(), input.data() + input.size(), value);
	return result.ec == std::errc{} && result.ptr == input.data() + input.size();
}

}

bool parse_options(int argc, char** argv, Options& options)
{
	// argv[0] is the program name
	for (int i = 1; i < argc; ++i)
	{
		const std::string_view option(argv[i]);
		bool valid = true;

		if (option == "--uart" && i + 1 < argc)
			options.uart_device = argv[++i];

		else if (option == "--can" && i + 1 < argc)
			options.can_device = argv[++i];

		else if (option == "--verbose")
			options.verbose = true;

		else if (option == "--seconds" && i + 1 < argc)
			valid = number(argv[++i], options.seconds) && options.seconds >= 0;

		else if (option == "--set" && i + 2 < argc)
		{
			// --set SOURCE 0|1: each argv[++i] moves to the next argument and reads it.
			// && runs left to right, so SOURCE is read first, then the value.
			// Valid only if both are numbers, SOURCE exists and the value is 0 or 1.
			valid = number(argv[++i], options.command_source) && number(argv[++i], options.command_value) &&
				options.command_source >= 0 && options.command_source < static_cast<int>(coretypes::SensorSource::COUNT) &&
				(options.command_value == 0 || options.command_value == 1);
		}

		else
			valid = false; // unknown option or missing value

		if (!valid)
		{
			std::cerr << "Usage: EdgeNode [--uart /dev/ttyACM0] [--can can0] [--seconds N] [--verbose] [--set logical_source 0|1]\n";
			return false;
		}
	}
	return true;
}

}
