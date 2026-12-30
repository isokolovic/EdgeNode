
#include <gtest/gtest.h>

#include <cstring>
#include <deque>
#include <vector>

#include "rpi/hal/can_port.h"
#include "rpi/sensor_adapter/can_sensor_adapter.h"
#include "command_payload.h"
#include "sensor_payload.h"

namespace tests {

namespace {

constexpr int id_bytes = rpi::serial::CanPort::id_bytes;

// FakeCanPort is a simple mock of the rpi::serial::IPort interface that simulates a CAN port for testing purposes. 
class FakeCanPort : public rpi::serial::IPort
{
public:
	coretypes::Result<bool, coretypes::Error> open(const std::string&, int) override
	{
		opened = true;
		return coretypes::Result<bool, coretypes::Error>::ok(true);
	}
	void close() override { opened = false; }
	bool is_open() const override { return opened; }

	coretypes::Result<size_t, coretypes::Error> write(const uint8_t* data, size_t length) override
	{
		if (!opened)
			return coretypes::Result<size_t, coretypes::Error>::err(coretypes::Error::CLOSED);

		// Put the written frame into a vector for later inspection
		written.emplace_back(data, data + length);
		return coretypes::Result<size_t, coretypes::Error>::ok(length);
	}

	coretypes::Result<size_t, coretypes::Error> read(uint8_t* buffer, size_t max_length, int) override
	{
		if (!opened)
			return coretypes::Result<size_t, coretypes::Error>::err(coretypes::Error::CLOSED);
		if (frames.empty())
			return coretypes::Result<size_t, coretypes::Error>::err(coretypes::Error::TIMEOUT);

		const std::vector<uint8_t> frame = frames.front();
		frames.pop_front();
		if (frame.size() > max_length)
			return coretypes::Result<size_t, coretypes::Error>::err(coretypes::Error::INVALID_ARGUMENT);

		// Copy the frame data into the provided buffer
		std::memcpy(buffer, frame.data(), frame.size());
		return coretypes::Result<size_t, coretypes::Error>::ok(frame.size());
	}

	void queue(const protocol::WireMessage& msg)
	{
		uint8_t data[8];
		uint16_t id = 0;

		// Pack the message into a CAN frame, including the CRC
		const int dlc = protocol::pack_can(msg, id, data, sizeof(data));

		// disassemble the CAN frame into a vector of bytes
		std::vector<uint8_t> frame{static_cast<uint8_t>(id >> 8), static_cast<uint8_t>(id)};
		frame.insert(frame.end(), data, data + dlc);// Append the payload
		frames.push_back(frame); // Append the frame to the list
	}

	std::deque<std::vector<uint8_t>> frames;
	std::vector<std::vector<uint8_t>> written;
	bool opened = true;
};

uint16_t frame_id(const std::vector<uint8_t>& frame)
{
	return static_cast<uint16_t>((frame[0] << 8) | frame[1]);
}

protocol::WireMessage reading_frame(coretypes::SensorSource source, float value, uint8_t seq)
{
	coretypes::DataPacket reading;
	reading.source = source;
	reading.value = value;

	protocol::WireMessage msg{};

