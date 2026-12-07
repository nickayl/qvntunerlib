#include "adapters/satip/satip_session.hpp"
#include "adapters/satip/live555_environment.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <optional>
#include <string_view>
#include <utility>

#include <BasicUsageEnvironment.hh>
#include <liveMedia.hh>
#include <spdlog/spdlog.h>

#include "adapters/packetinput/packet_batch.hpp"
#include "adapters/satip/satip_query.hpp"
#include "adapters/satip/satip_signal.hpp"

namespace qvn::adapters {

namespace {

using application::TunerError;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

/// @brief Holds a configured RTSP origin and constructs its setup URI.
class SatIpEndpoint final {
public:
    [[nodiscard]] static std::optional<SatIpEndpoint> from(std::string_view source)
    {
        constexpr std::string_view scheme = "rtsp://";
        if (source.starts_with(scheme)) {
            source.remove_prefix(scheme.size());
        }
        if (source.ends_with('/')) {
            source.remove_suffix(1);
        }
        if (source.empty() || source.size() > 255 || !std::ranges::all_of(source, [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    c == '.' || c == '-' || c == ':' || c == '[' || c == ']';
            })) {
            return std::nullopt;
        }
        return SatIpEndpoint(std::string(scheme) + std::string(source) + "/");
    }

    [[nodiscard]] const std::string& root() const noexcept { return root_; }
    [[nodiscard]] std::string setup(std::string_view query) const { return root_ + "?" + std::string(query); }

private:
    explicit SatIpEndpoint(std::string root) : root_(std::move(root)) {}
    std::string root_;
};

/// @brief Extends LIVE555's client with the exact SAT>IP setup and OPTIONS targets.
class SatIpClient final : public RTSPClient {
public:
    SatIpClient(UsageEnvironment& environment, std::string origin, std::string setup)
        : RTSPClient(environment, setup.c_str(), 0, "qvntuner", 0, -1), origin_(std::move(origin)), setup_(std::move(setup)) {}

    void reset_response() { response_.reset(); }
    [[nodiscard]] std::optional<int> response() const noexcept { return response_; }
    static void answered(RTSPClient* client, int code, char* text)
    {
        static_cast<SatIpClient*>(client)->response_ = code;
        delete[] text;
    }

protected:
    Boolean setRequestFields(RequestRecord* request, char*& url, Boolean& allocated,
        char const*& protocol, char*& headers, Boolean& headers_allocated) override
    {
        if (!RTSPClient::setRequestFields(request, url, allocated, protocol, headers, headers_allocated)) {
            return False;
        }
        const std::string_view method(request->commandName());
        if (method == "SETUP" || method == "OPTIONS") {
            if (allocated) {
                delete[] url;
            }
            url = strDup(method == "SETUP" ? setup_.c_str() : origin_.c_str());
            allocated = True;
        }
        return True;
    }

private:
    std::string origin_;
    std::string setup_;
    std::optional<int> response_;
};

constexpr auto ts_description = "v=0\r\n"
    "o=- 0 0 IN IP4 127.0.0.1\r\n"
    "s=SAT>IP\r\n"
    "t=0 0\r\n"
    "a=control:*\r\n"
    "m=video 0 RTP/AVP 33\r\n"
    "c=IN IP4 0.0.0.0\r\n"
    "a=rtpmap:33 MP2T/90000\r\n";

[[nodiscard]] TunerError refused(int code)
{
    if (code == 503 || code == 453) {
        return TunerError::busy;
    }
    return code < 0 || code == 454 ? TunerError::gone : TunerError::failed;
}

} // namespace

/// @brief Owns the client, media session and single-threaded LIVE555 event scheduler.
class SatIpSession::Connection final {
public:
    Connection(const SatIpEndpoint& endpoint, const std::string& url)
    {
        client_.reset(new SatIpClient(runtime_.environment(), endpoint.root(), url));
    }

