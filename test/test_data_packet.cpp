#include "core/data_packet.h"
#include "core/ring_buffer.h"

#include <gtest/gtest.h>
#include <string>
#include <type_traits>

namespace tests {

using coretypes::ReadingQuality;
using coretypes::DataPacket;
using coretypes::SensorSource;

// @brief Test that the aggregate constructor correctly initialises all fields.
TEST(DataPacket, AggregateConstruction)
{
	DataPacket r{ 1234, SensorSource::DHT11_TEMPERATURE, 21.5f, ReadingQuality::GOOD }; // aggregate initialisation

	EXPECT_EQ(r.timestamp_ms, 1234u);
	EXPECT_EQ(r.source, SensorSource::DHT11_TEMPERATURE);
	EXPECT_FLOAT_EQ(r.value, 21.5f);
	EXPECT_EQ(r.quality, ReadingQuality::GOOD);
}

// @brief Test the default constructor and value initialisation of DataPacket.
TEST(DataPacket, ValueInitialisesToZero)
{
	DataPacket r{}; // uninitialised aggregate

	EXPECT_EQ(r.timestamp_ms, 0u);
	EXPECT_EQ(r.source, SensorSource::UNKNOWN);
	EXPECT_FLOAT_EQ(r.value, 0.0f);
	EXPECT_EQ(r.quality, ReadingQuality::GOOD);
}

// @brief Guards against someone later adding a constructor, destructor or std::string
// member: that would break the RingBuffer static_assert and the lock-free copy.
TEST(DataPacket, IsTriviallyCopyable)
{
	// Required so the reading can travel through the lock-free ring buffer.
	EXPECT_TRUE(std::is_trivially_copyable_v<DataPacket>);
}

// @brief End to end check of the actual message bus usage: a reading pushed into the
// ring buffer must come back out field for field identical.
TEST(DataPacket, TravelsThroughRingBuffer)
{
	coretypes::RingBuffer<DataPacket, 4> bus;

	DataPacket in{42, SensorSource::HALL_EFFECT, 99.0f, ReadingQuality::ESTIMATED};
	bus.push(in);

	auto out = bus.pop();

	ASSERT_TRUE(out.has_value());

	EXPECT_EQ(out->timestamp_ms, in.timestamp_ms);
	EXPECT_EQ(out->source, in.source);
	EXPECT_FLOAT_EQ(out->value, in.value);
	EXPECT_EQ(out->quality, in.quality);
}

// @brief Every valid source has its own printable name; anything else is UNKNOWN.
TEST(DataPacket, SourceNames)
{
	const auto count = static_cast<unsigned>(SensorSource::COUNT);
	for (unsigned i = 1; i < count; ++i)
	{
		const std::string name = coretypes::source_name(static_cast<SensorSource>(i));
		EXPECT_NE(name, "UNKNOWN") << "source " << i;
		for (unsigned j = 1; j < i; ++j)
			EXPECT_NE(name, coretypes::source_name(static_cast<SensorSource>(j))) << "sources " << i << " and " << j;
	}
	EXPECT_STREQ(coretypes::source_name(SensorSource::LED_RED), "LED_RED");
	EXPECT_STREQ(coretypes::source_name(SensorSource::UNKNOWN), "UNKNOWN");
	EXPECT_STREQ(coretypes::source_name(SensorSource::COUNT), "UNKNOWN");
}

} // namespace tests
