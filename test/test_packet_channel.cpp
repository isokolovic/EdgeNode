#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include "rpi/processing/packet_channel.h"

namespace tests {

namespace {

/// @brief Fake adapter that returns prepared results in order, then only TIMEOUT.
class FakeAdapter
{
public:
	rpi::protocol::PacketResult poll(int)
	{
		if (next < script.size())
			return script[next++];

		std::this_thread::sleep_for(std::chrono::milliseconds(1));
		return rpi::protocol::PacketResult::err(coretypes::Error::TIMEOUT);
	}

	std::vector<rpi::protocol::PacketResult> script;
	size_t next = 0;
};

/// @brief Create a successful result with one reading.
rpi::protocol::PacketResult reading(coretypes::SensorSource source, float value)
{
	coretypes::DataPacket packet;
	packet.source = source;
	packet.value = value;
	return rpi::protocol::PacketResult::ok(packet);
}

/// @brief Create a failed result with the given error.
rpi::protocol::PacketResult failure(coretypes::Error error)
{
	return rpi::protocol::PacketResult::err(error);
}

}

// @brief Verify that readings reach the consumer in order and errors are counted.
TEST(PacketChannel, DeliversPacketsAndCountsErrors)
{
	// Two readings and one real error (CRC). 
	// TIMEOUT and NOT_READING are not counted.
	FakeAdapter adapter;
	adapter.script = {
		reading(coretypes::SensorSource::LIGHT, 1.0f),
		failure(coretypes::Error::CRC),
		failure(coretypes::Error::TIMEOUT),
		failure(coretypes::Error::NOT_READING),
		reading(coretypes::SensorSource::LIGHT, 2.0f)
	};

	rpi::PacketChannel channel;
	channel.finished.store(false);
	std::atomic<bool> stop{false};
	std::atomic<unsigned> delivered{0};
	std::vector<float> values;

	// Run the producer and the consumer in separate threads

	// Producer thread: poll the adapter and push readings into the channel
	std::thread producer([&] { rpi::produce(adapter, channel, stop); });

	// Consumer thread: take readings from the channel and store them in values
	std::thread consumer([&]
	{
		rpi::consume(&channel, 1, stop, [&](const coretypes::DataPacket& p)
		{
			values.push_back(p.value);
			delivered.fetch_add(1);
		});
	});

	// Wait for both readings, but at most 2 s
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
	while (delivered.load() < 2 && std::chrono::steady_clock::now() < deadline)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));

	// Stop both threads and wait for them to finish
	stop.store(true);
	producer.join();
	consumer.join();
		
	ASSERT_EQ(values.size(), 2u); // must have received both readings
	EXPECT_FLOAT_EQ(values[0], 1.0f); 
	EXPECT_FLOAT_EQ(values[1], 2.0f);
	EXPECT_EQ(channel.errors.load(), 1u); // must have counted the CRC error
	EXPECT_EQ(channel.last_error.load(), coretypes::Error::CRC);
	EXPECT_TRUE(channel.finished.load()); // producer must have set finished after all readings were pushed
}

// @brief Verify that readings still in the channels are processed after stop is set.
TEST(PacketChannel, DrainsQueuedPacketsOnStop)
{
	// Three readings in two channels
	rpi::PacketChannel channels[2];
	coretypes::DataPacket p;
	p.value = 1.0f;
	channels[0].packets.push(p);

	p.value = 2.0f;
	channels[1].packets.push(p);

	p.value = 3.0f;
	channels[1].packets.push(p);

	// stop is already set, consume() must still process all three
	std::atomic<bool> stop{true};
	float sum = 0.0f;

	// collect all readings from both channels and sum their values
	rpi::consume(channels, 2, stop, [&](const coretypes::DataPacket& packet) { sum += packet.value; });

	EXPECT_FLOAT_EQ(sum, 6.0f);
}

}
