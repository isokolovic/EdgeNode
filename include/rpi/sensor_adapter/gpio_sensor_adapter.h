#pragma once

#include "node_config.h"
#include "rpi/hal/gpio.h"
#include "rpi/sensor_adapter/sensor_adapter.h"

namespace rpi::gpio {

/// @brief Reads one sensor wired directly to the Raspberry Pi.
/// There is no link or frame to decode, so it does not inherit SensorAdapter, it only has the same poll().
///
/// DIGITAL: reads the pin directly, no setup needed.
///
/// DHT11: the Linux kernel driver reads the senso. This adapter just reads the files it creates.
/// Why: a DHT11 bit is a pulse of about 26 us (0) or 70 us (1). Linux can pause a program for longer
/// than that, so reading the pulses here would be unreliable.
///
/// Manual setup, only for a DHT11 on the RPi (on the Arduino nothing is needed):
/// 1. Add this line to /boot/firmware/config.txt: dtoverlay=dht11,gpiopin=4 (or whatever pin you use).
/// 2. Use the same pin in the DHT11 row in node_config.h.
/// 3. Reboot the RPi.
class GpioSensorAdapter
{
public:
	/// @brief Acquire the pin (DIGITAL) or find the driver's directory (DHT11) - se above for the manual setup.
	// Explicit: avoid accidental implicit conversions from SensorConfig.
	explicit GpioSensorAdapter(const configuration::SensorConfig& config, const char* iio_root = "/sys/bus/iio/devices");

	/// @brief Return true when the sensor can be read.
	/// False for a DHT11 usually means that the manual setup above is missing.
	bool is_valid() const { return config.kind == configuration::SensorKind::DHT11 ? device[0] != '\0' : pin.is_valid(); }

	/// @brief Wait up to timeout_ms for the next reading, one every interval_ms.
	/// A DHT11 returns temperature first and humidity on the next call.
	rpi::protocol::PacketResult poll(int timeout_ms = 50);

private:
	configuration::SensorConfig config; // row from node_config.h
	GpioPin pin; // DIGITAL only, the DHT11 pin belongs to the kernel driver
	char device[128] = {}; // DHT11 only, directory with the driver's files, empty = not found
	uint64_t last_sample = 0; // time of the last reading (ms)

	// One DHT11 read gives two values, so humidity waits here for the next poll()
	bool humidity_pending = false;
	coretypes::DataPacket humidity;
};

}
