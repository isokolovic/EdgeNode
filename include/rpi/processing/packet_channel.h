#pragma once

#include <atomic>
#include <chrono>
#include <thread>
#include "core/error.h"
#include "core/ring_buffer.h"
#include "rpi/sensor_adapter/sensor_adapter.h"

namespace rpi {

/// @brief Carries readings from one producer thread to the consumer thread.
/// Each producer has its own channel, because RingBuffer allows only one writer and one reader.
/// When the buffer is full, the oldest reading is dropped.
struct PacketChannel
{
	coretypes::RingBuffer<coretypes::DataPacket, 64> packets;

	// Error statistics for the final report. 
	std::atomic<unsigned> errors{0};
	std::atomic<coretypes::Error> last_error{coretypes::Error::TIMEOUT}; // valid only when errors > 0.

	// true = no producer is running on this channel
	std::atomic<bool> finished{true};
};

/// @brief Producer thread: read one adapter and push every reading into its channel until stop is set.
/// Works with any adapter that has poll(), e.g. UART, CAN, GPIO or a fake one in tests.
template <class Adapter>
void produce(Adapter& adapter, PacketChannel& channel, std::atomic<bool>& stop)
{
	while (!stop.load())
	{
		// Short timeout, so the thread notices stop quickly
		auto result = adapter.poll(50); // 50 ms timeout
		if (result.is_ok())
		{
			channel.packets.push(result.value());
		}
		// Count only real errors
		// TIMEOUT = nothing arrived, NOT_READING = valid frame without sensor data (e.g. PONG)
		else if (result.error() != coretypes::Error::TIMEOUT && result.error() != coretypes::Error::NOT_READING)
		{
			channel.last_error.store(result.error());
			channel.errors.fetch_add(1);

			// A disconnected port fails immediately, so wait a little before trying again
			if (result.error() == coretypes::Error::CLOSED || result.error() == coretypes::Error::IO)
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
	}

	// Set last, after all readings are in the buffer
	channel.finished.store(true);
}

/// @brief Consumer thread: take readings from all channels and pass each one to process().
/// Returns when stop is set, all producers have finished and all channels are empty.
template <class Consume>
void consume(PacketChannel* channels, unsigned count, std::atomic<bool>& stop, Consume process)
{
	for (;;)
	{
		bool finished = true;
		bool received = false;
		for (unsigned i = 0; i < count; ++i)
		{
			// Check this before emptying the channel, so the last reading is not missed
			if (!channels[i].finished.load())
				finished = false;

			// Take at most 64 readings, then move on to the next channel
			// 64 = maximum number of readings that can be in the channel (RingBuffer capacity)
			for (unsigned n = 0; n < 64; ++n)
			{
				auto packet = channels[i].packets.pop();
				if (!packet)
					break;

				received = true;
				process(*packet);
			}
		}

		// Everything is processed and no producer is running
		if (stop.load() && finished && !received)
			return;

		// All channels are empty, wait a little before checking again
		if (!received)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
}

}
