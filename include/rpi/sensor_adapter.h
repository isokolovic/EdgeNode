#pragma once

#include "core/data_packet.h"
#include "core/error.h"
#include "core/result.h"
#include "core/ring_buffer.h"
#include "edge_protocol_core.h"
#include "rpi/i_port.h"

namespace rpi::protocol {

using PacketResult = coretypes::Result<coretypes::DataPacket, coretypes::Error>;
using FrameResult = coretypes::Result<::protocol::WireMessage, coretypes::Error>;
using CommandResult = coretypes::Result<bool, coretypes::Error>;

/// @brief Turns received protocol frames into DataPacket values and sends commands back.
/// Transport-independent part: sequence check, replay detection, payload decoding, arrival
/// timestamp, error counters and command/ACK matching. Subclasses only move frames:
/// UartSensorAdapter finds frame boundaries in a byte stream, CanSensorAdapter gets whole frames.
/// Not thread-safe: each instance has one owning thread.
class SensorAdapter
{
public:
	virtual ~SensorAdapter() = default;

	/// @brief Read from the port and try to get one decoded sensor reading.
	/// Returns the reading if a full, valid SENSOR_DATA frame came in. Otherwise returns the
	/// reason: TIMEOUT if nothing came in within timeout_ms, CRC/FRAMING if a frame was
	/// corrupt, NOT_READING if a valid frame came in but it wasn't SENSOR_DATA (for example a
	/// PONG reply), REPLAY if it was an old or repeated reading.
	/// May not touch the port at all if there is already a reading or enough buffered data
	/// left over from the previous call.
	PacketResult poll(int timeout_ms = 100);

	/// @brief Send a GPIO_COMMAND and wait for the matching ACK within one total deadline.
	/// COMMAND_REJECTED = the other board refused (e.g. pin not configured as an actuator),
	/// ACK_TIMEOUT = no matching reply in time.
	CommandResult command(uint8_t pin, bool state, int timeout_ms = 1000);

	/// @brief Send a PING and wait for the PONG, to check the link end to end.
	/// Sensor readings that arrive before the reply are kept for the next poll() calls.
	CommandResult ping(int timeout_ms = 1000);

	/// @brief How many frames were dropped because the CRC did not match.
	uint32_t crc_errors() const { return crc_err; }

	/// @brief How many times a reading arrived with a sequence number ahead of the expected one,
	/// i.e. frames were lost in between. The frame that reveals the gap is still delivered.
	uint32_t sequence_gaps() const { return seq_gap_count; }

	/// @brief How many old or repeated SENSOR_DATA frames were dropped.
	uint32_t replays() const { return replay_count; }

protected:
	/// @brief Bind to an already-open port. This class does not open or close it,
	/// so the port must outlive the adapter.
	SensorAdapter(serial::IPort& port, coretypes::Transport transport);

	/// @brief Receive one whole, CRC-checked frame without decoding its payload.
	virtual FrameResult receive_frame(int timeout_ms) = 0;

	/// @brief Send one frame wrapped in this transport's envelope (UART framing or a CAN frame).
	virtual CommandResult transmit(const ::protocol::WireMessage& msg, int timeout_ms) = 0;

	serial::IPort& port;

private:
	/// @brief Consecutive old frames treated as a peer restart rather than a replay.
	/// E.g. the Arduino resets and starts again at seq 0 while we expect 200: the first two
	/// frames are dropped as replays, the third one adopts the new numbering.
	static constexpr uint8_t replay_resync = 3;

	/// @brief Check the sequence number and turn a SENSOR_DATA frame into a DataPacket.
	PacketResult decode(const ::protocol::WireMessage& msg);

	/// @brief Send msg and wait for the reply that matches it (PONG or ACK).
	CommandResult exchange(::protocol::WireMessage& msg, uint16_t reply_id, int timeout_ms);

	coretypes::Transport transport; // stamped on every packet, so later stages know where it came from

	// Separate counters because the Arduino tracks the expected sequence number per message id.
	// Sharing one counter would make every PING look like a gap in the command sequence.
	::protocol::SequenceCounter command_seq; // counter for GPIO_COMMAND frames we send out
	::protocol::SequenceCounter ping_seq; // counter for PING frames we send out

	uint8_t expected_rx_seq = 0; // sequence number we expect on the next incoming SENSOR_DATA frame
	bool rx_seq_valid = false; // false until the first incoming SENSOR_DATA frame sets expected_rx_seq
	uint8_t replay_run = 0; // old frames seen in a row, compared against replay_resync

	uint32_t crc_err = 0;
	uint32_t seq_gap_count = 0;
	uint32_t replay_count = 0;

	// Readings that arrived while command()/ping() waited for the reply, handed out by the next
	// poll() calls instead of being lost. 64 is far more than arrives during a 1 s timeout.
	coretypes::RingBuffer<coretypes::DataPacket, 64> pending;
};

}
