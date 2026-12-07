#include "delivery/satip_frontend.hpp"
#include "adapters/satip/live555_environment.hpp"
#include "delivery/satip_tuning.hpp"
#include "delivery/udp_socket.hpp"

#include <BasicUsageEnvironment.hh>
#include <GroupsockHelper.hh>
#include <liveMedia.hh>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <format>
#include <limits>
#include <memory>
#include <string_view>
#include <spdlog/spdlog.h>

namespace qvn::delivery {
namespace {

using namespace std::chrono_literals;
constexpr std::size_t packet_size = 188;
constexpr std::size_t frame_size = 7 * packet_size;

class TransportSource final : public FramedSource {
public:
    TransportSource(UsageEnvironment& environment, std::unique_ptr<application::ChannelStream> stream, SatIpPids pids)
        : FramedSource(environment), stream_(std::move(stream)), pids_(std::move(pids)) {}
    ~TransportSource() override { envir().taskScheduler().unscheduleDelayedTask(nextTask()); }

private:
    void doGetNextFrame() override { deliver(); }

    static void scheduled(void* data)
    {
        auto& self = *static_cast<TransportSource*>(data);
        self.nextTask() = nullptr;
        self.deliver();
    }

    void deliver()
    {
        if (!stream_) {
            handleClosure();
            return;
        }
        if (offset_ == kept_.size()) {
            kept_.clear();
            offset_ = 0;
            auto bytes = stream_->read(0ms);
            if (!bytes && bytes.error() != application::StreamEnd::idle) {
                stream_.reset();
                handleClosure();
                return;
            }
            if (bytes) {
                for (std::size_t at = 0; at + packet_size <= bytes->size(); at += packet_size) {
                    const auto packet = std::span<const std::uint8_t, packet_size>(bytes->data() + at, packet_size);
                    if (pids_.keeps(packet)) {
                        kept_.insert(kept_.end(), packet.begin(), packet.end());
                    }
                }
            }
        }
        const auto length = (std::min)({kept_.size() - offset_, frame_size, static_cast<std::size_t>(fMaxSize)}) / packet_size * packet_size;
        if (length == 0) {
            nextTask() = envir().taskScheduler().scheduleDelayedTask(5000, scheduled, this);
            return;
        }
        std::memcpy(fTo, kept_.data() + offset_, length);
        offset_ += length;
        fFrameSize = static_cast<unsigned>(length);
        fNumTruncatedBytes = 0;
        gettimeofday(&fPresentationTime, nullptr);
        afterGetting(this);
    }

    std::unique_ptr<application::ChannelStream> stream_;
    SatIpPids pids_;
    std::vector<std::uint8_t> kept_;
    std::size_t offset_ = 0;
};

class TransportSubsession final : public OnDemandServerMediaSubsession {
public:
    TransportSubsession(UsageEnvironment& environment, application::MultiplexView view, SatIpPids pids,
        const application::SignalReadings& signal)
        : OnDemandServerMediaSubsession(environment, False), view_(std::move(view)), pids_(std::move(pids)), signal_(signal) {}
    ~TransportSubsession() override { cancel_announcement(); }

private:
    FramedSource* createNewStreamSource(unsigned session_id, unsigned& bitrate) override
    {
        bitrate = 30'000;
        return new TransportSource(envir(), session_id == 0 ? nullptr : std::move(view_.stream), pids_);
    }

