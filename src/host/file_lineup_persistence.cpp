#include "host/file_lineup_persistence.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include "application/carrier_grammar.hpp"
#include "application/multiplex_key.hpp"
#include "host/atomic_snapshot_file.hpp"

namespace qvn::host {
namespace {

using Json = nlohmann::json;
using Channel = application::Channel;
constexpr std::size_t maximum_bytes = 16 * 1024 * 1024;
constexpr std::size_t maximum_channels = 10000;
constexpr std::size_t maximum_name = 4096;
constexpr unsigned legacy_version = 1;
constexpr unsigned version = 2;

/// @brief Writes all tuning fields through the multiplex hierarchy's pure visitor.
class CarrierDocument final : public domain::MultiplexVisitor<Json> {
public:
    /// @inheritdoc
    Json visit(const domain::TerrestrialMultiplex& carrier) override
    {
        const auto pipe = carrier.plp();
        return {{"delivery", "terrestrial"}, {"frequency", carrier.frequency().hertz()}, {"bandwidth", carrier.bandwidth_hertz()},
            {"generation", carrier.generation() == domain::TerrestrialGeneration::second ? 2u : 1u},
            {"plp", pipe ? Json(pipe->value()) : Json(nullptr)}};
    }
    /// @inheritdoc
    Json visit(const domain::CableMultiplex& carrier) override
    {
        return {{"delivery", "cable"}, {"frequency", carrier.frequency().hertz()}, {"symbolRate", carrier.symbol_rate()}};
    }
    /// @inheritdoc
    Json visit(const domain::SatelliteMultiplex& carrier) override
    {
        std::string_view polarisation;
        switch (carrier.polarisation()) {
        case domain::Polarisation::horizontal: polarisation = "h"; break;
        case domain::Polarisation::vertical: polarisation = "v"; break;
        case domain::Polarisation::left: polarisation = "l"; break;
        case domain::Polarisation::right: polarisation = "r"; break;
        }
        return {{"delivery", "satellite"}, {"frequency", carrier.frequency().hertz()}, {"symbolRate", carrier.symbol_rate()},
            {"polarisation", polarisation}, {"generation", carrier.second_generation() ? 2u : 1u}};
    }
    /// @inheritdoc
    Json visit(const domain::AtscMultiplex& carrier) override
    {
        return {{"delivery", "atsc"}, {"frequency", carrier.frequency().hertz()}};
    }
};

[[nodiscard]] std::uint64_t unsigned_value(const Json& value, std::uint64_t largest)
{
    if (!value.is_number_unsigned() || value.get<std::uint64_t>() > largest) {
        throw std::invalid_argument("number outside snapshot range");
    }
    return value.get<std::uint64_t>();
}

[[nodiscard]] std::shared_ptr<const domain::Multiplex> read_carrier(const Json& carrier)
{
    const auto delivery = carrier.at("delivery").get<std::string>();
    const auto hz = unsigned_value(carrier.at("frequency"), std::numeric_limits<std::uint64_t>::max());
    std::string text;
    if (delivery == "terrestrial") {
        const auto generation = unsigned_value(carrier.at("generation"), 2);
        if (generation == 0) { throw std::invalid_argument("unknown terrestrial generation"); }
        const auto bandwidth = unsigned_value(carrier.at("bandwidth"), std::numeric_limits<std::uint32_t>::max());
        text = std::format("{}:{}:{}", generation == 2 ? "t2" : "t", hz, bandwidth);
        const auto& plp = carrier.at("plp");
        if (!plp.is_null()) {
            if (generation != 2) { throw std::invalid_argument("pipe requires second generation"); }
            text += std::format(":{}", unsigned_value(plp, 255));
        }
    } else if (delivery == "cable") {
        text = std::format("c:{}:{}", hz, unsigned_value(carrier.at("symbolRate"), std::numeric_limits<std::uint32_t>::max()));
    } else if (delivery == "satellite") {
        const auto generation = unsigned_value(carrier.at("generation"), 2);
        if (generation == 0) { throw std::invalid_argument("unknown satellite generation"); }
        text = std::format("s:{}:{}:{}{}", hz, carrier.at("polarisation").get<std::string>(),
            unsigned_value(carrier.at("symbolRate"), std::numeric_limits<std::uint32_t>::max()), generation == 2 ? ":2" : "");
    } else if (delivery == "atsc") {
        text = std::format("a:{}", hz);
    } else {
        throw std::invalid_argument("unknown delivery in snapshot");
    }
    const auto parsed = application::CarrierGrammar::parse(text);
    if (!parsed) { throw std::invalid_argument("snapshot carrier refused"); }
    return parsed->multiplex();
}

struct Snapshot {
    std::vector<Channel> channels;
    std::uint64_t generation;
};

[[nodiscard]] Snapshot read_snapshot(const Json& document)
{
    const auto stored_version = unsigned_value(document.at("version"), std::numeric_limits<unsigned>::max());
    if (stored_version != legacy_version && stored_version != version) {
        throw std::invalid_argument("snapshot version unsupported");
    }
    const auto generation = stored_version == legacy_version ? std::uint64_t{0} :
        unsigned_value(document.at("scanGeneration"), (std::numeric_limits<std::uint64_t>::max)());
    const auto& entries = document.at("channels");
    if (!entries.is_array() || entries.size() > maximum_channels) {
        throw std::invalid_argument("snapshot channel count outside bound");
    }
    std::set<std::uint32_t> numbers;
    std::set<std::tuple<std::uint16_t, std::uint16_t, std::uint16_t>> services;
    std::vector<Channel> channels;
    channels.reserve(entries.size());
    for (const auto& entry : entries) {
        const auto number = static_cast<std::uint32_t>(unsigned_value(entry.at("number"), std::numeric_limits<std::uint32_t>::max()));
        const auto network = static_cast<std::uint16_t>(unsigned_value(entry.at("network"), 65535));
        const auto transport = static_cast<std::uint16_t>(unsigned_value(entry.at("transport"), 65535));
        const auto service = static_cast<std::uint16_t>(unsigned_value(entry.at("service"), 65535));
        if (number == 0 || !numbers.insert(number).second || !services.emplace(network, transport, service).second) {
            throw std::invalid_argument("duplicate or zero assigned channel number or identity");
        }
        auto name = entry.at("name").get<std::string>();
        if (name.size() > maximum_name || name.find('\0') != std::string::npos) {
            throw std::invalid_argument("snapshot channel name outside bound");
        }
        std::optional<domain::Lcn> lcn;
        const auto& stored_lcn = entry.at("lcn");
        if (!stored_lcn.is_null()) {
            const auto value = domain::Lcn::from(static_cast<int>(unsigned_value(stored_lcn, domain::Lcn::highest)));
            if (!value) { throw std::invalid_argument("snapshot LCN refused"); }
            lcn = *value;
        }
        auto carrier = read_carrier(entry.at("carrier"));
        const auto identity = application::MultiplexKeyReader().read(*carrier);
        channels.push_back(Channel{application::NumberedService{application::ScannedService{
            network, transport, domain::ServiceId(service), lcn, std::move(name), identity}, number}, std::move(carrier)});
    }
    return {std::move(channels), generation};
}

[[nodiscard]] Json write_channels(std::span<const Channel> channels, std::uint64_t generation)
{
    if (channels.size() > maximum_channels) { throw std::invalid_argument("too many channels for snapshot"); }
    Json entries = Json::array();
    CarrierDocument carrier;
    for (const auto& channel : channels) {
        if (!channel.carrier) { throw std::invalid_argument("channel has no carrier"); }
        const auto& service = channel.numbered.service;
        if (service.carrier && *service.carrier != application::MultiplexKeyReader().read(*channel.carrier)) {
            throw std::invalid_argument("snapshot service and tuning carrier disagree");
        }
        entries.push_back({{"number", channel.numbered.number}, {"network", service.original_network}, {"transport", service.transport_stream},
            {"service", service.service.value()}, {"lcn", service.lcn ? Json(service.lcn->value()) : Json(nullptr)}, {"name", service.name},
            {"carrier", channel.carrier->accept(carrier)}});
    }
    return {{"version", version}, {"scanGeneration", generation}, {"channels", std::move(entries)}};
}

} // namespace

FileLineupPersistence::FileLineupPersistence(std::filesystem::path directory, std::shared_ptr<spdlog::logger> logger)
    : path_(std::move(directory) / "lineup.json"), logger_(std::move(logger)) {}

void FileLineupPersistence::warn_once(std::string_view reason)
{
    if (warned_.insert(std::string(reason)).second) {
        SPDLOG_LOGGER_WARN(logger_, "Lineup snapshot {}.", reason);
    }
}

bool FileLineupPersistence::reject_file()
{
    std::error_code error;
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        auto rejected = path_;
        rejected += attempt == 0 ? ".rejected" : ".rejected." + std::to_string(attempt);
        if (!std::filesystem::exists(std::filesystem::symlink_status(rejected, error))
            && (error == std::errc::no_such_file_or_directory || !error)) {
            error.clear();
            std::filesystem::rename(path_, rejected, error);
            return !error;
        }
        if (error) { return false; }
    }
    return false;
}

