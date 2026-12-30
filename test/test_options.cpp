#include <gtest/gtest.h>

#include <string>
#include <vector>
#include "rpi/app/options.h"

namespace tests {

namespace {

/// @brief Run parse_options() as if the program was started with these arguments.
bool parse(std::vector<std::string> arguments, rpi::Options& options)
{
	arguments.insert(arguments.begin(), "EdgeNode"); // arguments[0] = the program name

	std::vector<char*> argv;
	for (auto& argument : arguments)
		argv.push_back(argument.data());

	return rpi::parse_options(static_cast<int>(argv.size()), argv.data(), options);
}

}

// @brief Verify that without arguments the values from node_config.h are used.
TEST(Options, DefaultsWithoutArguments)
{
	rpi::Options options;
	ASSERT_TRUE(parse({}, options));

	EXPECT_EQ(options.uart_device, configuration::uart_device);
	EXPECT_EQ(options.can_device, configuration::can_device);
	EXPECT_EQ(options.seconds, 0); // no time limit
	EXPECT_FALSE(options.verbose);
	EXPECT_EQ(options.command_source, -1); // no --set
}

// @brief Verify that every option is stored in its own field.
TEST(Options, ReadsAllOptions)
{
	rpi::Options options;
	ASSERT_TRUE(parse({ "--uart", "/dev/ttyUSB0", "--can", "can1", "--seconds", "30", "--verbose", "--set", "10", "1" }, options));

	EXPECT_EQ(options.uart_device, "/dev/ttyUSB0");
	EXPECT_EQ(options.can_device, "can1");
	EXPECT_EQ(options.seconds, 30);
	EXPECT_TRUE(options.verbose);
	EXPECT_EQ(options.command_source, 10);
	EXPECT_EQ(options.command_value, 1);
}

// @brief Verify that unknown options and options without a value are rejected.
TEST(Options, RejectsUnknownOrIncomplete)
{
	rpi::Options options;
	EXPECT_FALSE(parse({ "--unknown" }, options));
	EXPECT_FALSE(parse({ "--uart" }, options));
	EXPECT_FALSE(parse({ "--seconds" }, options));
	EXPECT_FALSE(parse({ "--set", "10" }, options)); // 0|1 is missing
}

// @brief Verify that --seconds accepts only whole numbers from 0 up.
TEST(Options, RejectsInvalidSeconds)
{
	rpi::Options options;
	EXPECT_FALSE(parse({ "--seconds", "abc" }, options));
	EXPECT_FALSE(parse({ "--seconds", "10s" }, options));
	EXPECT_FALSE(parse({ "--seconds", "-1" }, options));
}

// @brief Verify that --set accepts only an existing source and 0 or 1.
TEST(Options, RejectsInvalidSet)
{
	const auto count = std::to_string(static_cast<int>(coretypes::SensorSource::COUNT));

	rpi::Options options;
	EXPECT_FALSE(parse({ "--set", "-1", "1" }, options));
	EXPECT_FALSE(parse({ "--set", count, "1" }, options)); // first number after the last source
	EXPECT_FALSE(parse({ "--set", "10", "2" }, options));
}

}