    RTPSink* createNewRTPSink(Groupsock* groupsock, unsigned char, FramedSource*) override
    {
        return SimpleRTPSink::createNew(envir(), groupsock, 33, 90'000, "video", "MP2T", 1, True, False);
    }

    void startStream(unsigned id, void* token, int tcp, TaskFunc* rr, void* rr_data, unsigned short& sequence,
        unsigned& timestamp, ServerRequestAlternativeByteHandler* alternative, void* alternative_data) override
    {
        OnDemandServerMediaSubsession::startStream(id, token, tcp, rr, rr_data, sequence, timestamp, alternative, alternative_data);
        cancel_announcement();
        token_ = token;
        announce();
    }

    Boolean deleteStream(unsigned id, void*& token) override
    {
        cancel_announcement();
        return OnDemandServerMediaSubsession::deleteStream(id, token);
    }

    void cancel_announcement()
    {
        envir().taskScheduler().unscheduleDelayedTask(announcement_);
        token_ = nullptr;
    }

    static void scheduled(void* data)
    {
        auto& self = *static_cast<TransportSubsession*>(data);
        self.announcement_ = nullptr;
        self.announce();
    }

    void announce()
    {
        if (!token_) {
            return;
        }
        RTPSink* sink = nullptr;
        RTCPInstance* rtcp = nullptr;
        getRTPSinkandRTCP(token_, sink, rtcp);
        if (!rtcp) {
            return;
        }
        const auto reading = signal_.read(view_.tuner);
        const auto scale = [](const std::optional<application::SignalMeasure>& measure, unsigned maximum) {
            if (!measure) {
                return 0u;
            }
            if (measure->unit == application::SignalUnit::percent) {
                return static_cast<unsigned>(std::clamp(measure->value, 0LL, 100LL)) * maximum / 100u;
            }
            if (measure->unit == application::SignalUnit::counter) {
                return static_cast<unsigned>(std::clamp(measure->value, 0LL, static_cast<long long>(maximum)));
            }
            return 0u;
        };
        const auto strength = reading ? scale(reading->strength, 255) : 0u;
        const auto quality = reading ? scale(reading->quality, 15) : 0u;
        const auto text = std::format("ver=1.2;tuner={},{},{},{},", view_.tuner + 1, strength, !reading || reading->locked ? 1 : 0, quality);
        // LIVE555 truncates APP names; SES1 needs all four bytes.
        if (!sink || !rtcp->RTCPgs()) {
            return;
        }
        const auto ssrc = sink->SSRC();
        const auto length = 3 + (text.size() + 3) / 4;
        std::vector<std::uint8_t> packet{0x80, 204, static_cast<std::uint8_t>(length >> 8), static_cast<std::uint8_t>(length & 255),
            static_cast<std::uint8_t>(ssrc >> 24), static_cast<std::uint8_t>(ssrc >> 16),
            static_cast<std::uint8_t>(ssrc >> 8), static_cast<std::uint8_t>(ssrc), 'S', 'E', 'S', '1',
            0, 0, static_cast<std::uint8_t>(text.size() >> 8), static_cast<std::uint8_t>(text.size() & 255)};
        packet.insert(packet.end(), text.begin(), text.end());
        packet.resize((length + 1) * 4);
        static_cast<void>(rtcp->RTCPgs()->output(envir(), packet.data(), static_cast<unsigned>(packet.size())));
        announcement_ = envir().taskScheduler().scheduleDelayedTask(500'000, scheduled, this);
    }

    application::MultiplexView view_;
    SatIpPids pids_;
    const application::SignalReadings& signal_;
    TaskToken announcement_ = nullptr;
    void* token_ = nullptr;
};

[[nodiscard]] std::optional<std::string_view> tuning_query(std::string_view request)
{
    const auto line = request.substr(0, request.find("\r\n"));
    constexpr std::string_view prefix = "SETUP rtsp://";
    constexpr std::string_view suffix = " RTSP/1.0";
    if (!line.starts_with(prefix) || !line.ends_with(suffix) || line.size() > 2048) {
        return std::nullopt;
    }
    const auto question = line.find('?');
    if (question == line.npos || question + 1 >= line.size() - suffix.size()) {
        return std::nullopt;
    }
    return line.substr(question + 1, line.size() - suffix.size() - question - 1);
}

[[nodiscard]] bool unicast_transport(std::string_view request)
{
    while (!request.empty()) {
        const auto end = request.find("\r\n");
        const auto line = request.substr(0, end);
        if (line.size() > 1024) {
            return false;
        }
        std::string lower(line);
        std::ranges::transform(lower, lower.begin(), [](unsigned char value) {
            return static_cast<char>(value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value);
        });
        if (lower.starts_with("transport:")) {
            return lower.find("rtp/avp;") != lower.npos && lower.find(";unicast;") != lower.npos &&
                lower.find("client_port=") != lower.npos && lower.find("destination=") == lower.npos &&
                lower.find("multicast") == lower.npos && lower.find("interleaved") == lower.npos;
        }
        if (end == request.npos) {
            break;
        }
        request.remove_prefix(end + 2);
    }
    return false;
}

struct SessionState {
    application::MultiplexStreams& streams;
    const application::SignalReadings& signal;
    spdlog::logger& logger;
    unsigned sessions = 0;
};

class SatIpServer final : public RTSPServer {
public:
    SatIpServer(UsageEnvironment& environment, int socket, Port port, application::MultiplexStreams& streams,
        const application::SignalReadings& signal, spdlog::logger& logger)
        : RTSPServer(environment, socket, -1, port, nullptr, 30), state_(std::make_shared<SessionState>(SessionState{streams, signal, logger}))
    {
        disableStreamingRTPOverTCP();
    }

private:
    class Connection final : public RTSPClientConnection {
    public:
        Connection(SatIpServer& server, int socket, const sockaddr_storage& address) : RTSPClientConnection(server, socket, address) {}
        void stream_id(unsigned id)
        {
            std::string response(reinterpret_cast<const char*>(fResponseBuffer));
            if (!response.starts_with("RTSP/1.0 200 ")) {
                return;
            }
            const auto ending = response.find("\r\n\r\n");
            if (ending == response.npos) {
                return;
            }
            response.insert(ending + 2, std::format("com.ses.streamID: {}\r\n", id));
            if (response.size() < sizeof(fResponseBuffer)) {
                std::memcpy(fResponseBuffer, response.c_str(), response.size() + 1);
            }
        }
    };

    class Session final : public RTSPClientSession {
    public:
        Session(SatIpServer& server, unsigned id, std::shared_ptr<SessionState> state)
            : RTSPClientSession(server, id), state_(std::move(state)) { ++state_->sessions; }
        ~Session() override
        {
            if (media_) {
                fOurServer.removeServerMediaSession(media_);
            }
            --state_->sessions;
        }

    private:
        void handleCmd_SETUP(RTSPClientConnection* connection, char const*, char const*, char const* request) override
        {
            if (media_) {
                setRTSPResponse(connection, "455 Method Not Valid in This State");
                return;
            }
            if (state_->sessions > 64) {
                setRTSPResponse(connection, "503 Service Unavailable");
                return;
            }
            if (!unicast_transport(request)) {
                setRTSPResponse(connection, "461 Unsupported Transport");
                return;
            }
            const auto query = tuning_query(request);
            auto tuning = query ? SatIpTuning::read(*query) : std::nullopt;
            if (!tuning) {
                setRTSPResponse(connection, "400 Bad Request");
                return;
            }
            std::expected<application::MultiplexView, application::ChannelOpenError> view = std::unexpected(application::ChannelOpenError::failed);
            try {
                view = state_->streams.open_multiplex(*tuning->multiplex);
            } catch (...) {
                SPDLOG_LOGGER_ERROR(&state_->logger, "SAT>IP viewer creation failed.");
            }
            if (!view) {
                SPDLOG_LOGGER_DEBUG(&state_->logger, "SAT>IP viewer refused: {}.", application::code_of(view.error()));
                setRTSPResponse(connection, view.error() == application::ChannelOpenError::tuner_busy
                    ? "503 Service Unavailable" : "404 Not Found");
                return;
            }
            const auto name = std::format("stream={}", fOurSessionId);
            media_ = ServerMediaSession::createNew(envir(), name.c_str(), "SAT>IP", "Quven tuner");
            media_->addSubsession(new TransportSubsession(envir(), std::move(*view), std::move(tuning->pids), state_->signal));
            fOurServer.addServerMediaSession(media_);
            RTSPClientSession::handleCmd_SETUP(connection, "", name.c_str(), request);
            static_cast<Connection*>(connection)->stream_id(fOurSessionId);
        }

        std::shared_ptr<SessionState> state_;
        ServerMediaSession* media_ = nullptr;
    };

    ClientConnection* createNewClientConnection(int socket, const sockaddr_storage& address) override
    {
        return new Connection(*this, socket, address);
    }

    ClientSession* createNewClientSession(u_int32_t id) override
    {
        return new Session(*this, id, state_);
    }

    std::shared_ptr<SessionState> state_;
};

[[nodiscard]] int bind_socket(UsageEnvironment& environment, const std::string& host, Port& port)
{
    const auto address = UdpSocket::address(host, ntohs(port.num()));
    if (!address) {
        return -1;
    }
    const auto handle = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#if defined(_WIN32)
    if (handle == INVALID_SOCKET || handle > static_cast<SOCKET>((std::numeric_limits<int>::max)())) {
        if (handle != INVALID_SOCKET) {
            closesocket(handle);
        }
        return -1;
    }
    const BOOL exclusive = TRUE;
    setsockopt(handle, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
#else
    if (handle < 0) {
        return -1;
    }
#endif
    const int socket = static_cast<int>(handle);
    if (::bind(handle, reinterpret_cast<const sockaddr*>(&*address), sizeof(*address)) != 0 ||
        !makeSocketNonBlocking(socket) || !increaseSendBufferTo(environment, socket, 50 * 1024) || ::listen(handle, 20) != 0 ||
        !getSourcePort(environment, socket, AF_INET, port)) {
        closeSocket(handle);
        return -1;
    }
    return socket;
}

} // namespace

class SatIpFrontend::Runtime final {
public:
    Runtime(application::MultiplexStreams& streams, const application::SignalReadings& signal, spdlog::logger& logger)
        : streams_(streams), signal_(signal), logger_(logger) {}
    ~Runtime()
    {
        worker_.request_stop();
        if (worker_.joinable()) {
            worker_.join();
        }
        // Join the scheduler before closing its media.
    }

    std::optional<std::uint16_t> start(const std::string& host, std::uint16_t requested)
    {
        Port port(requested);
        const int socket = bind_socket(runtime_.environment(), host, port);
        if (socket < 0) {
            return std::nullopt;
        }
        server_.reset(new SatIpServer(runtime_.environment(), socket, port, streams_, signal_, logger_));
        worker_ = std::jthread([this](std::stop_token stop) {
            while (!stop.stop_requested()) {
                EventLoopWatchVariable watch{0};
                runtime_.scheduler().scheduleDelayedTask(10'000, [](void* data) { *static_cast<EventLoopWatchVariable*>(data) = 1; }, &watch);
                runtime_.scheduler().doEventLoop(&watch);
            }
        });
        return ntohs(port.num());
    }

private:
    UdpSocket winsock_;
    application::MultiplexStreams& streams_;
    const application::SignalReadings& signal_;
    spdlog::logger& logger_;
    adapters::Live555Environment runtime_;
    adapters::MediumOwner<SatIpServer> server_;
    std::jthread worker_;
};

SatIpFrontend::SatIpFrontend(application::MultiplexStreams& streams, const application::SignalReadings& signal, std::shared_ptr<spdlog::logger> logger)
    : DeliveryFrontend(std::move(logger)), streams_(streams), signal_(signal) {}

SatIpFrontend::~SatIpFrontend() { stop(); }

std::expected<std::uint16_t, FrontendError> SatIpFrontend::bind(const std::string& host, std::uint16_t port)
{
    auto runtime = std::make_unique<Runtime>(streams_, signal_, log());
    const auto bound = runtime->start(host, port);
    if (!bound) {
        return std::unexpected(FrontendError::bind_failed);
    }
    runtime_ = std::move(runtime);
    return *bound;
}

void SatIpFrontend::shutdown() { runtime_.reset(); }

} // namespace qvn::delivery
