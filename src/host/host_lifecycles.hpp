#pragma once

#include <atomic>
#include <cstdint>
#include <expected>
#include <iosfwd>
#include <memory>
#include <string>

#include "application/host_lifecycle.hpp"

namespace qvn::host {

/// @brief Installs the runner stop handlers for this process.
/// @param stop Lock-free flag with process lifetime.
void install_stop_handlers(std::atomic_bool& stop);

/// @brief Runs the host until a console stop signal arrives.
class ConsoleLifecycle final : public application::HostLifecycle {
public:
    /// @brief Observes a flag written by a signal handler.
    /// @param stop The flag, which outlives this lifecycle.
    explicit ConsoleLifecycle(const std::atomic_bool& stop) noexcept : stop_(stop) {}

    /// @inheritdoc
    void ready(const application::ReadyNotice&) override;
    /// @inheritdoc
    [[nodiscard]] bool stop_requested() const override;

private:
    const std::atomic_bool& stop_;
};

/// @brief Runs a host owned by a parent process and publishes its ready notice once.
class ChildLifecycle final : public application::HostLifecycle {
public:
    /// @brief Watches a parent process without taking ownership of it.
    /// @param parent The parent process identifier supplied by the runner.
    /// @param stop The flag written by a signal handler; it outlives the lifecycle.
    /// @param output The exclusive ready-notice output; it outlives the lifecycle.
    /// @return The lifecycle, or a refusal when the parent cannot be watched.
    [[nodiscard]] static std::expected<std::unique_ptr<ChildLifecycle>, std::string> watch(
        std::uint32_t parent, const std::atomic_bool& stop, std::ostream& output);

    ~ChildLifecycle() override;
    /// @inheritdoc
    void ready(const application::ReadyNotice& notice) override;
    /// @inheritdoc
    [[nodiscard]] bool stop_requested() const override;
    /// @brief Determines whether the watched parent has ended.
    /// @return True if the original parent is no longer running.
    [[nodiscard]] bool parent_gone() const;

private:
    class ParentWatch;
    ChildLifecycle(std::unique_ptr<ParentWatch> parent, const std::atomic_bool& stop, std::ostream& output) noexcept;

    std::unique_ptr<ParentWatch> parent_;
    const std::atomic_bool& stop_;
    std::ostream& output_;
    bool announced_ = false;
};

} // namespace qvn::host
