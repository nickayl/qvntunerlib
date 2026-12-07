#include "host/host_lifecycles.hpp"

#include <format>
#include <ostream>

namespace qvn::host {

void ConsoleLifecycle::ready(const application::ReadyNotice&) {}

bool ConsoleLifecycle::stop_requested() const
{
    return stop_.load(std::memory_order_relaxed);
}

void ChildLifecycle::ready(const application::ReadyNotice& notice)
{
    if (!announced_ && !stop_requested()) {
        output_ << std::format("{{\"ready\":true,\"api\":{},\"devicePort\":{},\"apiPort\":{}}}\n", notice.api_version, notice.device_port, notice.api_port) << std::flush;
        announced_ = true;
    }
}

bool ChildLifecycle::stop_requested() const
{
    return stop_.load(std::memory_order_relaxed) || parent_gone();
}

} // namespace qvn::host