std::vector<Channel> FileLineupPersistence::load() noexcept
{
    const std::scoped_lock lock(mutex_);
    std::error_code error;
    if (!std::filesystem::exists(path_, error)) {
        if (error) { warn_once("cannot be inspected"); }
        return {};
    }
    if (!std::filesystem::is_regular_file(path_, error) || error) {
        warn_once("is not a readable regular file");
        return {};
    }
    std::ifstream input(path_, std::ios::binary);
    if (!input) { warn_once("cannot be opened"); return {}; }
    try {
        std::string contents(maximum_bytes + 1, '\0');
        input.read(contents.data(), static_cast<std::streamsize>(contents.size()));
        contents.resize(static_cast<std::size_t>(input.gcount()));
        const bool read_failed = input.bad() || (!input.eof() && input.fail());
        input.close();
        if (read_failed) { warn_once("cannot be read"); return {}; }
        if (contents.size() > maximum_bytes) { throw std::invalid_argument("snapshot oversized"); }
        std::map<int, std::set<std::string>> object_keys;
        auto bounded = [&object_keys](int depth, Json::parse_event_t event, Json& parsed) {
            if (depth > 8) { throw std::invalid_argument("snapshot nesting exceeds bound"); }
            if (event == Json::parse_event_t::object_start) { object_keys[depth + 1].clear(); }
            if (event == Json::parse_event_t::key && !object_keys[depth].insert(parsed.get<std::string>()).second) {
                throw std::invalid_argument("duplicate snapshot key");
            }
            if (event == Json::parse_event_t::object_end) { object_keys.erase(depth + 1); }
            return true;
        };
        auto snapshot = read_snapshot(Json::parse(contents, bounded));
        generation_ = (std::max)(generation_, snapshot.generation);
        return std::move(snapshot.channels);
    } catch (const std::exception&) {
        warn_once(reject_file() ? "is malformed or unsupported; kept aside" : "is malformed or unsupported; could not keep it aside");
        return {};
    }
}

