
#include <gtest/gtest.h>

#include "node_config.h"

namespace tests {

// @brief Verify that sensor_for() and actuator_for() return the correct table row for each configured source
TEST(NodeConfig, LookupsFindTableRows)
{
	for (const auto& sensor : configuration::sensors)
		EXPECT_EQ(configuration::sensor_for(sensor.source), &sensor);

	for (const auto& actuator : configuration::actuators)
		EXPECT_EQ(configuration::actuator_for(actuator.source), &actuator);

	// Humidity has no row of its own; it comes from the DHT11 temperature pin.
	EXPECT_EQ(configuration::sensor_for(coretypes::SensorSource::DHT11_HUMIDITY),
		configuration::sensor_for(coretypes::SensorSource::DHT11_TEMPERATURE));

	EXPECT_EQ(configuration::sensor_for(coretypes::SensorSource::UNKNOWN), nullptr);
}

}
