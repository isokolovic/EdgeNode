// GpioPin RAII tests against the mock backend (EDGENODE_MOCK_GPIO=1), where a
// pin reads back the last level written to it. Real readback is hw_test_gpio.

#include <gtest/gtest.h>

#include <utility>

#include "rpi/hal/gpio.h"

namespace tests {

// @brief Verify that an output pin reads back what was written.
TEST(Gpio, WriteThenReadBack)
{
	rpi::gpio::GpioPin pin(17, rpi::gpio::PinMode::OUTPUT);
	ASSERT_TRUE(pin.is_valid());

	pin.write(true);
	EXPECT_TRUE(pin.read());
	pin.write(false);
	EXPECT_FALSE(pin.read());
}

// @brief Verify that out-of-range pins are refused and stay harmless to use.
TEST(Gpio, RejectsOutOfRangePin)
{
	rpi::gpio::GpioPin negative(-1, rpi::gpio::PinMode::OUTPUT);
	rpi::gpio::GpioPin too_high(54, rpi::gpio::PinMode::OUTPUT);
	EXPECT_FALSE(negative.is_valid());
	EXPECT_FALSE(too_high.is_valid());

	too_high.write(true);
	EXPECT_FALSE(too_high.read());
	EXPECT_FALSE(rpi::gpio::read_pin(54));
}

// @brief Verify that move construction transfers ownership and invalidates the source.
TEST(Gpio, MoveConstructTransfersOwnership)
{
	rpi::gpio::GpioPin original(18, rpi::gpio::PinMode::OUTPUT);
	rpi::gpio::GpioPin moved(std::move(original));

	EXPECT_FALSE(original.is_valid());
	ASSERT_TRUE(moved.is_valid());
	moved.write(true);
	EXPECT_TRUE(moved.read());
	moved.write(false);
}

// @brief Verify that move assignment releases the old pin and adopts the new one.
TEST(Gpio, MoveAssignTransfersOwnership)
{
	rpi::gpio::GpioPin target(22, rpi::gpio::PinMode::OUTPUT);
	rpi::gpio::GpioPin source(23, rpi::gpio::PinMode::OUTPUT);

	target = std::move(source);
	EXPECT_FALSE(source.is_valid());
	ASSERT_TRUE(target.is_valid());

	target.write(true);
	EXPECT_TRUE(rpi::gpio::read_pin(23));
	target.write(false);
}

}
