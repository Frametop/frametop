// Minimal UDP socket for Windows and Linux.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fht {

class UdpSocket {
public:
    UdpSocket();
    ~UdpSocket();
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    // Receiver: listen on all interfaces.
    bool bind(uint16_t port, std::string& error);
    // Sender: fix the destination (host name or IPv4 address).
    bool connect(const std::string& host, uint16_t port, std::string& error);

    // Returns bytes received, 0 on timeout, -1 on error. `from_ipv4` (host byte order) gets the sender's address.
    int recv(void* buf, size_t len, int timeout_ms, uint32_t* from_ipv4 = nullptr);
    bool send(const void* buf, size_t len);
    // Unconnected send to an IPv4 address (host byte order); opens a socket on first use.
    bool send_to(const void* buf, size_t len, uint32_t ipv4, uint16_t port);
    void close();

    // This machine's IPv4 addresses (host byte order), loopback left out.
    static std::vector<uint32_t> local_ipv4();

private:
    intptr_t fd_ = -1;
};

}  // namespace fht
