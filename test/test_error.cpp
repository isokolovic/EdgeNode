#include "core/error.h"

#include <gtest/gtest.h>

namespace tests {

using coretypes::Error;

// @brief Errors print by name, so logs and hardware tests never show bare numbers.
TEST(Error, Names)
{
	EXPECT_STREQ(coretypes::error_name(Error::TIMEOUT), "TIMEOUT");
	EXPECT_STREQ(coretypes::error_name(Error::COMMAND_REJECTED), "COMMAND_REJECTED");
	EXPECT_STREQ(coretypes::error_name(Error::SENSOR_CHECKSUM), "SENSOR_CHECKSUM");
	EXPECT_STREQ(coretypes::error_name(static_cast<Error>(200)), "UNKNOWN");
}

} // namespace tests
