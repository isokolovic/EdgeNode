#include <gtest/gtest.h>

#include <limits>

#include "rpi/processing/processing_pipeline.h"

namespace tests {

namespace {

/// @brief Create a LIGHT reading with the given value.
coretypes::DataPacket measurement(float value)
{
	coretypes::DataPacket packet;
	packet.source = coretypes::SensorSource::LIGHT;
	packet.value = value;
	packet.transport = coretypes::Transport::UART;
	packet.timestamp_ms = 1234;
	return packet;
}

/// @brief Create processing settings for LIGHT.
configuration::ProcessingConfig stage(uint8_t window, float gain, float offset, float minimum, float maximum)
{
	return { coretypes::SensorSource::LIGHT, window, gain, offset, minimum, maximum };
}

}

// @brief Verify that gain 1, offset 0 and window 1 do not change the reading.
TEST(ProcessingPipeline, IdentityKeepsPacket)
{
	rpi::ProcessingPipeline pipeline;
	const auto out = pipeline.process(measurement(42.0f), stage(1, 1.0f, 0.0f, 0.0f, 100.0f));

	EXPECT_FLOAT_EQ(out.value, 42.0f); // Value is unchanged
	EXPECT_EQ(out.quality, coretypes::ReadingQuality::GOOD); // Quality is GOOD
	EXPECT_EQ(out.transport, coretypes::Transport::UART); // Transport is unchanged
	EXPECT_EQ(out.timestamp_ms, 1234u); // Timestamp is unchanged
}

// @brief Verify that calibration is value * gain + offset.
TEST(ProcessingPipeline, AppliesGainAndOffset)
{
	rpi::ProcessingPipeline pipeline;
	const auto out = pipeline.process(measurement(10.0f), stage(1, 2.0f, 1.0f, 0.0f, 100.0f)); // gain = 2, offset = 1

	EXPECT_FLOAT_EQ(out.value, 21.0f); // 2 * 10 + 1 = 21
}

// @brief Verify that a value outside the range is marked BAD.
TEST(ProcessingPipeline, OutOfRangeIsBad)
{
	rpi::ProcessingPipeline pipeline;
	const auto out = pipeline.process(measurement(150.0f), stage(1, 1.0f, 0.0f, 0.0f, 100.0f));

	EXPECT_EQ(out.quality, coretypes::ReadingQuality::BAD);
}

// @brief Verify that the result is the average of the last 3 readings.
TEST(ProcessingPipeline, AveragesOverWindow)
{
	rpi::ProcessingPipeline pipeline;
	const auto config = stage(3, 1.0f, 0.0f, 0.0f, 100.0f);

	EXPECT_FLOAT_EQ(pipeline.process(measurement(1.0f), config).value, 1.0f); // 1 = 1
	EXPECT_FLOAT_EQ(pipeline.process(measurement(2.0f), config).value, 1.5f); // 1,2 = 1.5
	EXPECT_FLOAT_EQ(pipeline.process(measurement(3.0f), config).value, 2.0f); // 1,2,3 = 2
	EXPECT_FLOAT_EQ(pipeline.process(measurement(4.0f), config).value, 3.0f); // 2,3,4 = 3
}

// @brief Verify that a BAD reading is not included in the average.
TEST(ProcessingPipeline, BadReadingSkipsWindow)
{
	rpi::ProcessingPipeline pipeline;
	const auto config = stage(2, 1.0f, 0.0f, 0.0f, 100.0f);

	pipeline.process(measurement(10.0f), config);
	pipeline.process(measurement(500.0f), config); // out of range
	EXPECT_FLOAT_EQ(pipeline.process(measurement(20.0f), config).value, 15.0f); // 10,20 = 15
}

// @brief Verify that NaN and readings already marked BAD stay BAD.
TEST(ProcessingPipeline, RejectsUnusableInput)
{
	rpi::ProcessingPipeline pipeline;
	const auto config = stage(1, 1.0f, 0.0f, 0.0f, 100.0f);

	const auto nan = pipeline.process(measurement(std::numeric_limits<float>::quiet_NaN()), config);
	EXPECT_EQ(nan.quality, coretypes::ReadingQuality::BAD);

	auto bad = measurement(50.0f);
	bad.quality = coretypes::ReadingQuality::BAD;
	const auto passed = pipeline.process(bad, config);
	EXPECT_EQ(passed.quality, coretypes::ReadingQuality::BAD); // Quality remains BAD
	EXPECT_FLOAT_EQ(passed.value, 50.0f); // Value is unchanged
}

// @brief Verify that invalid settings (window outside 1..8, infinite gain) mark the reading BAD.
TEST(ProcessingPipeline, RejectsInvalidConfig)
{
	rpi::ProcessingPipeline pipeline;

	const float infinity = std::numeric_limits<float>::infinity();

	EXPECT_EQ(pipeline.process(measurement(1.0f), stage(0, 1.0f, 0.0f, 0.0f, 100.0f)).quality, coretypes::ReadingQuality::BAD);
	EXPECT_EQ(pipeline.process(measurement(1.0f), stage(9, 1.0f, 0.0f, 0.0f, 100.0f)).quality, coretypes::ReadingQuality::BAD);
	EXPECT_EQ(pipeline.process(measurement(1.0f), stage(1, infinity, 0.0f, 0.0f, 100.0f)).quality, coretypes::ReadingQuality::BAD);
}

}
