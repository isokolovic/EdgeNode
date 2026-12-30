#pragma once

#include "core/data_packet.h"
#include "core/error.h"
#include "core/result.h"
#include "core/ring_buffer.h"
#include "edge_protocol_core.h"
#include "rpi/hal/i_port.h"

namespace rpi::protocol {

using PacketResult = coretypes::Result<coretypes::DataPacket, coretypes::Error>;
using FrameResult = coretypes::Result<::protocol::WireMessage, coretypes::Error>;
using CommandResult = coretypes::Result<bool, coretypes::Error>;

/// @brief This class is the base for the transport-specific adapters that talk to the Arduino over UART or CAN.
/// It handles the protocol-level logic, like sequence numbers, CRC checks, and command/ACK matching. 
/// Subclasses only implement the transport-specific frame sending and receiving (protected virtual methods).
class SensorAdapter
{
public:
	virtual ~SensorAdapter() = default;
	
	/// @brief Read from the port and try to get one decoded sensor reading.
	/// Returns the reading if a full, valid SENSOR_DATA frame came in. Otherwise returns the reason, e.g. TIMEOUT, CRC/FRAMING, etc.
	PacketResult poll(int timeout_ms = 100);

	/// @brief Send a GPIO_COMMAND and wait for the matching ACK within the timeout.
	/// Returns true if command was accepted. Otherwise false and a reason, e.g. COMMAND_REJECTED, ACK_TIMEOUT, etc.
	CommandResult command(uint8_t pin, bool state, int timeout_ms = 1000);

	/// @brief Send a PING and wait for the PONG, to check the link end to end.
	CommandResult ping(int timeout_ms = 1000);

	/// @brief How many frames were dropped because the CRC did not match.
	uint32_t crc_errors() const { return crc_err; }

	/// @brief How many times a reading arrived with a sequence number ahead of the expected one,
	/// i.e. frames were lost in between.
	uint32_t sequence_gaps() const { return seq_gap_count; }

	/// @brief How many old or repeated SENSOR_DATA frames were dropped.
	uint32_t replays() const { return replay_count; }

protected:
	/// @brief Bind to an already-open port. 
	/// This class does not open or close it, so the port must outlive the adapter.
	SensorAdapter(serial::IPort& port, coretypes::Transport transport);

	/// @brief Receive one whole, CRC-checked frame without decoding its payload.
	virtual FrameResult receive_frame(int timeout_ms) = 0;

	/// @brief Send one frame wrapped in this transport's envelope (UART framing or a CAN frame).
	virtual CommandResult transmit(const ::protocol::WireMessage& msg, int timeout_ms) = 0;

	serial::IPort& port;

private:
	/// @brief Number of consecutive old frames that must be seen before we treat it as platform (Arduino) restart 
	/// and adopt the new numbering instead of rejecting it as a replay.
	/// Without this threshold, a single lost byte could cause the next 128 (half of uint8_t range) readings to be rejected as replays.
	static constexpr uint8_t replay_resync = 3;

	/// @brief Check the sequence number and turn a SENSOR_DATA frame into a DataPacket.
	PacketResult decode(const ::protocol::WireMessage& msg);

	/// @brief Send msg and wait for the reply that matches it (PONG or ACK).
	CommandResult exchange(::protocol::WireMessage& msg, uint16_t reply_id, int timeout_ms);

	coretypes::Transport transport; // stamped on every packet, so later stages know where it came from
		
	// Counters for the frames we send out
	// GPIO_COMMAND and PING have different sequence numbers because they are independent commands
	::protocol::SequenceCounter command_seq;
	::protocol::SequenceCounter ping_seq;

	uint8_t expected_rx_seq = 0; // sequence number we expect on the next incoming SENSOR_DATA frame
	bool rx_seq_valid = false; // false until the first incoming SENSOR_DATA frame sets expected_rx_seq
	uint8_t replay_run = 0; // old frames seen in a row, compared against replay_resync

	uint32_t crc_err = 0;
	uint32_t seq_gap_count = 0;
	uint32_t replay_count = 0;

	// This ring buffer is used to store incoming sensor readings that arrive while waiting for a command ACK or PONG reply. 
	// It allows the adapter to handle asynchronous sensor data without losing any readings. 	
	coretypes::RingBuffer<coretypes::DataPacket, 64> pending;
};

}
