#include "delivery/hdhomerun_discovery_responder.hpp"

#include <utility>

#include "delivery/udp_socket.hpp"

namespace qvn::delivery {

namespace {

constexpr int stop_check_milliseconds = 200;

} // namespace

HdHomeRunDiscoveryResponder::HdHomeRunDiscoveryResponder(HdHomeRunDiscovery codec, std::uint16_t http_port,
    std::shared_ptr<spdlog::logger> logger)
    : codec_(codec), http_port_(http_port), logger_(std::move(logger))
{
}

HdHomeRunDiscoveryResponder::~HdHomeRunDiscoveryResponder()
{
    stop();
}

std::expected<std::uint16_t, FrontendError> HdHomeRunDiscoveryResponder::start(const std::string& host, std::uint16_t port)
{
    if (socket_) {
        return std::unexpected(FrontendError::already_started);
    }
    auto socket = std::make_unique<UdpSocket>();
    const auto bound = socket->bind(host, port);
    if (!bound) {
        logger_->error("HDHomeRun discovery could not bind {}:{}.", host, port);
        return std::unexpected(FrontendError::bind_failed);
    }

    socket_ = std::move(socket);
    answering_ = std::jthread([this](const std::stop_token& stop) { answer_until(stop); });
    logger_->info("HDHomeRun discovery answers on {}:{}.", host, *bound);
    return *bound;
}

void HdHomeRunDiscoveryResponder::stop()
{
    if (!socket_) {
        return;
    }
    answering_.request_stop();
    answering_.join();
    socket_.reset();
    logger_->info("HDHomeRun discovery stopped.");
}

void HdHomeRunDiscoveryResponder::answer_until(const std::stop_token& stop) const
{
    while (!stop.stop_requested()) {
        sockaddr_in client{};
        const auto datagram = socket_->receive(stop_check_milliseconds, client);
        if (!datagram) {
            continue;
        }
        if (!codec_.answers(*datagram)) {
            logger_->trace("A datagram of {} bytes on the discovery port was no request of ours.", datagram->size());
            continue;
        }

        const auto local = UdpSocket::local_address_towards(client);
        const auto reply = local ? codec_.reply("http://" + *local + ":" + std::to_string(http_port_)) : std::nullopt;
        if (!reply || !socket_->send(*reply, client)) {
            logger_->warn("An HDHomeRun discovery request could not be answered.");
            continue;
        }
        logger_->debug("An HDHomeRun client was told the device is at {}:{}.", *local, http_port_);
    }
}

} // namespace qvn::delivery