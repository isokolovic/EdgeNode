#include "rpi/sensor_adapter/can_sensor_adapter.h"
#include "rpi/hal/can_port.h"
#include "rpi/edge_protocol.h"

namespace rpi::protocol {

using coretypes::Error;

CanSensorAdapter::CanSensorAdapter(serial::IPort& port)
	: SensorAdapter(port, coretypes::Transport::CAN)
{
}

FrameResult CanSensorAdapter::receive_frame(int timeout_ms)
{
	// Read a CAN frame from the port or return an error
	uint8_t buffer[serial::CanPort::max_message] = {};
	const auto got = port.read(buffer, sizeof(buffer), timeout_ms); 
	if (got.is_err())
		return FrameResult::err(got.error());
	
	const size_t length = got.value();

	// merge the first two bytes into a 16-bit ID - shift left 8 bits and OR with the second byte
	const uint16_t id = static_cast<uint16_t>((buffer[0] << 8) | buffer[1]);

	if (id > ::protocol::id_mask || length < serial::CanPort::id_bytes + 2 || length > serial::CanPort::max_message)
		return FrameResult::err(Error::FRAMING);

	// dlc = number of bytes in the payload = total length - 2 bytes for the ID
	const int dlc = static_cast<int>(length - serial::CanPort::id_bytes);

	// Shape is checked, so unpack_can() can only fail on the CRC.
	::protocol::WireMessage msg{};
	if (!rpi::protocol::unpack_can(id, buffer + serial::CanPort::id_bytes, dlc, msg))
		return FrameResult::err(Error::CRC);

	return FrameResult::ok(msg);
}

CommandResult CanSensorAdapter::transmit(const ::protocol::WireMessage& msg, int timeout_ms)
{
	if (timeout_ms < 0)
		return CommandResult::err(Error::INVALID_ARGUMENT);

	// Pack the message into a CAN frame, including the CRC, and write it to the port.
	uint8_t buffer[serial::CanPort::max_message];
	uint16_t id = 0;

	// dlc = total length - 2 bytes for the ID
	const int dlc = rpi::protocol::pack_can(msg, id, buffer + serial::CanPort::id_bytes,
		static_cast<int>(serial::CanPort::max_message - serial::CanPort::id_bytes));
	if (dlc < 0)
		return CommandResult::err(Error::INVALID_ARGUMENT);

	buffer[0] = static_cast<uint8_t>(id >> 8); // ID high byte
	buffer[1] = static_cast<uint8_t>(id);
		
	const size_t length = serial::CanPort::id_bytes + static_cast<size_t>(dlc);

	// Write the CAN frame to the port
	const auto sent = port.write(buffer, length);
	if (sent.is_err())
		return CommandResult::err(sent.error());
	if (sent.value() != length)
		return CommandResult::err(Error::IO);

	return CommandResult::ok(true);
}

}
