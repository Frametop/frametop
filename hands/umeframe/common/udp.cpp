#include "common/udp.h"

#include <algorithm>
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
using socklen_t = int;
#define FHT_CLOSE closesocket
using native_socket = SOCKET;
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#define FHT_CLOSE ::close
using native_socket = int;
#endif

namespace fht {
namespace {
native_socket ns(intptr_t fd) { return static_cast<native_socket>(fd); }
}  // namespace

UdpSocket::UdpSocket() {
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
}

UdpSocket::~UdpSocket() {
    close();
#ifdef _WIN32
    WSACleanup();
#endif
}

void UdpSocket::close() {
    if (fd_ >= 0) FHT_CLOSE(ns(fd_));
    fd_ = -1;
}

bool UdpSocket::bind(uint16_t port, std::string& error) {
    close();
    fd_ = static_cast<intptr_t>(::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    if (fd_ < 0) {
        error = "socket() failed";
        return false;
    }
    int yes = 1;
    setsockopt(ns(fd_), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(ns(fd_), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        error = "bind() failed on UDP port " + std::to_string(port) + " (already in use?)";
        close();
        return false;
    }
    return true;
}

bool UdpSocket::connect(const std::string& host, uint16_t port, std::string& error) {
    close();
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) {
        error = "can't resolve " + host;
        return false;
    }
    fd_ = static_cast<intptr_t>(::socket(res->ai_family, res->ai_socktype, res->ai_protocol));
    bool ok = fd_ >= 0 && ::connect(ns(fd_), res->ai_addr, static_cast<socklen_t>(res->ai_addrlen)) == 0;
    freeaddrinfo(res);
    if (!ok) {
        error = "can't open UDP socket to " + host;
        close();
    }
    return ok;
}

int UdpSocket::recv(void* buf, size_t len, int timeout_ms, uint32_t* from_ipv4) {
    if (fd_ < 0) return -1;
#ifdef _WIN32
    WSAPOLLFD p{};
    p.fd = ns(fd_);
    p.events = POLLRDNORM;
    int r = WSAPoll(&p, 1, timeout_ms);
#else
    pollfd p{};
    p.fd = ns(fd_);
    p.events = POLLIN;
    int r = ::poll(&p, 1, timeout_ms);
#endif
    if (r <= 0) return r;
    sockaddr_in from{};
    socklen_t flen = sizeof(from);
    int n = static_cast<int>(::recvfrom(ns(fd_), static_cast<char*>(buf), static_cast<int>(len), 0,
                                        reinterpret_cast<sockaddr*>(&from), &flen));
    if (n >= 0 && from_ipv4) *from_ipv4 = from.sin_family == AF_INET ? ntohl(from.sin_addr.s_addr) : 0;
    return n < 0 ? -1 : n;
}

bool UdpSocket::send_to(const void* buf, size_t len, uint32_t ipv4, uint16_t port) {
    if (fd_ < 0) {
        fd_ = static_cast<intptr_t>(::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
        if (fd_ < 0) return false;
        int yes = 1;  // broadcast addresses allowed (the PC's hello)
        setsockopt(ns(fd_), SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&yes), sizeof(yes));
    }
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    to.sin_addr.s_addr = htonl(ipv4);
    return ::sendto(ns(fd_), static_cast<const char*>(buf), static_cast<int>(len), 0, reinterpret_cast<sockaddr*>(&to),
                    sizeof(to)) == static_cast<int>(len);
}

std::vector<uint32_t> UdpSocket::local_ipv4() {
    std::vector<uint32_t> out;
#ifndef _WIN32
    // The network interfaces themselves: on Linux the host name often resolves only to 127.0.1.1.
    ifaddrs* ifs = nullptr;
    if (getifaddrs(&ifs) == 0) {
        for (ifaddrs* a = ifs; a; a = a->ifa_next) {
            if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || !(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK))
                continue;
            uint32_t ip = ntohl(reinterpret_cast<sockaddr_in*>(a->ifa_addr)->sin_addr.s_addr);
            if ((ip >> 24) != 127 && std::find(out.begin(), out.end(), ip) == out.end()) out.push_back(ip);
        }
        freeifaddrs(ifs);
        if (!out.empty()) return out;
    }
#endif
    UdpSocket init;  // starts Winsock on Windows
    char name[256] = {};
    if (gethostname(name, sizeof(name) - 1) != 0) return out;
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(name, nullptr, &hints, &res) != 0) return out;
    for (addrinfo* a = res; a; a = a->ai_next) {
        uint32_t ip = ntohl(reinterpret_cast<sockaddr_in*>(a->ai_addr)->sin_addr.s_addr);
        if ((ip >> 24) != 127 && std::find(out.begin(), out.end(), ip) == out.end()) out.push_back(ip);
    }
    freeaddrinfo(res);
    return out;
}

bool UdpSocket::send(const void* buf, size_t len) {
    if (fd_ < 0) return false;
    return ::send(ns(fd_), static_cast<const char*>(buf), static_cast<int>(len), 0) ==
           static_cast<int>(len);
}

}  // namespace fht
