#include "host/host_lifecycles.hpp"

#include <utility>
#include <unistd.h>

namespace qvn::host {

class ChildLifecycle::ParentWatch final {
public:
    explicit ParentWatch(std::uint32_t parent) noexcept : parent_(parent) {}
    [[nodiscard]] bool gone() const { return parent_ != static_cast<std::uint32_t>(getppid()); }
private:
    std::uint32_t parent_;
};

ChildLifecycle::ChildLifecycle(std::unique_ptr<ParentWatch> parent, const std::atomic_bool& stop, std::ostream& output) noexcept
    : parent_(std::move(parent)), stop_(stop), output_(output) {}
ChildLifecycle::~ChildLifecycle() = default;

std::expected<std::unique_ptr<ChildLifecycle>, std::string> ChildLifecycle::watch(
    std::uint32_t parent, const std::atomic_bool& stop, std::ostream& output)
{
    if (parent == 0 || parent != static_cast<std::uint32_t>(getppid())) {
        return std::unexpected("--child does not name the parent process");
    }
    return std::unique_ptr<ChildLifecycle>(new ChildLifecycle(std::make_unique<ParentWatch>(parent), stop, output));
}

bool ChildLifecycle::parent_gone() const { return parent_->gone(); }

} // namespace qvn::host
