#pragma once

#include <cstdint>
#include <string>

#include "rpi/hal/i_port.h"

namespace rpi::serial {

/// @brief UART port wrapper implementing the UART transport interface.
/// Inherits IPort so everything above the HAL talks to a transport, not to a UART.
/// Move-only RAII: the fd is acquired in open() and released in the destructor,
/// so no caller ever has to close it by hand.
class UartPort : public IPort
{
public:
	UartPort() = default;
	~UartPort() override; 

	/// @brief Disable copy construction.
	UartPort(const UartPort&) = delete;
	/// @brief Disable copy assignment.
	UartPort& operator=(const UartPort&) = delete;

	/// @brief Transfer ownership from another UART port.
	UartPort(UartPort&& other) noexcept;
	/// @brief Transfer ownership by move assignment.
	UartPort& operator=(UartPort&& other) noexcept;

	/// @brief Open a serial device at the given baud rate.
	coretypes::Result<bool, coretypes::Error> open(const std::string& device, int baud_rate = 9600) override;

	/// @brief Close the serial port.
	void close() override;

	/// @brief Send raw bytes. Returns bytes written; 0 when the tty output buffer is full.
	coretypes::Result<size_t, coretypes::Error> write(const uint8_t* data, size_t length) override;

	/// @brief Read raw bytes with timeout. Returns bytes read, or TIMEOUT if nothing arrived.
	/// The timeout is mandatory by design: a blocking read with no deadline would
	/// stall the whole pipeline when the peer stops sending.
	coretypes::Result<size_t, coretypes::Error> read(uint8_t* buffer, size_t max_length, int timeout_ms = 1000) override;

	/// @brief Return true when the serial port is open.
	bool is_open() const override;

private:
	// File descriptor for the serial port. -1 = "owns nothing" used
	// by is_open(), by the destructor, and to mark a moved-from object (move constructor/assignment).
	int fd = -1;
};

}
