// GPIO_COMMAND payload and ACK/ERROR reply tests. No hardware, runs on every platform.

#include <gtest/gtest.h>

#include "command_payload.h"

namespace tests {

namespace {

bool crc_matches(const protocol::WireMessage& msg)
{
	return msg.crc == protocol::compute_crc(msg.id, msg.dlc, msg.seq, msg.payload);
}

}

// @brief Verify the command uses correct [PIN][MODE][VALUE] layout with a valid CRC.
TEST(CommandPayload, EncodesPinModeValue)
{
	const protocol::WireMessage msg = protocol::gpio_command(13, true, 7);

	EXPECT_EQ(msg.id, protocol::MSG_GPIO_COMMAND);
	EXPECT_EQ(msg.seq, 7);
	EXPECT_EQ(msg.dlc, 3);
	EXPECT_EQ(msg.payload[0], 13);
	EXPECT_EQ(msg.payload[1], static_cast<uint8_t>(protocol::GpioMode::DIGITAL));
	EXPECT_EQ(msg.payload[2], 1);
	EXPECT_TRUE(crc_matches(msg));
	EXPECT_TRUE(protocol::valid_gpio_command(msg));
}

// @brief Verify that a wrong id, length, mode or value is refused before any pin changes.
TEST(CommandPayload, RejectsMalformedCommands)
{
	protocol::WireMessage msg = protocol::gpio_command(13, false, 0);
	ASSERT_TRUE(protocol::valid_gpio_command(msg));

	protocol::WireMessage wrong = msg;
	wrong.id = protocol::MSG_PING;
	EXPECT_FALSE(protocol::valid_gpio_command(wrong));

	wrong = msg;
	wrong.dlc = 2; // missing VALUE
	EXPECT_FALSE(protocol::valid_gpio_command(wrong));

	wrong = msg;
	wrong.payload[1] = 1; // wrong mode
	EXPECT_FALSE(protocol::valid_gpio_command(wrong));

	wrong = msg;
	wrong.payload[2] = 2; // wrong value
	EXPECT_FALSE(protocol::valid_gpio_command(wrong));
}

// @brief Verify that an OK reply echoes the request's id, pin and sequence number
TEST(CommandPayload, AckEchoesRequest)
{
	const protocol::WireMessage request = protocol::gpio_command(13, true, 9);
	const protocol::WireMessage reply = protocol::command_reply(request, protocol::CommandStatus::OK);

	EXPECT_EQ(reply.id, protocol::MSG_ACK);
	EXPECT_EQ(reply.seq, 9);
	EXPECT_EQ(reply.dlc, 4);
	EXPECT_EQ(reply.payload[0], static_cast<uint8_t>(protocol::MSG_GPIO_COMMAND >> 8));
	EXPECT_EQ(reply.payload[1], static_cast<uint8_t>(protocol::MSG_GPIO_COMMAND));
	EXPECT_EQ(reply.payload[2], 13);
	EXPECT_EQ(reply.payload[3], static_cast<uint8_t>(protocol::CommandStatus::OK));
	EXPECT_TRUE(crc_matches(reply));
}

// @brief Verify that any non-OK status is sent as MSG_ERROR
TEST(CommandPayload, FailureIsSentAsError)
{
	const protocol::WireMessage request = protocol::gpio_command(40, true, 3);

	const protocol::WireMessage invalid = protocol::command_reply(request, protocol::CommandStatus::INVALID);
	EXPECT_EQ(invalid.id, protocol::MSG_ERROR);
	EXPECT_EQ(invalid.payload[3], static_cast<uint8_t>(protocol::CommandStatus::INVALID));

	const protocol::WireMessage unavailable = protocol::command_reply(request, protocol::CommandStatus::UNAVAILABLE);
	EXPECT_EQ(unavailable.id, protocol::MSG_ERROR);
	EXPECT_EQ(unavailable.payload[2], 40);
	EXPECT_EQ(unavailable.payload[3], static_cast<uint8_t>(protocol::CommandStatus::UNAVAILABLE));
}

}
