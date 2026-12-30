#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "core/error.h"
#include "core/result.h"

namespace rpi::serial {

/// @brief Abstract transport interface implemented by every HAL port (UartPort, CanPort).
/// It is important that ports have a consistent interface, so that transport can be swapped without 
/// touching higher layers.
class IPort
{
public:
	virtual ~IPort() = default;

	/// @brief Open the transport at the given device and link speed.
	virtual coretypes::Result<bool, coretypes::Error> open(const std::string& device, int speed) = 0;

	/// @brief Close the transport and release the underlying resource.
	virtual void close() = 0;

	/// @brief Send raw bytes. Returns the number of bytes written, which can be less than length.
	virtual coretypes::Result<size_t, coretypes::Error> write(const uint8_t* data, size_t length) = 0;

	/// @brief Read raw bytes with a timeout. Returns the number of bytes read (at least 1),
	/// or TIMEOUT if nothing arrived.
	virtual coretypes::Result<size_t, coretypes::Error> read(uint8_t* buffer, size_t max_length, int timeout_ms) = 0;

	/// @brief Return true when the transport is open.
	virtual bool is_open() const = 0;
};

}