    ~Connection()
    {
        if (source_) {
            source_->stopGettingFrames();
        }
        if (setup_ && session_) {
            client_->reset_response();
            client_->sendTeardownCommand(*session_, SatIpClient::answered);
            static_cast<void>(wait_response(Clock::now() + 500ms));
        }
        // Medium owners are destroyed before the environment.
    }

    [[nodiscard]] bool probe()
    {
        client_->reset_response();
        client_->sendOptionsCommand(SatIpClient::answered);
        return wait_response(Clock::now() + 1s).has_value();
    }

    [[nodiscard]] std::expected<void, TunerError> start(Clock::time_point deadline)
    {
        session_.reset(MediaSession::createNew(runtime_.environment(), ts_description));
        if (!session_ || !session_->hasSubsessions()) {
            return std::unexpected(TunerError::failed);
        }
        MediaSubsessionIterator entries(*session_);
        const auto subsystem = entries.next();
        if (!subsystem || !subsystem->initiate() || !subsystem->rtpSource() || !subsystem->rtcpInstance()) {
            return std::unexpected(TunerError::failed);
        }
        subsystem->rtpSource()->enableRTCPReports() = False;
        subsystem->rtcpInstance()->setAppHandler(announcement, this);
        subsystem->rtcpInstance()->setByeHandler(closed, this, False);
        source_ = subsystem->readSource();
        if (!source_) {
            return std::unexpected(TunerError::failed);
        }
        client_->reset_response();
        client_->sendSetupCommand(*subsystem, SatIpClient::answered, False, False);
        if (const auto setup = wait_response(deadline); !setup) {
            return setup;
        }
        setup_ = true;
        if (std::string_view(client_->url()).find("/stream=") == std::string_view::npos) {
            return std::unexpected(TunerError::failed);
        }

        client_->reset_response();
        client_->sendPlayCommand(*session_, SatIpClient::answered);
        if (const auto play = wait_response(deadline); !play) {
            return play;
        }
        playing_ = true;
        const auto interval = (std::max)(1u, client_->sessionTimeoutParameter() / 2);
        keepalive_ = std::chrono::seconds(interval);
        next_keepalive_ = Clock::now() + keepalive_;

        request_frame();
        while (Clock::now() < deadline && !ended_) {
            pump(5ms);
            if (last_signal_ && last_signal_->locked) {
                return {};
            }
            if (frame_ready_) {
                frame_ready_ = false;
                request_frame();
            }
        }
        return std::unexpected(ended_ ? TunerError::gone : TunerError::no_signal);
    }

    [[nodiscard]] std::span<const std::uint8_t> packets()
    {
        if (!playing_ || ended_) {
            return {};
        }
        if (!frame_ready_) {
            request_frame();
            pump(5ms);
        }
        if (!frame_ready_) {
            return {};
        }
        frame_ready_ = false;
        return std::span(buffer_).first(frame_size_);
    }

    [[nodiscard]] std::expected<application::SignalReading, TunerError> signal()
    {
        if (!playing_ || ended_) {
            return std::unexpected(TunerError::gone);
        }
        const auto now = Clock::now();
        if (now >= next_keepalive_) {
            client_->reset_response();
            client_->sendOptionsCommand(SatIpClient::answered);
            if (const auto kept = wait_response(now + 1s); !kept) {
                ended_ = true;
                return std::unexpected(kept.error());
            }
            next_keepalive_ = Clock::now() + keepalive_;
        }
        if (!last_signal_ || Clock::now() - signal_at_ > 3s) {
            return std::unexpected(TunerError::gone);
        }
        return *last_signal_;
    }

private:
    [[nodiscard]] std::expected<void, TunerError> wait_response(Clock::time_point deadline)
    {
        while (!client_->response() && Clock::now() < deadline) {
            pump(5ms);
        }
        const auto response = client_->response();
        if (!response) {
            return std::unexpected(TunerError::gone);
        }
        return *response == 0 ? std::expected<void, TunerError>{} : std::unexpected(refused(*response));
    }

    static void wake(void* value)
    {
        *static_cast<EventLoopWatchVariable*>(value) = 1;
    }

