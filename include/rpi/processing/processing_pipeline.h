#pragma once

#include <cmath>
#include "node_config.h"

namespace rpi {

/// @brief Processes one reading: calibration (value * gain + offset), range check and moving average.
///	See node_config.h for the configuration details
///
/// A reading that fails a check is marked BAD, not dropped.
/// Used only by the consumer thread.
class ProcessingPipeline
{
public:
	/// @brief Process a reading with the settings for its source from node_config.h.
	// This is without any knowledge of the sensor type, board or pin. It only uses the source to find the settings.
	coretypes::DataPacket process(coretypes::DataPacket packet)
	{
		// Find the settings for this source
		for (const auto& config : configuration::processing)
		{
			if (config.source == packet.source)
				return process(packet, config);
		}

		// No settings for this source, so keep the value as it is. 
		// +/-3.4e38 is about the float limit = no range check (minimum = -3.4e38, maximum = 3.4e38) and no averaging (window = 1)
		const configuration::ProcessingConfig identity{packet.source, 1, 1, 0, -3.4e38f, 3.4e38f};

		return process(packet, identity);
	}

	/// @brief Process a reading with the given settings.
	/// BAD readings are not included in the average.
	/// This is when the source is known and the settings are already found
	coretypes::DataPacket process(coretypes::DataPacket packet, const configuration::ProcessingConfig& config)
	{
		const unsigned index = static_cast<unsigned>(packet.source); // Index into the history array, one per source

		// Unknown source, invalid number or unsupported window size
		if (index >= static_cast<unsigned>(coretypes::SensorSource::COUNT) || !std::isfinite(packet.value) ||
			config.window == 0 || config.window > 8)
		{
			packet.quality = coretypes::ReadingQuality::BAD;
			return packet;
		}

		// The sensor already marked it BAD, return it unchanged
		if (packet.quality == coretypes::ReadingQuality::BAD)
			return packet;

		// Calibration
		packet.value = packet.value * config.gain + config.offset;

		// Range check
		if (!std::isfinite(packet.value) || packet.value < config.minimum || packet.value > config.maximum)
		{
			packet.quality = coretypes::ReadingQuality::BAD;
			return packet;
		}

		// Clear the old samples if the window size changed
		// This is needed because the history is stored per source, not per window size. 
		// If the window size changes, the old samples are no longer valid.
		auto& state = history[index];
		if (state.window != config.window)
			state = History{}; // Reset the history for this source

		state.window = config.window; // Remember the window size for the next reading

		// Overwrite the oldest sample
		state.values[state.position] = packet.value; // Store the new sample
		// Move to the next slot, wrapping around to the beginning if needed
		state.position = static_cast<uint8_t>((state.position + 1) % config.window);

		// Average the samples collected so far
		// e.g. window = 3, readings 1, 2, 3, 4 -> results 1, 1.5, 2, 3
		// 1 = 1; 1, 2 = 1.5; 1,2,3 = 2; 2, 3, 4 = 3
		// This is needed because sensors readings can be noisy and the moving average smooths them out.

		if (state.count < config.window)
			++state.count;

		// Compute the average of the last count samples
		float sum = 0;
		for (uint8_t i = 0; i < state.count; ++i)
			sum += state.values[i];

		// Return the average as the new value
		packet.value = sum / state.count;

		// The reading is good, return it
		return packet;
	}
private:
	// Last readings of one source, used for the moving average. 
	// The largest window is 8.
	struct History
	{
		float values[8]{};
		uint8_t position = 0; // next slot to write
		uint8_t count = 0; // number of samples stored so far
		uint8_t window = 0; // window size used for these samples
	};

	// One history per source, indexed by SensorSource
	History history[static_cast<unsigned>(coretypes::SensorSource::COUNT)]{};
};

}
