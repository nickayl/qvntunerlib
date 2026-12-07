#pragma once

// The datagram calls the delivery layer and its tests share, under one spelling on every system.
#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace qvn::delivery {

/// @brief Owns one IPv4 datagram socket.
class UdpSocket final {
public:
    /// @brief Opens a socket; `valid` says whether the system gave one.
    UdpSocket() noexcept;

    /// @brief Closes the socket.
    ~UdpSocket();
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    /// @brief Determines whether the socket is open.
    /// @return `true` if the system gave a socket; otherwise, `false`.
    [[nodiscard]] bool valid() const noexcept;

    /// @brief Binds the socket for itself alone.
    /// @param host The IPv4 address in dotted form.
    /// @param port The port, 0 for one the system picks.
    /// @return The port bound, or nothing when the address is malformed or the port is taken.
    [[nodiscard]] std::optional<std::uint16_t> bind(const std::string& host, std::uint16_t port) noexcept;

    /// @brief Waits for one datagram.
    /// @param wait_milliseconds The longest wait.
    /// @param sender Receives the address the datagram came from.
    /// @return The bytes, at most 2048, or nothing when none came in time.
    [[nodiscard]] std::optional<std::vector<std::uint8_t>> receive(int wait_milliseconds, sockaddr_in& sender) noexcept;

    /// @brief Sends one datagram.
    /// @param bytes The bytes to send.
    /// @param receiver The address to send them to.
    /// @return `true` if the system took every byte; otherwise, `false`.
    bool send(std::span<const std::uint8_t> bytes, const sockaddr_in& receiver) noexcept;

    /// @brief Finds the local address datagrams to a peer leave from.
    /// @param peer The peer.
    /// @return The address in dotted form, or nothing when no route reaches the peer.
    [[nodiscard]] static std::optional<std::string> local_address_towards(const sockaddr_in& peer) noexcept;

    /// @brief Writes an IPv4 address and a port as a socket address.
    /// @param host The address in dotted form.
    /// @param port The port.
    /// @return The socket address, or nothing when the address is malformed.
    [[nodiscard]] static std::optional<sockaddr_in> address(const std::string& host, std::uint16_t port) noexcept;

private:
#if defined(_WIN32)
    using Handle = SOCKET;
    static constexpr Handle none = INVALID_SOCKET;
#else
    using Handle = int;
    static constexpr Handle none = -1;
#endif
    Handle handle_ = none;
};

} // namespace qvn::delivery