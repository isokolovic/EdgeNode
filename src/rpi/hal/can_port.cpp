#include "rpi/hal/can_port.h"

#include <sys/socket.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <unistd.h>
#include <poll.h>
#include <cstring>
#include <iostream>

#include <linux/can.h>
#include <linux/can/raw.h>

#include "edge_protocol_core.h"

namespace rpi::serial {

CanPort::~CanPort() { close(); }

// Move constructor
// noexcept because it only copies plain integers - nothing here can throw.
CanPort::CanPort(CanPort&& other) noexcept 
	: fd(other.fd), tx_can_id(other.tx_can_id), rx_can_id(other.rx_can_id), link_bitrate(other.link_bitrate)
{
	// Leave the moved-from object empty.
	other.fd = -1;
}

CanPort& CanPort::operator=(CanPort&& other) noexcept
{
	// Self-assignment check first, otherwise close() would destroy the socket we are adopting.
	if (this != &other)
	{
		// Close the current socket before taking ownership.
		close();

		fd = other.fd;
		tx_can_id = other.tx_can_id;
		rx_can_id = other.rx_can_id;
		link_bitrate = other.link_bitrate;

		other.fd = -1; // -1 = invalid socket
	}
	return *this;
}

bool CanPort::open(const std::string& device, int bitrate)
{	
	// PF_CAN/SOCK_RAW/CAN_RAW = one socket that sends and receives whole CAN frames.
	// No framing code needed here: the MCP2515 and its kernel driver already deliver complete frames
	fd = ::socket(PF_CAN, SOCK_RAW, CAN_RAW);
	if (fd < 0)
	{
		std::cerr << "Cannot open CAN socket for " << device << ": " << strerror(errno) << "\n";
		return false;
	}

	// A CAN socket binds to an interface index, not a name, so look up "can0" -> index first.
	struct ifreq ifr{};
	std::strncpy(ifr.ifr_name, device.c_str(), IFNAMSIZ - 1); 

	if (ioctl(fd, SIOCGIFINDEX, &ifr) < 0)
	{
		std::cerr << "CAN interface " << device << " not found: " << strerror(errno) << "\n";
		close();
		return false;
	}

	struct sockaddr_can addr{};
	addr.can_family = AF_CAN;
	addr.can_ifindex = ifr.ifr_ifindex;

	if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0)
	{
		std::cerr << "Cannot bind " << device << ": " << strerror(errno) << "\n";
		close();
		return false;
	}

	// The bitrate is a property of the network link, not of the socket, so it cannot
	// be applied from here. It is recorded and logged so a mismatch with the value
	// the operator configured via "ip link" is visible.


	// Bitrate is set on the network link not on this socket, so open() cannot apply it. 
	// It is only stored and logged here, so if the operator forgot to set it or set the wrong value, 
	// that shows up in the log.
	link_bitrate = bitrate;

	std::cout << "Opened " << device << " @ " << bitrate << " bit/s (link bitrate set externally)\n";
	return true;
}

void CanPort::close()
{
	if (fd >= 0)
	{
		::close(fd);
		fd = -1;
	}
}

bool CanPort::set_tx_id(uint16_t id)
{
	// Standard CAN id is 11 bits. Reject anything using bits outside that range.
	if ((id & ~protocol::id_mask) != 0)
		return false;

	tx_can_id = id;
	return true;
}

int CanPort::write(const uint8_t* data, int length)
{
	// Guard the closed/null/oversized cases. CAN_MAX_DLEN (8) is the largest data field a frame can carry.
	if (fd < 0 || !data || length < 0 || length > CAN_MAX_DLEN)
		return -1;

	struct can_frame frame{};
	frame.can_id = tx_can_id;
	frame.can_dlc = static_cast<uint8_t>(length);
	std::memcpy(frame.data, data, static_cast<size_t>(length));

	// write() on a CAN socket sends the whole frame or fails - there is no partial
	// send to retry here like there is on a UART fd.
	ssize_t written = ::write(fd, &frame, sizeof(frame));
	if (written != static_cast<ssize_t>(sizeof(frame)))
		return -1;

	return length;
}

int CanPort::read(uint8_t* buffer, int max_length, int timeout_ms)
{
	if (fd < 0 || !buffer || max_length < 0)
		return -1;

	// poll() waits for a frame to arrive or the timeout to run out, same purpose
	// as on UartPort::read() - without it we could block forever on a silent bus.
	struct pollfd pfd{};
	pfd.fd = fd;
	pfd.events = POLLIN;

	int ret = poll(&pfd, 1, timeout_ms);
	if (ret < 0)
		return -1; // Error.
	if (ret == 0)
		return 0; // Timeout, distinct from an error so the caller can retry.

	struct can_frame frame{};
	ssize_t got = ::read(fd, &frame, sizeof(frame));
	if (got != static_cast<ssize_t>(sizeof(frame)))
		return -1;

	// The kernel also delivers bus-error notifications and remote-request frames through this same socket. 
	// Neither carries sensor data, reject both.
	if (frame.can_id & (CAN_ERR_FLAG | CAN_RTR_FLAG))
		return -1;

	if (static_cast<int>(frame.can_dlc) > max_length)
		return -1; // Caller's buffer cannot hold the frame; dropping it silently would hide the bug.

	rx_can_id = static_cast<uint16_t>(frame.can_id & protocol::id_mask);
	std::memcpy(buffer, frame.data, frame.can_dlc);

	return frame.can_dlc;
}

bool CanPort::is_open() const { return fd >= 0; }

}
