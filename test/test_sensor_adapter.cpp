// Shared SensorAdapter logic: sequence tracking, replay handling and the
// request/reply exchange. Frames are queued directly, so no transport is involved.

#include <gtest/gtest.h>

#include <deque>
#include <vector>

#include "rpi/sensor_adapter.h"
#include "command_payload.h"
#include "sensor_payload.h"

namespace tests {

namespace {

// The adapter never touches the port itself here; frames come from the queue.
class NullPort : public rpi::serial::IPort
{
public:
	coretypes::Result<bool, coretypes::Error> open(const std::string&, int) override
	{
		return coretypes::Result<bool, coretypes::Error>::ok(true);
	}
	void close() override {}
	coretypes::Result<size_t, coretypes::Error> write(const uint8_t*, size_t length) override
	{
		return coretypes::Result<size_t, coretypes::Error>::ok(length);
	}
	coretypes::Result<size_t, coretypes::Error> read(uint8_t*, size_t, int) override
	{
		return coretypes::Result<size_t, coretypes::Error>::err(coretypes::Error::TIMEOUT);
	}
	bool is_open() const override { return true; }
};

// Replaces the transport envelope with a frame queue, so only the shared
// decode/exchange logic is under test.
class QueueAdapter : public rpi::protocol::SensorAdapter
{
public:
	explicit QueueAdapter(rpi::serial::IPort& port)
		: SensorAdapter(port, coretypes::Transport::UART)
	{
	}

	std::deque<protocol::WireMessage> inbox;
	std::vector<protocol::WireMessage> sent;

protected:
	rpi::protocol::FrameResult receive_frame(int) override
	{
		if (inbox.empty())
			return rpi::protocol::FrameResult::err(coretypes::Error::TIMEOUT);

		const protocol::WireMessage msg = inbox.front();
		inbox.pop_front();
		return rpi::protocol::FrameResult::ok(msg);
	}

	rpi::protocol::CommandResult transmit(const protocol::WireMessage& msg, int) override
	{
		sent.push_back(msg);
		return rpi::protocol::CommandResult::ok(true);
	}
};

protocol::WireMessage reading_frame(coretypes::SensorSource source, float value, uint8_t seq)
{
	coretypes::DataPacket reading;
	reading.source = source;
	reading.value = value;

