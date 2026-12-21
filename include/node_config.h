// Sensor and actuator wiring for both boards: which board, pin and link each source uses
// Compiled by both the Pi and the Arduino, so one edit applies to both
// Must stay C++11 for avr-gcc (Arduino)

#pragma once

#include "core/data_packet.h"

namespace configuration {

/// @brief A board a sensor or actuator is wired to.
enum class Board : uint8_t { ARDUINO, RPI };

/// @brief Electrical sensor kind
/// ANALOG_PERCENT: analogRead() 0..1023 scaled to 0..100 %. ARDUINO only (the Pi has no analog-to-digital converter - ADC). 10-bit ADC = 0..1023 (2^10)
/// DIGITAL: 1 = active, 0 = inactive
/// DHT11: one single-wire pin, two logical sources (temperature, humidity).
enum class SensorKind : uint8_t { ANALOG_PERCENT, DIGITAL, DHT11 };

/// @brief One physical sensor.
struct SensorConfig
{
	coretypes::SensorSource source; // ID carried in the SENSOR_DATA payload, e.g. LIGHT
	Board board; // ARDUINO or RPI
	SensorKind kind; 
	uint8_t pin; // PIN or GPIO number
	coretypes::Transport transport; // UART, CAN or direct GPIO read
	uint32_t interval_ms; // time between two readings
	bool active_low; // true = LOW is active
};

/// @brief One logical actuator
struct ActuatorConfig
{
	coretypes::SensorSource source; // ID carried in the GPIO_COMMAND payload, e.g. LED_RED
	Board board; // ARDUINO or RPI
	uint8_t pin; // PIN or GPIO number
	coretypes::Transport transport; // UART, CAN or direct GPIO write on RPi
};



// ------------------ PINOUT CONFIGURATION ------------------
// SensorConfig and ActuatorConfig tables below are the only place where a source is mapped to a board and pin.



// source, board, kind, pin, transport, interval_ms, active_low.
constexpr SensorConfig sensors[] = {
	{ coretypes::SensorSource::LIGHT, Board::ARDUINO, SensorKind::ANALOG_PERCENT, 54, coretypes::Transport::UART, 500, false }, // photoresistor
	//{ coretypes::SensorSource::JOYSTICK, Board::ARDUINO, SensorKind::ANALOG_PERCENT, 55, coretypes::Transport::UART, 500, false }, 
	//{ coretypes::SensorSource::BUTTON, Board::ARDUINO, SensorKind::DIGITAL, 3, coretypes::Transport::CAN, 500, true }, 
	//{ coretypes::SensorSource::DHT11_TEMPERATURE, Board::ARDUINO, SensorKind::DHT11, 22, coretypes::Transport::UART, 2000, false }, 
	//{ coretypes::SensorSource::SOUND, Board::ARDUINO, SensorKind::DIGITAL, 23, coretypes::Transport::UART, 100, true },
};

// source, board, pin, transport.
constexpr ActuatorConfig actuators[] = {
	{ coretypes::SensorSource::LED_RED, Board::ARDUINO, 13, coretypes::Transport::UART }, // on-board LED, no wiring needed
	// { coretypes::SensorSource::RELAY, Board::ARDUINO, 24, coretypes::Transport::UART },
	// { coretypes::SensorSource::BUZZER, Board::ARDUINO, 25, coretypes::Transport::UART },
	// { coretypes::SensorSource::LED_GREEN, Board::ARDUINO, 26, coretypes::Transport::UART },
	// { coretypes::SensorSource::LED_BLUE, Board::ARDUINO, 27, coretypes::Transport::UART },
};



// ------------------ SENSOR READING CONFIGURATION ------------------
// ProcessingConfig table is used by the Pi to assess reading quality and apply filtering and scaling before sending it to the pipeline.



// @brief Processing configuration for one source. 
// It is used by the RPi to assess the quality of a reading and to apply filtering  and scaling before sending it to the pipeline
struct ProcessingConfig
{
	coretypes::SensorSource source;// Sensor this configuration applies to.
	uint8_t window; // Number of recent readings to average (1 = no averaging).
	float gain; // Multiplier applied to the measured value.
	float offset; // Value added after applying gain.
	float minimum; // Minimum acceptable value; outside the range = bad.
	float maximum; // Maximum acceptable value; outside the range = bad.
};

// Columns: source, window, gain, offset, minimum, maximum.
// Limits are what each sensor can report, e.g. 0..100 % for the analog inputs, 0..1 for the button.
constexpr ProcessingConfig processing[] = {
	{ coretypes::SensorSource::LIGHT, 1, 1, 0, 0, 100 },
	{ coretypes::SensorSource::JOYSTICK, 1, 1, 0, 0, 100 },
	{ coretypes::SensorSource::BUTTON, 1, 1, 0, 0, 1 },
	{ coretypes::SensorSource::DHT11_TEMPERATURE, 1, 1, 0, -20, 80 },
	{ coretypes::SensorSource::DHT11_HUMIDITY, 1, 1, 0, 0, 100 }
};



// ------------------ COMMUNICATION SETTINGS ------------------



// Used to get total number of sensors and actuators at compile time
constexpr unsigned sensor_count = sizeof(sensors) / sizeof(sensors[0]); 
constexpr unsigned actuator_count = sizeof(actuators) / sizeof(actuators[0]);

// CAN bus bitrate. Both ends of the CAN link must use the same bitrate.
constexpr uint32_t can_bitrate = 500000;

// Serial communication baud rate. Both ends of the UART link must use the same baud rate.
constexpr int uart_baud = 9600;

// UART and CAN device names on the RPi
constexpr const char* uart_device = "/dev/ttyACM0";
constexpr const char* can_device = "can0";



// ------------------ HELPER FUNCTIONS ------------------



/// @brief Finds the sensor configuration for a given source
/// Used to get the board, pin, sensor type and transport settings for a sensor
/// Returns the matching configuration row
inline const SensorConfig* sensor_for(coretypes::SensorSource source)
{
	/// DHT11 temperature and humidity share the same physical sensor and configuration.
	if (source == coretypes::SensorSource::DHT11_HUMIDITY)
		source = coretypes::SensorSource::DHT11_TEMPERATURE;

	for (unsigned i = 0; i < sensor_count; ++i)
	{
		if (sensors[i].source == source)
			return &sensors[i];
	}
	return 0; // source is not configured
}

/// @brief Finds the actuator configuration for a given source.
/// Returns the matching configuration row
inline const ActuatorConfig* actuator_for(coretypes::SensorSource source)
{
	for (unsigned i = 0; i < actuator_count; ++i)
	{
		if (actuators[i].source == source)
			return &actuators[i];
	}
	return 0; // source is not configured
}

} // namespace configuration
