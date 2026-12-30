#include "rpi/sensor_adapter/sensor_adapter.h"

#include <chrono>
#include "command_payload.h"
#include "sensor_payload.h"

namespace rpi::protocol {

using coretypes::Error;

SensorAdapter::SensorAdapter(serial::IPort& port, coretypes::Transport transport)
	: port(port), transport(transport)
{
}

PacketResult SensorAdapter::decode(const ::protocol::WireMessage& msg)
{
	// The frame is valid, but it might not be a sensor reading (e.g. it could be a PONG). 
	if (msg.id != ::protocol::MSG_SENSOR_DATA)
		return PacketResult::err(Error::NOT_READING);

	// Try to decode WireMessage into a DataPacket
	coretypes::DataPacket packet;
	if (!::protocol::decode_sensor_reading(msg, packet))
		return PacketResult::err(Error::PAYLOAD);

	// rx_seq_valid is false until the first WireMessage arrives
	// Only SENSOR_DATA moves this expectation; PONG and ACK echo sequence number.
	if (rx_seq_valid)
	{
		// uint8_t gap = 0-255
		// if gap = 0 -> fresh packet, OK
		// if gap = 1..127 -> new packet, but some packets were lost in between
		// if gap = 128..255 -> old packet, replay or duplicate
		const uint8_t gap = ::protocol::seq_gap(expected_rx_seq, msg.seq);

		// Old packet, replay or duplicate.
		if (gap >= 128)
		{
			// If threshold is not reached, count it as a replay, not a restart. The frame is rejected.
			if (++replay_run < replay_resync)
			{
				++replay_count;
				return PacketResult::err(Error::REPLAY);
			}
		}
		// New packet, but some packets were lost in between.
		else if (gap != 0)
		{
			// Count it in, since it's newer than anything seen
			// Still, increase the gap counter to indicate that some frames were lost
			++seq_gap_count;
		}
	}

	// Reset the replay counter, mark the sequence number as valid, and update the expected sequence number.
	replay_run = 0;
	rx_seq_valid = true;
	expected_rx_seq = static_cast<uint8_t>(msg.seq + 1);

	// Set arrival timestamp and transport type in the DataPacket
	packet.transport = transport;
	packet.timestamp_ms = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count());

	return PacketResult::ok(packet);
}

PacketResult SensorAdapter::poll(int timeout_ms)
{
	if (timeout_ms < 0)
		return PacketResult::err(Error::INVALID_ARGUMENT);

	// Readings that arrived while waiting for an ACK or PONG go out first.
	if (auto packet = pending.pop())
		return PacketResult::ok(*packet);

	const auto frame = receive_frame(timeout_ms);
	if (frame.is_err())
	{
		// Only CRC failures are counted
		// If there is no traffic, TIMEOUT is expected. 
		if (frame.error() == Error::CRC)
			++crc_err;

		return PacketResult::err(frame.error());
	}

	return decode(frame.value());
}

CommandResult SensorAdapter::exchange(::protocol::WireMessage& msg, uint16_t reply_id, int timeout_ms)
{
	if (timeout_ms <= 0)
		return CommandResult::err(Error::INVALID_ARGUMENT);

	// Deadline is set to timeout_ms from now
	using Clock = std::chrono::steady_clock;
	const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);

	// Send the request and wait for the matching reply (ACK or PONG) until the timeout expires
	auto sent = transmit(msg, timeout_ms);
	if (sent.is_err())
		return sent;

	// wait for the matching reply (ACK or PONG) until the timeout expires
	while (Clock::now() < deadline)
	{
		// Calculate the remaining time until the deadline
		const int remaining = static_cast<int>(
			std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count());

		// Receive a frame from the port, with the remaining time as the timeout
		auto frame = receive_frame(remaining > 0 ? remaining : 0);

		// If the frame is invalid, check the error type and handle it accordingly
		if (frame.is_err())
		{
			if (frame.error() == Error::CRC)
				++crc_err;
			
			// If the port is closed or there is an I/O error, return the error immediately
			if (frame.error() == Error::CLOSED || frame.error() == Error::IO)
				return CommandResult::err(frame.error());
			
			continue;
		}

		// Extract the reply from the frame
		const auto& reply = frame.value();

		// If the reply sequence number matches the request, check if it's the expected reply type (PONG or ACK)
		if (reply.seq == msg.seq)
		{
			// If it's a PONG reply, return success
			if (reply_id == ::protocol::MSG_PONG && reply.id == reply_id && reply.dlc == 0)
				return CommandResult::ok(true);

			// If it's an ACK reply, check if it echoes the request
			// ACK is 4 bytes: ID high and low byte, pin number, state
			const bool echoes_request = reply.dlc == 4 && 
				reply.payload[0] == static_cast<uint8_t>(msg.id >> 8) &&
				reply.payload[1] == static_cast<uint8_t>(msg.id) &&
				reply.payload[2] == msg.payload[0];

			// Check if its an error or a valid ACK reply
			if (reply_id == ::protocol::MSG_ACK && echoes_request)
			{
				if (reply.id == ::protocol::MSG_ERROR)
					return CommandResult::err(Error::COMMAND_REJECTED);

				if (reply.id == reply_id && reply.payload[3] == 0)
					return CommandResult::ok(true);
			}
		}

		// Anything else is normal upstream traffic; keep readings for poll().
		auto packet = decode(reply);
		if (packet.is_ok())
			pending.push(packet.value());
	}

	return CommandResult::err(Error::ACK_TIMEOUT);
}

CommandResult SensorAdapter::command(uint8_t pin, bool state, int timeout_ms)
{
	auto msg = ::protocol::gpio_command(pin, state, command_seq.next());
	return exchange(msg, ::protocol::MSG_ACK, timeout_ms);
}

CommandResult SensorAdapter::ping(int timeout_ms)
{
	// PING has no payload (dlc 0)
	::protocol::WireMessage msg{};
	msg.id = ::protocol::MSG_PING;
	msg.seq = ping_seq.next();
	::protocol::finalize_crc(msg);

	return exchange(msg, ::protocol::MSG_PONG, timeout_ms);
}

}
