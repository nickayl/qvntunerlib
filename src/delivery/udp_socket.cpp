#include "delivery/udp_socket.hpp"

namespace qvn::delivery {

namespace {

constexpr std::size_t largest_datagram = 2048;

#if defined(_WIN32)
// Winsock counts its users: each socket of this file holds one use.
struct Winsock final {
    Winsock() noexcept
    {
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
    }
    ~Winsock() { WSACleanup(); }
};

void close_handle(SOCKET handle) noexcept
{
    closesocket(handle);
}
using Length = int;
#else
void close_handle(int handle) noexcept
{
    close(handle);
}
using Length = socklen_t;
#endif

} // namespace

UdpSocket::UdpSocket() noexcept
{
#if defined(_WIN32)
    static const Winsock winsock;
#endif
    handle_ = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
}

UdpSocket::~UdpSocket()
{
    if (valid()) {
        close_handle(handle_);
    }
}

bool UdpSocket::valid() const noexcept
{
    return handle_ != none;
}

std::optional<std::uint16_t> UdpSocket::bind(const std::string& host, std::uint16_t port) noexcept
{
    const auto local = address(host, port);
    if (!valid() || !local) {
        return std::nullopt;
    }
#if defined(_WIN32)
    // Without it a second process binds the same port and takes the datagrams.
    const BOOL exclusive = TRUE;
    setsockopt(handle_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
#endif
    if (::bind(handle_, reinterpret_cast<const sockaddr*>(&*local), sizeof(*local)) != 0) {
        return std::nullopt;
    }
    sockaddr_in bound{};
    Length length = sizeof(bound);
    if (getsockname(handle_, reinterpret_cast<sockaddr*>(&bound), &length) != 0) {
        return std::nullopt;
    }
    return ntohs(bound.sin_port);
}

std::optional<std::vector<std::uint8_t>> UdpSocket::receive(int wait_milliseconds, sockaddr_in& sender) noexcept
{
    if (!valid()) {
        return std::nullopt;
    }
    fd_set readable;
    FD_ZERO(&readable);
    #if !defined(_WIN32)
    if (handle_ >= FD_SETSIZE) {
        return std::nullopt;
    }
    #endif
    FD_SET(handle_, &readable);
    timeval wait{wait_milliseconds / 1000, (wait_milliseconds % 1000) * 1000};
#if defined(_WIN32)
    const int nfds = 0;
#else
    const int nfds = handle_ + 1;
#endif
    if (select(nfds, &readable, nullptr, nullptr, &wait) <= 0) {
        return std::nullopt;
    }

    std::vector<std::uint8_t> bytes(largest_datagram + 1);
    Length length = sizeof(sender);
    const auto received = recvfrom(handle_, reinterpret_cast<char*>(bytes.data()), static_cast<Length>(bytes.size()), 0,
        reinterpret_cast<sockaddr*>(&sender), &length);
    if (received < 0 || static_cast<std::size_t>(received) > largest_datagram) {
        return std::nullopt;
    }
    bytes.resize(static_cast<std::size_t>(received));
    return bytes;
}

bool UdpSocket::send(std::span<const std::uint8_t> bytes, const sockaddr_in& receiver) noexcept
{
    if (!valid()) {
        return false;
    }
    const auto sent = sendto(handle_, reinterpret_cast<const char*>(bytes.data()), static_cast<Length>(bytes.size()), 0,
        reinterpret_cast<const sockaddr*>(&receiver), sizeof(receiver));
    return sent >= 0 && static_cast<std::size_t>(sent) == bytes.size();
}

std::optional<std::string> UdpSocket::local_address_towards(const sockaddr_in& peer) noexcept
{
    // Connecting a datagram socket sends nothing: it only chooses the route.
    const UdpSocket probe;
    if (!probe.valid() || connect(probe.handle_, reinterpret_cast<const sockaddr*>(&peer), sizeof(peer)) != 0) {
        return std::nullopt;
    }
    sockaddr_in local{};
    Length length = sizeof(local);
    char text[INET_ADDRSTRLEN]{};
    if (getsockname(probe.handle_, reinterpret_cast<sockaddr*>(&local), &length) != 0
        || inet_ntop(AF_INET, &local.sin_addr, text, sizeof(text)) == nullptr) {
        return std::nullopt;
    }
    return std::string(text);
}

std::optional<sockaddr_in> UdpSocket::address(const std::string& host, std::uint16_t port) noexcept
{
    sockaddr_in made{};
    made.sin_family = AF_INET;
    made.sin_port = htons(port);
    if (inet_pton(AF_INET, host.c_str(), &made.sin_addr) != 1) {
        return std::nullopt;
    }
    return made;
}

} // namespace qvn::delivery
