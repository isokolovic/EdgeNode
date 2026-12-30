#pragma once

#include "rpi/sensor_adapter/sensor_adapter.h"

namespace rpi::protocol {

/// @brief A sensor adapter that exchanges CAN frames with a sensor through an open port.
class CanSensorAdapter : public SensorAdapter
{
public:
	/// @brief Constructs a CAN sensor adapter that reads and writes through the given CAN port.
	explicit CanSensorAdapter(serial::IPort& port);

private:	
	/// @brief Receives a single frame from the CAN transport, waiting up to the given timeout.
	FrameResult receive_frame(int timeout_ms) override;
		
	/// @brief Sends a wire protocol message and returns the result of the transmission.
	CommandResult transmit(const ::protocol::WireMessage& msg, int timeout_ms) override;
};

}
