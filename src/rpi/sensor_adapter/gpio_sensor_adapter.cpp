#include "rpi/sensor_adapter/gpio_sensor_adapter.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

namespace rpi::gpio {

namespace {

// Current time in ms. 
// steady_clock does not jump when the system time changes.
uint64_t now_ms()
{
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count());
}

// The kernel driver shows DHT11 values as small text files (sysfs).
// Opens one such file and closes it when it goes out of scope (RAII).
struct SysfsFile
{
	int fd;

	// Open a sysfs file for reading. Returns fd < 0 on failure.
	explicit SysfsFile(const char* path) : fd(::open(path, O_RDONLY | O_CLOEXEC)) {}

	// Close the file descriptor when this object goes out of scope.
	~SysfsFile() { if (fd >= 0) ::close(fd); }
};

// Read a short text file. Returns the length, or -errno on failure.
int read_text(const char* path, char* text, size_t size)
{
	SysfsFile file(path);
	if (file.fd < 0)
		return -errno;

	const ssize_t got = ::read(file.fd, text, size - 1);
	if (got < 0)
		return -errno;

	// Null-terminate the text
	text[got] = '\0';

	return static_cast<int>(got); // static cast: avoid warning about signed/unsigned comparison
}

// Find the directory of the DHT11 driver
// Can change after a reboot, so search by name (starts with "dht11") instead of a fixed path.
// Returns false when the driver is not enabled, see the manual setup in the header.
bool find_dht11(const char* root, char* device, size_t size)
{
	std::unique_ptr<DIR, int (*)(DIR*)> dir(::opendir(root), ::closedir);
	if (!dir)
		return false;

	// Read the "name" file of every device until one matches
	while (const dirent* entry = ::readdir(dir.get()))
	{
		std::snprintf(device, size, "%s/%s", root, entry->d_name);

		// Read the "name" file of the device
		char path[256];
		std::snprintf(path, sizeof(path), "%s/name", device);
		
		char name[32];
		if (read_text(path, name, sizeof(name)) > 0 && std::strncmp(name, "dht11", 5) == 0)
			return true;
	}
	device[0] = '\0';
	return false;
}

// Read one DHT11 value.
coretypes::Result<float, coretypes::Error> read_milli(const char* device, const char* file)
{
	using coretypes::Error;
	using Value = coretypes::Result<float, Error>;

	char path[256];
	std::snprintf(path, sizeof(path), "%s/%s", device, file);
	char text[16];
	const int got = read_text(path, text, sizeof(text));

	// ETIMEDOUT = sensor did not answer (check wiring), EIO = corrupted data (bad checksum)
	if (got == -ETIMEDOUT)
		return Value::err(Error::SENSOR_TIMEOUT);
	if (got == -EIO)
		return Value::err(Error::SENSOR_CHECKSUM);
	if (got <= 0)
		return Value::err(Error::IO);

	// Convert the text to a number
	int milli = 0;
	if (std::from_chars(text, text + got, milli).ec != std::errc{})
		return Value::err(Error::IO);

	return Value::ok(milli / 1000.0f);
}

} // namespace

// DHT11: pin -1 means no pin is acquired, because the kernel driver already uses it.
GpioSensorAdapter::GpioSensorAdapter(const configuration::SensorConfig& config, const char* iio_root)
	: config(config),
	  pin(config.kind == configuration::SensorKind::DHT11 ? -1 : config.pin, PinMode::INPUT),
	  last_sample(now_ms())
{
	if (config.kind == configuration::SensorKind::DHT11)
		find_dht11(iio_root, device, sizeof(device));
}

rpi::protocol::PacketResult GpioSensorAdapter::poll(int timeout_ms)
{
	using rpi::protocol::PacketResult;
	using coretypes::Error;

	if (timeout_ms < 0)
		return PacketResult::err(Error::INVALID_ARGUMENT);

	// No pin or device, same as a closed port
	if (!is_valid())
		return PacketResult::err(Error::CLOSED);

	// Return the humidity left over from the last DHT11 read
	if (humidity_pending)
	{
		humidity_pending = false;
		return PacketResult::ok(humidity);
	}

	// Sleep until the next reading is due, but not longer than timeout_ms
	const uint64_t due = last_sample + config.interval_ms;
	const uint64_t now = now_ms();

	// Sleep until the next reading is due, but not longer than timeout_ms
	if (now < due)
		std::this_thread::sleep_for(std::chrono::milliseconds(std::min<uint64_t>(due - now, static_cast<unsigned>(timeout_ms))));
	if (now_ms() < due)
		return PacketResult::err(Error::TIMEOUT);

	// Fill in everything except the value
	coretypes::DataPacket packet;
	packet.source = config.source;
	packet.timestamp_ms = now_ms();
	packet.transport = coretypes::Transport::GPIO;

	// Set before reading, so a failed DHT11 read also waits a full interval
	last_sample = packet.timestamp_ms;

	if (config.kind != configuration::SensorKind::DHT11)
	{
		// DIGITAL: 1 = active, 0 = inactive. With active_low, LOW means active.
		packet.value = pin.read() == !config.active_low ? 1.0f : 0.0f;
		return PacketResult::ok(packet);
	}

	// DHT11: read both values, if either fails the whole reading is dropped
	const auto temperature = read_milli(device, "in_temp_input");
	if (temperature.is_err())
		return PacketResult::err(temperature.error());

	const auto relative_humidity = read_milli(device, "in_humidityrelative_input");
	if (relative_humidity.is_err())
		return PacketResult::err(relative_humidity.error());

	// Return the temperature now and keep the humidity for the next call
	packet.value = temperature.value();
	humidity = packet;
	humidity.source = coretypes::SensorSource::DHT11_HUMIDITY;
	humidity.value = relative_humidity.value();
	humidity_pending = true;

	return PacketResult::ok(packet);
}

}
