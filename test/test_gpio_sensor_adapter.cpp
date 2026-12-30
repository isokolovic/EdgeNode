
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include "rpi/sensor_adapter/gpio_sensor_adapter.h"

namespace tests {

namespace {

/// @brief Create a node_config.h row for a button on the given RPi pin.
configuration::SensorConfig rpi_button(uint8_t pin, bool active_low)
{
	return { coretypes::SensorSource::BUTTON, configuration::Board::RPI, configuration::SensorKind::DIGITAL,
		pin, coretypes::Transport::GPIO, 1, active_low };
}

/// @brief Create a node_config.h row for a DHT11 on RPi pin 4.
configuration::SensorConfig rpi_dht11()
{
	return { coretypes::SensorSource::DHT11_TEMPERATURE, configuration::Board::RPI, configuration::SensorKind::DHT11,
		4, coretypes::Transport::GPIO, 1, false };
}

/// @brief Create a fake /sys/bus/iio/devices with one device that reports 23.4 deg C and 45 %.
std::filesystem::path fake_iio(const char* name)
{
	const auto root = std::filesystem::temp_directory_path() / "edgenode_test_iio";
	std::filesystem::remove_all(root);
	const auto device = root / "iio:device0";
	std::filesystem::create_directories(device);
	std::ofstream(device / "name") << name << '\n';
	std::ofstream(device / "in_temp_input") << "23400\n";
	std::ofstream(device / "in_humidityrelative_input") << "45000\n";
	return root;
}

}

// @brief Verify that a HIGH active-high input is read as 1.
TEST(GpioSensorAdapter, ReadsActiveHighInput)
{
	rpi::gpio::write_pin(17, true);
	rpi::gpio::GpioSensorAdapter adapter(rpi_button(17, false));
	ASSERT_TRUE(adapter.is_valid());

	const auto result = adapter.poll(50);
	ASSERT_TRUE(result.is_ok());
	EXPECT_EQ(result.value().source, coretypes::SensorSource::BUTTON);
	EXPECT_EQ(result.value().transport, coretypes::Transport::GPIO);
	EXPECT_FLOAT_EQ(result.value().value, 1.0f);
}

// @brief Verify that active_low inverts the level.
TEST(GpioSensorAdapter, InvertsActiveLowInput)
{
	rpi::gpio::write_pin(27, true);
	rpi::gpio::GpioSensorAdapter adapter(rpi_button(27, true));
	ASSERT_TRUE(adapter.is_valid());

	// HIGH = button released
	auto released = adapter.poll(50);
	ASSERT_TRUE(released.is_ok());
	EXPECT_FLOAT_EQ(released.value().value, 0.0f);

	// LOW = button pressed
	rpi::gpio::write_pin(27, false);
	auto pressed = adapter.poll(50);
	ASSERT_TRUE(pressed.is_ok());
	EXPECT_FLOAT_EQ(pressed.value().value, 1.0f);
}

// @brief Verify that a DHT11 reports temperature, then humidity from the same read.
TEST(GpioSensorAdapter, ReadsDht11FromKernelDriver)
{
	const auto root = fake_iio("dht11@4");
	rpi::gpio::GpioSensorAdapter adapter(rpi_dht11(), root.c_str());
	ASSERT_TRUE(adapter.is_valid());

	// First call returns the temperature
	const auto temperature = adapter.poll(50);
	ASSERT_TRUE(temperature.is_ok());
	EXPECT_EQ(temperature.value().source, coretypes::SensorSource::DHT11_TEMPERATURE);
	EXPECT_FLOAT_EQ(temperature.value().value, 23.4f);

	// Second call returns the humidity, with the same timestamp
	const auto humidity = adapter.poll(0);
	ASSERT_TRUE(humidity.is_ok());
	EXPECT_EQ(humidity.value().source, coretypes::SensorSource::DHT11_HUMIDITY);
	EXPECT_FLOAT_EQ(humidity.value().value, 45.0f);
	EXPECT_EQ(humidity.value().timestamp_ms, temperature.value().timestamp_ms);

	std::filesystem::remove_all(root);
}

// @brief Verify that a DHT11 without its kernel device is reported as CLOSED.
TEST(GpioSensorAdapter, MissingDht11IsClosed)
{
	const auto root = fake_iio("mcp3008");
	rpi::gpio::GpioSensorAdapter adapter(rpi_dht11(), root.c_str());
	EXPECT_FALSE(adapter.is_valid());

	const auto result = adapter.poll(0);
	ASSERT_TRUE(result.is_err());
	EXPECT_EQ(result.error(), coretypes::Error::CLOSED);

	std::filesystem::remove_all(root);
}

// @brief Verify that a pin that does not exist (above BCM 53) is reported as CLOSED.
TEST(GpioSensorAdapter, RefusedPinIsClosed)
{
	rpi::gpio::GpioSensorAdapter adapter(rpi_button(60, false));
	EXPECT_FALSE(adapter.is_valid());

	const auto result = adapter.poll(0);
	ASSERT_TRUE(result.is_err());
	EXPECT_EQ(result.error(), coretypes::Error::CLOSED);
}

// @brief Verify that a negative timeout is rejected.
TEST(GpioSensorAdapter, RejectsNegativeTimeout)
{
	rpi::gpio::GpioSensorAdapter adapter(rpi_button(17, false));
	ASSERT_TRUE(adapter.is_valid());

	const auto result = adapter.poll(-1);
	ASSERT_TRUE(result.is_err());
	EXPECT_EQ(result.error(), coretypes::Error::INVALID_ARGUMENT);
}

}
