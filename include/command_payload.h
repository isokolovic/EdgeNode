// Shared GPIO_COMMAND payload and its ACK/ERROR reply, compiled by both boards.
// Must stay C++11 for avr-gcc (Arduino)

#pragma once

#include "edge_protocol_core.h"

namespace protocol {

/// @brief GPIO command mode. Only DIGITAL for now; a later PWM mode can carry a 0 - 255
/// in the same VALUE byte without changing the frame layout.
enum class GpioMode : uint8_t { DIGITAL = 0 };

/// @brief Command reply status carried by MSG_ACK/MSG_ERROR.
/// OK (sent as MSG_ACK): successful command, the pin was changed to the requested state.
/// INVALID (MSG_ERROR): malformed payload or an old/replayed sequence number.
/// UNAVAILABLE (MSG_ERROR): the pin is not an actuator of the receiving board in node_config.h.
enum class CommandStatus : uint8_t { OK = 0, INVALID = 1, UNAVAILABLE = 2 };

/// @brief Encode [PIN][MODE][VALUE] (3 payload bytes). 
/// PIN = physical pin on the receiving board (from configuration::actuator_for()),
/// MODE = DIGITAL, VALUE = 1 (HIGH) or 0 (LOW). 
inline WireMessage gpio_command(uint8_t pin, bool state, uint8_t seq)
{
	WireMessage msg = {};

	msg.id = MSG_GPIO_COMMAND;
	msg.dlc = 3;
	msg.seq = seq;

	msg.payload[0] = pin;
	msg.payload[1] = static_cast<uint8_t>(GpioMode::DIGITAL);
	msg.payload[2] = state ? 1 : 0;

	finalize_crc(msg);
	return msg;
}

/// @brief Check the payload shape before any pin is changed
inline bool valid_gpio_command(const WireMessage& msg)
{
	return msg.id == MSG_GPIO_COMMAND && msg.dlc == 3 &&
		msg.payload[1] == static_cast<uint8_t>(GpioMode::DIGITAL) && msg.payload[2] <= 1;
}


/// @brief Check if reply is valid for the given request - ACK (status OK) or ERROR (status INVALID or UNAVAILABLE).
inline WireMessage command_reply(const WireMessage& request, CommandStatus status)
{
	WireMessage reply = {};

	reply.id = status == CommandStatus::OK ? MSG_ACK : MSG_ERROR;
	reply.seq = request.seq;
	reply.dlc = 4;

	reply.payload[0] = static_cast<uint8_t>(request.id >> 8); // high byte of request id
	reply.payload[1] = static_cast<uint8_t>(request.id); // low byte of request id
	reply.payload[2] = request.dlc ? request.payload[0] : 0; // pin number (or 0 if request.dlc == 0)
	reply.payload[3] = static_cast<uint8_t>(status); 

	finalize_crc(reply);
	return reply;
}

} // namespace protocol
