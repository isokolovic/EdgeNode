#pragma once

namespace coretypes {

/// @brief Reason a call failed. One enum for every layer (ports, adapters, pipeline): an error
/// is passed up unchanged, never translated into a per-layer enum.
/// TIMEOUT = nothing came in, CLOSED/IO = the port is gone, FRAMING/CRC/PAYLOAD = a frame came in but was bad.
/// A sequence gap is not an error: the frame is valid and is delivered, the gap is counted.
enum class Error
{
	TIMEOUT, CLOSED, IO, INVALID_ARGUMENT, FRAMING, CRC, PAYLOAD,
	REPLAY, NOT_READING, ACK_TIMEOUT, COMMAND_REJECTED, SENSOR_TIMEOUT, SENSOR_CHECKSUM
};

/// @brief Printable error name for logs. "UNKNOWN" for out-of-range values.
inline const char* error_name(Error error)
{
	switch (error)
	{
	case Error::TIMEOUT: return "TIMEOUT";
	case Error::CLOSED: return "CLOSED";
	case Error::IO: return "IO";
	case Error::INVALID_ARGUMENT: return "INVALID_ARGUMENT";
	case Error::FRAMING: return "FRAMING";
	case Error::CRC: return "CRC";
	case Error::PAYLOAD: return "PAYLOAD";
	case Error::REPLAY: return "REPLAY";
	case Error::NOT_READING: return "NOT_READING";
	case Error::ACK_TIMEOUT: return "ACK_TIMEOUT";
	case Error::COMMAND_REJECTED: return "COMMAND_REJECTED";
	case Error::SENSOR_TIMEOUT: return "SENSOR_TIMEOUT";
	case Error::SENSOR_CHECKSUM: return "SENSOR_CHECKSUM";
	}
	return "UNKNOWN";
}

} // namespace coretypes