	protocol::WireMessage msg{};
	protocol::encode_sensor_reading(reading, seq, msg);
	return msg;
}

protocol::WireMessage pong_frame(uint8_t seq)
{
	protocol::WireMessage msg{};
	msg.id = protocol::MSG_PONG;
	msg.seq = seq;
	protocol::finalize_crc(msg);
	return msg;
}

}

// @brief Verify that a forward gap is counted while the frame revealing it is still delivered.
TEST(SensorAdapter, DeliversFrameAfterGap)
{
	NullPort port;
	QueueAdapter adapter(port);
	adapter.inbox.push_back(reading_frame(coretypes::SensorSource::LIGHT, 1.0f, 0));
	adapter.inbox.push_back(reading_frame(coretypes::SensorSource::LIGHT, 2.0f, 5));

	ASSERT_TRUE(adapter.poll(0).is_ok());
	const auto second = adapter.poll(0);
	ASSERT_TRUE(second.is_ok());
	EXPECT_FLOAT_EQ(second.value().value, 2.0f);
	EXPECT_EQ(second.value().transport, coretypes::Transport::UART);
	EXPECT_EQ(adapter.sequence_gaps(), 1u);
	EXPECT_EQ(adapter.replays(), 0u);
}

// @brief Verify that a duplicated frame is dropped as REPLAY and the stream continues.
TEST(SensorAdapter, DropsDuplicateFrame)
{
	NullPort port;
	QueueAdapter adapter(port);
	adapter.inbox.push_back(reading_frame(coretypes::SensorSource::LIGHT, 1.0f, 0));
	adapter.inbox.push_back(reading_frame(coretypes::SensorSource::LIGHT, 1.0f, 0));
	adapter.inbox.push_back(reading_frame(coretypes::SensorSource::LIGHT, 3.0f, 1));

	ASSERT_TRUE(adapter.poll(0).is_ok());

	const auto duplicate = adapter.poll(0);
	ASSERT_TRUE(duplicate.is_err());
	EXPECT_EQ(duplicate.error(), coretypes::Error::REPLAY);

	const auto next = adapter.poll(0);
	ASSERT_TRUE(next.is_ok());
	EXPECT_FLOAT_EQ(next.value().value, 3.0f);
	EXPECT_EQ(adapter.replays(), 1u);
	EXPECT_EQ(adapter.sequence_gaps(), 0u);
}

// @brief Verify that a peer restart (counter back to zero) is adopted after a short
// run of old frames instead of locking out the next 128 readings.
TEST(SensorAdapter, ResyncsAfterPeerRestart)
{
	NullPort port;
	QueueAdapter adapter(port);
	for (uint8_t seq = 0; seq < 10; ++seq)
		adapter.inbox.push_back(reading_frame(coretypes::SensorSource::JOYSTICK, 50.0f, seq));
	for (uint8_t seq = 0; seq < 4; ++seq)
		adapter.inbox.push_back(reading_frame(coretypes::SensorSource::JOYSTICK, 60.0f, seq));

	for (int i = 0; i < 10; ++i)
		ASSERT_TRUE(adapter.poll(0).is_ok());

	EXPECT_TRUE(adapter.poll(0).is_err());
	EXPECT_TRUE(adapter.poll(0).is_err());
	EXPECT_TRUE(adapter.poll(0).is_ok());
	EXPECT_TRUE(adapter.poll(0).is_ok());
	EXPECT_EQ(adapter.replays(), 2u);
	EXPECT_EQ(adapter.sequence_gaps(), 0u);
}

// @brief Verify that a non-reading frame outside an exchange is reported, not decoded.
TEST(SensorAdapter, ReportsNonReadingFrame)
{
	NullPort port;
	QueueAdapter adapter(port);
	adapter.inbox.push_back(pong_frame(0));

	const auto result = adapter.poll(0);
	ASSERT_TRUE(result.is_err());
	EXPECT_EQ(result.error(), coretypes::Error::NOT_READING);
}

// @brief Verify that PING succeeds on the matching PONG and keeps a reading that arrived first.
TEST(SensorAdapter, PingKeepsInterleavedReading)
{
	NullPort port;
	QueueAdapter adapter(port);
	adapter.inbox.push_back(reading_frame(coretypes::SensorSource::LIGHT, 7.0f, 0));
	adapter.inbox.push_back(pong_frame(0));

	EXPECT_TRUE(adapter.ping(100).is_ok());
	ASSERT_EQ(adapter.sent.size(), 1u);
	EXPECT_EQ(adapter.sent[0].id, protocol::MSG_PING);

	const auto kept = adapter.poll(0);
	ASSERT_TRUE(kept.is_ok());
	EXPECT_FLOAT_EQ(kept.value().value, 7.0f);
}

// @brief Verify that command() succeeds only on an ACK echoing sequence, id and pin.
TEST(SensorAdapter, CommandAcknowledged)
{
	NullPort port;
	QueueAdapter adapter(port);
	adapter.inbox.push_back(reading_frame(coretypes::SensorSource::BUTTON, 1.0f, 0));
	adapter.inbox.push_back(protocol::command_reply(protocol::gpio_command(13, true, 0), protocol::CommandStatus::OK));

	EXPECT_TRUE(adapter.command(13, true, 100).is_ok());
	ASSERT_EQ(adapter.sent.size(), 1u);
	EXPECT_TRUE(protocol::valid_gpio_command(adapter.sent[0]));

	const auto kept = adapter.poll(0);
	ASSERT_TRUE(kept.is_ok());
	EXPECT_EQ(kept.value().source, coretypes::SensorSource::BUTTON);
}

// @brief Verify that an ACK for a different pin is ignored and the command times out.
TEST(SensorAdapter, IgnoresAckForOtherPin)
{
	NullPort port;
	QueueAdapter adapter(port);
	adapter.inbox.push_back(protocol::command_reply(protocol::gpio_command(12, true, 0), protocol::CommandStatus::OK));

	const auto result = adapter.command(13, true, 20);
	ASSERT_TRUE(result.is_err());
	EXPECT_EQ(result.error(), coretypes::Error::ACK_TIMEOUT);
}

// @brief Verify that MSG_ERROR from the peer is reported as COMMAND_REJECTED.
TEST(SensorAdapter, ErrorReplyRejectsCommand)
{
	NullPort port;
	QueueAdapter adapter(port);
	adapter.inbox.push_back(protocol::command_reply(protocol::gpio_command(40, true, 0), protocol::CommandStatus::UNAVAILABLE));

	const auto result = adapter.command(40, true, 100);
	ASSERT_TRUE(result.is_err());
	EXPECT_EQ(result.error(), coretypes::Error::COMMAND_REJECTED);
}

// @brief Verify that each command uses the next sequence number.
TEST(SensorAdapter, CommandSequenceAdvances)
{
	NullPort port;
	QueueAdapter adapter(port);
	adapter.inbox.push_back(protocol::command_reply(protocol::gpio_command(13, true, 0), protocol::CommandStatus::OK));
	adapter.inbox.push_back(protocol::command_reply(protocol::gpio_command(13, false, 1), protocol::CommandStatus::OK));

	EXPECT_TRUE(adapter.command(13, true, 100).is_ok());
	EXPECT_TRUE(adapter.command(13, false, 100).is_ok());
	ASSERT_EQ(adapter.sent.size(), 2u);
	EXPECT_EQ(adapter.sent[1].seq, 1);
}

// @brief Verify that negative or zero timeouts are refused before anything is sent.
TEST(SensorAdapter, RejectsInvalidTimeouts)
{
	NullPort port;
	QueueAdapter adapter(port);

	const auto polled = adapter.poll(-1);
	ASSERT_TRUE(polled.is_err());
	EXPECT_EQ(polled.error(), coretypes::Error::INVALID_ARGUMENT);

	const auto command = adapter.command(13, true, 0);
	ASSERT_TRUE(command.is_err());
	EXPECT_EQ(command.error(), coretypes::Error::INVALID_ARGUMENT);
	EXPECT_TRUE(adapter.sent.empty());
}

}