    void pump(std::chrono::milliseconds duration)
    {
        EventLoopWatchVariable watch{0};
        runtime_.scheduler().scheduleDelayedTask(std::chrono::duration_cast<std::chrono::microseconds>(duration).count(), wake, &watch);
        runtime_.scheduler().doEventLoop(&watch);
    }

    void request_frame()
    {
        if (!source_->isCurrentlyAwaitingData() && !ended_) {
            source_->getNextFrame(buffer_.data(), static_cast<unsigned>(buffer_.size()), frame, this, closed, this);
        }
    }

    static void frame(void* value, unsigned size, unsigned truncated, timeval, unsigned)
    {
        auto& self = *static_cast<Connection*>(value);
        if (truncated == 0 && size > 0 && size <= self.buffer_.size()
            && PacketBatch().aligned(std::span(self.buffer_).first(size))) {
            self.frame_size_ = size;
            self.frame_ready_ = true;
        }
    }

    static void closed(void* value)
    {
        static_cast<Connection*>(value)->ended_ = true;
    }

    static void announcement(void* value, u_int8_t, u_int32_t name, u_int8_t* bytes, unsigned size)
    {
        auto& self = *static_cast<Connection*>(value);
        if (const auto reading = SatIpSignal().read(name, {bytes, size})) {
            self.last_signal_ = reading;
            self.signal_at_ = Clock::now();
        }
    }

    Live555Environment runtime_;
    MediumOwner<SatIpClient> client_;
    MediumOwner<MediaSession> session_;
    FramedSource* source_{};
    std::array<std::uint8_t, 188 * 512> buffer_{};
    std::size_t frame_size_ = 0;
    bool frame_ready_ = false;
    bool setup_ = false;
    bool playing_ = false;
    bool ended_ = false;
    std::optional<application::SignalReading> last_signal_;
    Clock::time_point signal_at_{};
    Clock::time_point next_keepalive_{};
    std::chrono::seconds keepalive_{15};
};

SatIpSession::SatIpSession(std::string source, std::size_t index, std::chrono::milliseconds wait)
    : SatIpSession(std::move(source), index, wait, spdlog::default_logger()) {}

SatIpSession::SatIpSession(std::string source, std::size_t index, std::chrono::milliseconds wait, std::shared_ptr<spdlog::logger> logger)
    : source_(std::move(source)), index_(index), wait_(wait), logger_(std::move(logger)) {}

SatIpSession::~SatIpSession() { stop(); }

std::expected<void, TunerError> SatIpSession::start(const domain::Multiplex& multiplex)
{
    stop();
    const auto endpoint = SatIpEndpoint::from(source_);
    const auto query = SatIpQuery().encode(multiplex);
    if (index_ >= tuner_count || !endpoint) {
        return std::unexpected(TunerError::failed);
    }
    if (!query) {
        return std::unexpected(query.error());
    }
    auto connection = std::make_unique<Connection>(*endpoint, endpoint->setup(*query));
    const auto result = connection->start(Clock::now() + wait_);
    if (!result) {
        SPDLOG_LOGGER_WARN(logger_, "SAT>IP reception was refused: {}.", application::code_of(result.error()));
        return result;
    }
    connection_ = std::move(connection);
    return {};
}

void SatIpSession::stop() noexcept { connection_.reset(); }

std::span<const std::uint8_t> SatIpSession::packets() { return connection_ ? connection_->packets() : std::span<const std::uint8_t>{}; }

std::expected<application::SignalReading, TunerError> SatIpSession::signal()
{
    return connection_ ? connection_->signal() : std::expected<application::SignalReading, TunerError>(std::unexpected(TunerError::gone));
}

bool SatIpSession::present() const
{
    const auto endpoint = SatIpEndpoint::from(source_);
    if (index_ >= tuner_count || !endpoint) {
        return false;
    }
    Connection probe(*endpoint, endpoint->root());
    return probe.probe();
}

} // namespace qvn::adapters