	// Encode the reading into a WireMessage with the specified sequence number
	protocol::encode_sensor_reading(reading, seq, msg);
	return msg;
}

}

/// @brief Verify that a single SENSOR_DATA frame is decoded correctly into a DataPacket.
TEST(CanSensorAdapter, DecodesSingleFrame)
{
	FakeCanPort port;
	port.queue(reading_frame(coretypes::SensorSource::HALL_EFFECT, 120.0f, 0));

	// Create a CanSensorAdapter with the fake port and poll for a reading
	rpi::protocol::CanSensorAdapter adapter(port);
	const auto result = adapter.poll(0);

	ASSERT_TRUE(result.is_ok());
	EXPECT_EQ(result.value().source, coretypes::SensorSource::HALL_EFFECT);
	EXPECT_FLOAT_EQ(result.value().value, 120.0f);
	EXPECT_EQ(result.value().transport, coretypes::Transport::CAN);
}

/// @brief Verify that a corrupted SENSOR_DATA frame is rejected with a CRC error
TEST(CanSensorAdapter, RejectsCorruptFrame)
{
	FakeCanPort port;
	port.queue(reading_frame(coretypes::SensorSource::BUTTON, 1.0f, 0));

	// Corrupt the CRC by flipping a bit in the payload
	port.frames.front()[id_bytes + 2] ^= 0xFF;

	rpi::protocol::CanSensorAdapter adapter(port);
	const auto result = adapter.poll(0);
	ASSERT_TRUE(result.is_err());
	EXPECT_EQ(result.error(), coretypes::Error::CRC);
	EXPECT_EQ(adapter.crc_errors(), 1u);
}

/// @brief Test that a SENSOR_DATA frame with insufficient payload is rejected with a FRAMING error.
TEST(CanSensorAdapter, RejectsShortFrame)
{
	FakeCanPort port;
	// MSG_SENSOR_DATA id and a single data byte.
	port.frames.push_back({0x00, static_cast<uint8_t>(protocol::MSG_SENSOR_DATA), 0x00});

	rpi::protocol::CanSensorAdapter adapter(port);
	const auto result = adapter.poll(0);
	ASSERT_TRUE(result.is_err());
	EXPECT_EQ(result.error(), coretypes::Error::FRAMING);
}

/// @brief Test that the adapter correctly reports TIMEOUT and CLOSED errors when no frames 
/// are available or the port is closed.
TEST(CanSensorAdapter, ReportsTimeoutAndClosed)
{
	FakeCanPort port;
	rpi::protocol::CanSensorAdapter adapter(port);

	// Poll with no queued frames should return TIMEOUT
	const auto idle = adapter.poll(0);
	ASSERT_TRUE(idle.is_err());
	EXPECT_EQ(idle.error(), coretypes::Error::TIMEOUT);

	port.close();
	const auto closed = adapter.poll(0);
	ASSERT_TRUE(closed.is_err());
	EXPECT_EQ(closed.error(), coretypes::Error::CLOSED);
}

/// @brief Verify that a GPIO_COMMAND is sent correctly and acknowledged by an ACK reply over CAN.
TEST(CanSensorAdapter, CommandAcknowledged)
{
	FakeCanPort port;
	port.queue(protocol::command_reply(protocol::gpio_command(13, true, 0), protocol::CommandStatus::OK));

	// Create a CanSensorAdapter with the fake port and send a GPIO command
	rpi::protocol::CanSensorAdapter adapter(port);
	EXPECT_TRUE(adapter.command(13, true, 100).is_ok());

	// Verify that the command was sent correctly
	ASSERT_EQ(port.written.size(), 1u);
	const auto& frame = port.written[0];
	EXPECT_EQ(frame_id(frame), protocol::MSG_GPIO_COMMAND);
	ASSERT_EQ(frame.size(), 7u); // ID_HI + ID_LO + SEQ + PIN + MODE + VALUE + CRC

	// Unpack the sent frame back into a WireMessage and verify its contents
	protocol::WireMessage sent{};
	ASSERT_TRUE(protocol::unpack_can(frame_id(frame), frame.data() + id_bytes, static_cast<int>(frame.size()) - id_bytes, sent));
	EXPECT_TRUE(protocol::valid_gpio_command(sent));
}

/// @brief Verify that a PING command is sent correctly and answered by a PONG reply over CAN.
TEST(CanSensorAdapter, PingAnswered)
{
	FakeCanPort port;
	protocol::WireMessage pong{};
	pong.id = protocol::MSG_PONG;
	protocol::finalize_crc(pong);
	port.queue(pong);

	rpi::protocol::CanSensorAdapter adapter(port);
	EXPECT_TRUE(adapter.ping(100).is_ok());
	ASSERT_EQ(port.written.size(), 1u);
	EXPECT_EQ(frame_id(port.written[0]), protocol::MSG_PING);
	EXPECT_EQ(port.written[0].size(), 4u); // ID_HI + ID_LO + SEQ + CRC
}

}
