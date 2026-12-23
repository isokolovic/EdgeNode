#include "rpi/sensor_adapter.h"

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
	// If it is not SENSOR_DATA, just drop it, no error counted.
	if (msg.id != ::protocol::MSG_SENSOR_DATA)
		return PacketResult::err(Error::NOT_READING);

	// SENSOR_DATA with a wrong length, unknown source or bad quality byte is a broken sender,
	// not line noise (the CRC already passed), so it gets its own error.
	coretypes::DataPacket packet;
	if (!::protocol::decode_sensor_reading(msg, packet))
		return PacketResult::err(Error::PAYLOAD);

	// Check the sequence number against what we expected from this sender.
	// The very first frame we ever see just sets the starting point, nothing to compare it against yet.
	// Only SENSOR_DATA moves this expectation; PONG and ACK echo the request's sequence number.
	if (rx_seq_valid)
	{
		// seq_gap() counts modulo 256: expected 10, got 13 -> 3 (frames 10..12 lost);
		// expected 10, got 9 -> 255, which means "behind", i.e. an old frame.
		const uint8_t gap = ::protocol::seq_gap(expected_rx_seq, msg.seq);
		if (gap >= 128)
		{
			// Old or duplicated frame. replay_resync of them in a row means the peer restarted
			// at zero: adopt the new numbering instead of rejecting up to 128 valid frames.
			if (++replay_run < replay_resync)
			{
				++replay_count;
				return PacketResult::err(Error::REPLAY);
			}
		}
		else if (gap != 0)
		{
			// Frames were lost in between. Count it, but this frame passed CRC and
			// is newer than anything seen, so it is still delivered.
			++seq_gap_count;
		}
	}

	replay_run = 0;
	rx_seq_valid = true;
	expected_rx_seq = static_cast<uint8_t>(msg.seq + 1);

	// Transport and arrival time are local; the wire frame carries neither.
	// steady_clock never jumps on NTP or manual clock changes, so intervals stay correct.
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
		// Only CRC failures are counted. TIMEOUT is normal on a quiet link, and FRAMING
		// is lost sync on the byte stream, not a corrupted frame.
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

	// One total deadline covers the write and every read, so sensor traffic
	// arriving before the reply cannot stretch the wait.
	using Clock = std::chrono::steady_clock;
	const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);

	auto sent = transmit(msg, timeout_ms);
	if (sent.is_err())
		return sent;

	while (Clock::now() < deadline)
	{
		const int remaining = static_cast<int>(
			std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count());
		auto frame = receive_frame(remaining > 0 ? remaining : 0);
		if (frame.is_err())
		{
			if (frame.error() == Error::CRC)
				++crc_err;
			// A dead port will not deliver the reply, so stop now instead of spinning until the
			// deadline. TIMEOUT, CRC and FRAMING just mean "keep waiting".
			if (frame.error() == Error::CLOSED || frame.error() == Error::IO)
				return CommandResult::err(frame.error());
			continue;
		}

		// A reply must echo the request sequence number. ACK/ERROR also echo the
		// request id and pin, so a stale reply for another command never matches.
		// Reply payload is [ID_HI][ID_LO][PIN][STATUS], e.g. an ACK for GPIO_COMMAND on pin 13
		// is [0x00][0x20][13][0]; STATUS 0 = OK.
		const auto& reply = frame.value();
		if (reply.seq == msg.seq)
		{
			if (reply_id == ::protocol::MSG_PONG && reply.id == reply_id && reply.dlc == 0)
				return CommandResult::ok(true);

			const bool echoes_request = reply.dlc == 4 &&
				reply.payload[0] == static_cast<uint8_t>(msg.id >> 8) &&
				reply.payload[1] == static_cast<uint8_t>(msg.id) &&
				reply.payload[2] == msg.payload[0];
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
	// PING has no payload (dlc 0), so the CRC only covers id, dlc and sequence number.
	::protocol::WireMessage msg{};
	msg.id = ::protocol::MSG_PING;
	msg.seq = ping_seq.next();
	::protocol::finalize_crc(msg);
	return exchange(msg, ::protocol::MSG_PONG, timeout_ms);
}

}
