#include "rpi/hal/uart_port.h"

#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <poll.h>
#include <cstring>
#include <iostream>
#include <cerrno>

namespace {

// @brief Convert a baud rate to the POSIX constant required by termios.
speed_t to_speed(int baud)
{
    switch (baud)
    {
    case 9600: return B9600;
    case 19200: return B19200;
    case 38400: return B38400;
    case 57600: return B57600;
    case 115200: return B115200;
	// Default or faulty = 0 = unsupported = hang up.
    default: return 0;
    }
}

}

namespace rpi::serial {

using coretypes::Error;
using coretypes::Result;

UartPort::~UartPort() { close(); }

UartPort::UartPort(UartPort&& other) noexcept : fd(other.fd)
{
    // Leave the moved-from object empty.
    other.fd = -1;
}

UartPort& UartPort::operator=(UartPort&& other) noexcept
{
    // Self-assignment check first, otherwise close() would destroy the file descriptor we are adopting.
    if (this != &other)
    {
        // Close the current descriptor before taking ownership.
        close();
        fd = other.fd;
        other.fd = -1; // -1 = invalid fd
    }
    return *this;
}

Result<bool, Error> UartPort::open(const std::string& device, int baud_rate)
{
    // Calling open() twice must not leak the first fd.
    close();

    // Check the arguments before touching the device, so a bad call leaves nothing half-open.
    const speed_t speed = to_speed(baud_rate);
    if (device.empty() || speed == 0)
        return Result<bool, Error>::err(Error::INVALID_ARGUMENT);

    // Open the device in non-blocking mode.
	// O_RDWR = read/write
	// O_NOCTTY = don't make this the controlling terminal (otherwise signals on the serial line could kill the process)
	// O_NONBLOCK = don't block on read() (we'll use poll() to wait for data, they provide the timeout)
    // O_CLOEXEC = the fd is not inherited by child processes
    fd = ::open(device.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
    {
        std::cerr << "Cannot open " << device << ": " << strerror(errno) << "\n";
        return Result<bool, Error>::err(Error::IO);
    }

    // Start from the current terminal settings.
    struct termios tty{};

	if (tcgetattr(fd, &tty) != 0) // Get the current terminal attributes for the file descriptor.
    {
        std::cerr << "tcgetattr failed: " << strerror(errno) << "\n";
        close();
        return Result<bool, Error>::err(Error::IO);
    }

    // Apply the same baud rate to input and output.
    cfsetispeed(&tty, speed); // RX
	cfsetospeed(&tty, speed); // TX

    // Configure the control flags

    tty.c_cflag = (tty.c_cflag & ~CSIZE) | CS8; // Clear the size field, then set 8 data bits.

    tty.c_cflag |= CLOCAL | CREAD; // Ignore modem control lines, enable the receiver.
    tty.c_cflag &= ~(PARENB | PARODD); // No parity, the protocol CRC covers integrity.
    tty.c_cflag &= ~CSTOPB; // One stop bit.
    tty.c_cflag &= ~CRTSCTS; // No hardware flow control, only TX/RX/GND are wired.

    tty.c_iflag &= ~(IXON | IXOFF | IXANY); // No software flow control, 0x11/0x13 must pass as data.
    // No input translation: CR/NL rewriting or the 8th bit being stripped would mangle binary payloads.
    tty.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL);

    tty.c_lflag = 0; // Raw mode: no canonical line buffering, no echo, no signal chars.
    tty.c_oflag = 0; // No output post-processing.

    // Reads stay non-blocking and poll() handles waiting.
    // VMIN 0 / VTIME 0 = return immediately with whatever is buffered.
    tty.c_cc[VMIN] = 0;
    tty.c_cc[VTIME] = 0;

	// Apply the settings to the serial port.

    // TCSANOW applies the settings immediately instead of draining pending output first.
    if (tcsetattr(fd, TCSANOW, &tty) != 0)
    {
        std::cerr << "tcsetattr failed: " << strerror(errno) << "\n";
        close();
        return Result<bool, Error>::err(Error::IO);
    }

    // Drop any stale bytes buffered by the driver.
    // Leftovers from a previous session would be read as the head of the first frame.
    tcflush(fd, TCIOFLUSH);

    std::cout << "Opened " << device << " @ " << baud_rate << " baud\n";
    return Result<bool, Error>::ok(true);
}

void UartPort::close()
{
    if (fd >= 0)
    {
        ::close(fd);
        fd = -1;
    }
}

Result<size_t, Error> UartPort::write(const uint8_t* data, size_t length)
{
	if (fd < 0)
		return Result<size_t, Error>::err(Error::CLOSED);
	if (!data)
		return Result<size_t, Error>::err(Error::INVALID_ARGUMENT);

	// write() is non-blocking, so it may return before all bytes are sent
	// The caller is responsible for retrying until the whole frame is sent.
	const ssize_t count = ::write(fd, data, length);
	if (count >= 0)
		return Result<size_t, Error>::ok(static_cast<size_t>(count));

	// EAGAIN = the tty output buffer is full: nothing sent yet, the caller retries.
	if (errno == EAGAIN || errno == EWOULDBLOCK)
		return Result<size_t, Error>::ok(0);
	return Result<size_t, Error>::err(Error::IO);
}

Result<size_t, Error> UartPort::read(uint8_t* buffer, size_t max_length, int timeout_ms)
{
	if (fd < 0)
		return Result<size_t, Error>::err(Error::CLOSED);
	// max_length 0 would make read() return 0 bytes, which would look like a timeout.
	// A negative timeout makes poll() wait forever, which the no-blocking-read rule forbids.
	if (!buffer || max_length == 0 || timeout_ms < 0)
		return Result<size_t, Error>::err(Error::INVALID_ARGUMENT);

	// Wait for input or until the timeout expires.
	// poll() is what makes this a bounded read: the fd itself is non-blocking,
	// so without this the call would just spin returning nothing.
	struct pollfd pfd{};
	pfd.fd = fd;
	pfd.events = POLLIN;

	int ret = poll(&pfd, 1, timeout_ms);
	if (ret < 0)
		return Result<size_t, Error>::err(Error::IO);
	if (ret == 0)
		return Result<size_t, Error>::err(Error::TIMEOUT);

	// An unplugged USB adapter wakes poll() with POLLHUP/POLLERR, not POLLIN.
	// Report an error instead of an endless stream of empty reads.
	if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0)
		return Result<size_t, Error>::err(Error::IO);

	// Data is ready, so this read returns at once. 
	// It may still be a partial frame: reassembly is the caller's job (see write() above).
	const ssize_t count = ::read(fd, buffer, max_length);
	if (count > 0)
		return Result<size_t, Error>::ok(static_cast<size_t>(count));

	// EAGAIN after poll() (spurious wakeup) or 0 bytes means no data yet: a timeout, not an error.
	if (count == 0 || errno == EAGAIN || errno == EWOULDBLOCK)
		return Result<size_t, Error>::err(Error::TIMEOUT);
	return Result<size_t, Error>::err(Error::IO);
}

bool UartPort::is_open() const { return fd >= 0; }

}
