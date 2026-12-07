#include "adapters/bda/bda_vendor_extensions.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <string>
#include <utility>

namespace qvn::adapters {
namespace {

class BdaUncalibratedExtension final : public application::VendorExtension {
public:
    explicit BdaUncalibratedExtension(BdaVendorExtensions::SignalReader signal) : signal_(std::move(signal)) {}

    std::optional<application::SignalReading> measure() override
    {
        auto reading = signal_();
        if (reading) {
            reading->strength.reset();
            reading->noise_ratio.reset();
            if (reading->quality && (reading->quality->unit != application::SignalUnit::percent ||
                reading->quality->value < 0 || reading->quality->value > 100)) {
                reading->quality.reset();
            }
        }
        return reading;
    }

    bool select(domain::Plp) override { return false; }

private:
    BdaVendorExtensions::SignalReader signal_;
};

bool delimiter(char value)
{
    return value == '#' || value == '\\' || value == '/' || value == '&';
}

std::optional<std::uint16_t> hex_word(std::string_view value)
{
    std::uint16_t parsed{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed, 16);
    if (error != std::errc{} || end != value.data() + value.size()) { return std::nullopt; }
    return parsed;
}

} // namespace

std::expected<std::optional<BdaDeviceId>, BdaIdentityError> BdaDeviceId::read(std::string_view path)
{
    std::string lower(path);
    std::ranges::transform(lower, lower.begin(), [](char each) {
        return each >= 'A' && each <= 'Z' ? static_cast<char>(each - 'A' + 'a') : each;
    });
    constexpr std::string_view vendor_prefix = "vid_";
    constexpr std::string_view product_prefix = "&pid_";
    constexpr std::size_t vendor_width = vendor_prefix.size() + 4;
    constexpr std::size_t model_width = vendor_width + product_prefix.size() + 4;
    const auto at = lower.find(vendor_prefix);
    if (at == std::string::npos) { return std::optional<BdaDeviceId>{}; }
    if ((at != 0 && !delimiter(lower[at - 1])) || lower.size() - at < model_width ||
        lower.compare(at + vendor_width, product_prefix.size(), product_prefix) != 0 ||
        (lower.size() - at > model_width && !delimiter(lower[at + model_width]))) {
        return std::unexpected(BdaIdentityError::malformed);
    }
    const std::string_view view(lower);
    const auto vendor = hex_word(view.substr(at + vendor_prefix.size(), 4));
    const auto product = hex_word(view.substr(at + vendor_width + product_prefix.size(), 4));
    if (!vendor || !product) { return std::unexpected(BdaIdentityError::malformed); }
    return std::optional(BdaDeviceId{*vendor, *product});
}

void BdaVendorExtensions::set_notice(NoticeSink notice)
{
    const std::scoped_lock lock(mutex_);
    notice_ = std::move(notice);
}

std::optional<BdaDeviceId> BdaVendorExtensions::identify(std::string_view path)
{
    const auto read = BdaDeviceId::read(path);
    if (read) { return *read; }
    NoticeSink send;
    {
        const std::scoped_lock lock(mutex_);
        if (!malformed_reported_) {
            malformed_reported_ = true;
            send = notice_;
        }
    }
    if (send) { send(BdaNotice::malformed_id); }
    return std::nullopt;
}
std::unique_ptr<application::VendorExtension> BdaVendorExtensions::open(std::string_view device_path, SignalReader signal)
{
    struct Registered {
        BdaDeviceId id;
        BdaNotice notice;
    };
    // SoloHD has no exposed calibrated Windows property interface.
    constexpr std::array known{Registered{{0x2040, 0x8268}, BdaNotice::uncalibrated_measure}};
    const auto id = identify(device_path);
    const auto entry = std::ranges::find_if(known, [&id](const Registered& each) { return id == each.id; });
    const auto kind = entry == known.end() ? BdaNotice::unknown_device : entry->notice;
    NoticeSink send;
    {
        const std::scoped_lock lock(mutex_);
        if (reported_.insert(id).second) { send = notice_; }
    }
    if (send) { send(kind); }
    return std::make_unique<BdaUncalibratedExtension>(std::move(signal));
}

BdaVendorExtensions& BdaVendorExtensions::shared()
{
    static BdaVendorExtensions registry;
    return registry;
}

} // namespace qvn::adapters
