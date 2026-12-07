#pragma once

#include <concepts>
#include <cstddef>
#include <memory>

namespace qvn::adapters {

/// @brief Owns a native handle through a resolved C ABI destroy operation.
/// @tparam T The opaque native handle type.
/// @tparam Destroy The destroy function pointer member of the bridge.
template<typename T, auto Destroy>
class NativeHandle;

template<typename T, typename Bridge, typename Operation, Operation Bridge::* Destroy>
    requires std::invocable<Operation, T*>
class NativeHandle<T, Destroy> final {
    struct Pointer {
        T* value = nullptr;
        Bridge* bridge = nullptr;
        Pointer() noexcept = default;
        Pointer(std::nullptr_t) noexcept {}
        Pointer(T* handle, Bridge* owner) noexcept : value(handle), bridge(owner) {}
        explicit operator bool() const noexcept { return value != nullptr; }
        T* operator->() const noexcept { return value; }
        friend bool operator==(Pointer left, Pointer right) noexcept { return left.value == right.value; }
    };

    struct Deleter {
        using pointer = Pointer;
        void operator()(Pointer value) const noexcept { (value.bridge->*Destroy)(value.value); }
    };

public:
    /// @brief Takes an opaque handle whose bridge outlives this owner.
    /// @param bridge The loaded bridge.
    /// @param value The nullable handle.
    NativeHandle(Bridge& bridge, T* value) noexcept : handle_(Pointer(value, &bridge)) {}
    /// @brief Gets the borrowed handle for a C ABI call.
    /// @return The handle, or null.
    [[nodiscard]] T* get() const noexcept { return handle_.get().value; }
    /// @brief Determines whether a handle is owned.
    explicit operator bool() const noexcept { return get() != nullptr; }

private:
    std::unique_ptr<T, Deleter> handle_;
};

} // namespace qvn::adapters
