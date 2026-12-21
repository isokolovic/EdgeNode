#pragma once

// <stdint.h>, not <cstdint>: also compiled by avr-gcc, which ships only the C headers.
#include <stdint.h>

namespace coretypes {

/// @brief Identifies the source of a sensor reading.
/// 1..7 are sensors (upstream, SENSOR_DATA payload).
/// 8..12 are actuators (downstream); node_config.h maps each one to a board and pin.
enum class SensorSource : uint8_t
{
    UNKNOWN = 0,
	DHT11_TEMPERATURE = 1, // DHT11 has two logical sources (temperature and humidity)
    DHT11_HUMIDITY = 2,
    SOUND = 3,
    LIGHT = 4,
    JOYSTICK = 5,
    HALL_EFFECT = 6,
    BUTTON = 7,
    RELAY = 8,
    BUZZER = 9,
    LED_RED = 10,
    LED_GREEN = 11,
    LED_BLUE = 12,
	COUNT, // This is not a valid source. It indicates the number of valid sources (used for validation). Must be last member!
};

/// @brief Indicates the quality or reliability of a sensor reading.
enum class ReadingQuality : uint8_t
{
	GOOD = 0, //Fresh data, reliable reading
	STALE = 1, //Data is old but still usable, may be less reliable
	ESTIMATED = 2, //Value is estimated based on previous readings or other sensors, not directly measured
	BAD = 3, //Data is unreliable or invalid, should not be used for decision making
	COUNT, // This is not a valid quality. It indicates the number of valid qualities (used for validation). Must be last member!
};

/// @brief Link a packet arrived on or must be sent on. Set by the adapter, not sent on the wire.
enum class Transport : uint8_t { UNKNOWN, UART, CAN, GPIO };

/// @brief MEASUREMENT = upstream (sensor -> pipeline), COMMAND = downstream (pipeline -> actuator).
enum class PacketKind : uint8_t { MEASUREMENT, COMMAND };

/// @brief Printable source name for logs. "UNKNOWN" for UNKNOWN, COUNT and out-of-range values.
inline const char* source_name(SensorSource source)
{
	switch (source)
	{
	case SensorSource::DHT11_TEMPERATURE: return "DHT11_TEMPERATURE";
	case SensorSource::DHT11_HUMIDITY: return "DHT11_HUMIDITY";
	case SensorSource::SOUND: return "SOUND";
	case SensorSource::LIGHT: return "LIGHT";
	case SensorSource::JOYSTICK: return "JOYSTICK";
	case SensorSource::HALL_EFFECT: return "HALL_EFFECT";
	case SensorSource::BUTTON: return "BUTTON";
	case SensorSource::RELAY: return "RELAY";
	case SensorSource::BUZZER: return "BUZZER";
	case SensorSource::LED_RED: return "LED_RED";
	case SensorSource::LED_GREEN: return "LED_GREEN";
	case SensorSource::LED_BLUE: return "LED_BLUE";
	default: return "UNKNOWN";
	}
}

/// @brief A single sensor measurement or actuator command with metadata.
/// The only type that crosses the adapter boundary into the pipeline. Holds no wire bytes:
/// the adapter decodes a WireMessage into it (and encodes it back for commands).
/// Measurement: source = sensor, value = reading. Command: source = actuator, value = 0/1.
struct DataPacket
{
    uint64_t timestamp_ms = 0; // Stamped by the receiver on arrival; the wire frame has no timestamp
    SensorSource source = SensorSource::UNKNOWN;
    float value = 0.0f;
    ReadingQuality quality = ReadingQuality::GOOD;
    Transport transport = Transport::UNKNOWN;
    PacketKind kind = PacketKind::MEASUREMENT;
};

} // namespace coretypes