std::uint64_t FileLineupPersistence::generation() const noexcept
{
    const std::scoped_lock lock(mutex_);
    return generation_;
}

std::expected<std::uint64_t, application::ScanGenerationError> FileLineupPersistence::begin_scan(std::span<const Channel> channels) noexcept
{
    const std::scoped_lock lock(mutex_);
    if (generation_ == (std::numeric_limits<std::uint64_t>::max)()) {
        return std::unexpected(application::ScanGenerationError::exhausted);
    }
    const auto next = generation_ + 1;
    if (const auto stored = persist(channels, next); !stored) {
        warn_once("could not persist the next scan generation");
        return std::unexpected(application::ScanGenerationError::storage_refused);
    }
    generation_ = next;
    return next;
}

std::expected<void, std::string> FileLineupPersistence::save(std::span<const Channel> channels) noexcept
{
    if (channels.empty()) { return {}; }
    const std::scoped_lock lock(mutex_);
    return persist(channels, generation_);
}

std::expected<void, std::string> FileLineupPersistence::persist(std::span<const Channel> channels, std::uint64_t generation) noexcept
{
    try {
        auto document = write_channels(channels, generation);
        // Apply the same invariants before writing and restoring.
        static_cast<void>(read_snapshot(document));
        const auto contents = document.dump();
        if (contents.size() > maximum_bytes) { throw std::invalid_argument("snapshot oversized"); }
        return AtomicSnapshotFile(path_).replace(contents);
    } catch (const std::exception&) {
        return std::unexpected("lineup snapshot could not be serialized");
    }
}

} // namespace qvn::host
