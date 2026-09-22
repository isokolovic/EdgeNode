#pragma once

#include <cstdint>
#include <string>

#include "rpi/port.h"

namespace rpi::serial {

/// @brief CAN port using a raw SocketCAN socket. The MCP2515 chip and the
/// kernel's mcp251x driver do the actual CAN signalling; this class just opens
/// a socket bound to whatever network interface that driver exposes (e.g. can0)
/// and sends/receives frames through it.
/// 
/// This does not behave like UartPort underneath, even though it inherits the
/// same interface: a CAN frame always arrives or is sent as one complete unit,
/// there is no byte stream to reassemble. read()/write() here always deal with
/// exactly one frame's data (0-8 bytes), never more, never a partial frame. 
/// 11 bit ID is not part of the data
class CanPort : public IPort
{
public:
	CanPort() = default;
	~CanPort() override;

	/// @brief Disable copy construction.
	CanPort(const CanPort&) = delete;
	/// @brief Disable copy assignment.
	CanPort& operator=(const CanPort&) = delete;

	/// @brief Transfer ownership from another CAN port.
	CanPort(CanPort&& other) noexcept;
	/// @brief Transfer ownership by move assignment.
	CanPort& operator=(CanPort&& other) noexcept;

	/// @brief Open a raw CAN socket and bind it to the given interface (e.g. "can0").
	/// Bitrate is set by the network interface, not by the socket - the value is recorded and logged only, so a mismatch can be spotted in the log.
	bool open(const std::string& device, int bitrate = 500000) override;

	/// @brief Close the CAN socket.
	void close() override;

	/// @brief Send data as one CAN frame, using whatever id was set with set_tx_id().
	/// length must be 0-8. Returns the number of data bytes sent, or -1 on error.
	int write(const uint8_t* data, int length) override;

	/// @brief Receive one CAN frame and copy its data field out, with a timeout.
	/// Returns the frame DLC, 0 on timeout, or -1 on error. A frame is either fully
	/// delivered or not delivered at all, so no reassembly is needed by the caller.
	
	/// @brief Copy frame data into buffer. Return the number of bytes copied, 0 on timeout, or -1 on error. 
	/// Always either the whole frame or nothing.
	int read(uint8_t* buffer, int max_length, int timeout_ms = 1000) override;

	/// @brief Return true when the CAN socket is open.
	bool is_open() const override;

	/// @brief Set the id to use on every frame sent with write().
	bool set_tx_id(uint16_t id);

	/// @brief Return the identifier configured for outgoing frames.
	uint16_t tx_id() const { return tx_can_id; }

	/// @brief Return the identifier of the frame delivered by the last successful read().
	uint16_t last_rx_id() const { return rx_can_id; }

	/// @brief Return the bitrate recorded at open() time.
	int bitrate() const { return link_bitrate; }

private:
	// Socket descriptor. -1 = "not open", used by is_open(), by the destructor,
	// and to mark to mark an object that was just moved from
	int fd = -1;

	// Identifier stamped onto every outbound frame, configured per bound sensor source.
	uint16_t tx_can_id = 0;

	// Identifier of the most recently received frame.
	uint16_t rx_can_id = 0;

	// Bitrate value passed to open(). Stored for logging only
	int link_bitrate = 0;
};

}
