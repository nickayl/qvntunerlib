#pragma once

#include <bit>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <stdexcept>
#include <string>
#include <string_view>

#include <windows.h>

namespace qvn::adapters {

/// @brief Loads and checks a native C ABI DLL beside this executable, retaining the module for every resolved function.
class NativeBridgeLibrary final {
public:
    /// @brief Loads a named bridge and refuses the wrong ABI before resolving its operations.
    /// @param filename The fixed DLL filename.
    /// @param label The same filename for safe diagnostics.
    /// @param expected The required ABI version.
    /// @param version_symbol The exported ABI version function.
    NativeBridgeLibrary(std::wstring_view filename, std::string label, std::uint32_t expected, const char* version_symbol)
        : label_(std::move(label)), expected_(expected)
    {
        std::wstring executable(32768, L'\0');
        const auto size = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
        if (size == 0 || size >= executable.size()) {
            throw std::runtime_error(label_ + ": unavailable, expected " + std::to_string(expected_));
        }
        executable.resize(size);
        const auto separator = executable.find_last_of(L"\\/");
        if (separator == executable.npos) { throw std::runtime_error(label_ + ": executable directory unavailable"); }
        executable.resize(separator + 1);
        executable += filename;
        DWORD previous = 0;
        const auto mode = GetThreadErrorMode();
        const bool changed = SetThreadErrorMode(mode | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX, &previous) != 0;
        module_.reset(LoadLibraryExW(executable.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS));
        const auto error = GetLastError();
        if (changed) {
            SetThreadErrorMode(previous, nullptr);
        }
        if (!module_) {
            throw std::runtime_error(label_ + ": unavailable, expected " + std::to_string(expected_) + "; Win32 error " + std::to_string(error));
        }
        const auto actual = load<std::uint32_t (__cdecl*)()>(version_symbol)();
        if (actual != expected_) {
            throw std::runtime_error(label_ + ": found " + std::to_string(actual) + ", expected " + std::to_string(expected_));
        }
    }
    ~NativeBridgeLibrary() = default;
    NativeBridgeLibrary(const NativeBridgeLibrary&) = delete;
    NativeBridgeLibrary& operator=(const NativeBridgeLibrary&) = delete;

    /// @brief Requires an additive ABI minor version.
    /// @param symbol The exported minor version function.
    /// @param minimum The oldest supported minor version.
    void require_minor(const char* symbol, std::uint32_t minimum) const
    {
        const auto address = GetProcAddress(module_.get(), symbol);
        const auto actual = address ? std::bit_cast<std::uint32_t (__cdecl*)()>(address)() : 0u;
        if (actual < minimum) {
            throw std::runtime_error(label_ + ": found " + std::to_string(expected_) + "." + std::to_string(actual) +
                ", expected " + std::to_string(expected_) + "." + std::to_string(minimum) + " or newer");
        }
    }

    /// @brief Resolves a typed C ABI function, refusing a missing export.
    /// @tparam Function The function pointer type.
    /// @param name The fixed export name.
    /// @return The resolved function.
    template<typename Function>
    [[nodiscard]] Function load(const char* name) const
    {
        const auto address = GetProcAddress(module_.get(), name);
        if (!address) {
            throw std::runtime_error(label_ + ": expected ABI " + std::to_string(expected_) + ", missing function " + name);
        }
        static_assert(sizeof(Function) == sizeof(address));
        return std::bit_cast<Function>(address);
    }

private:
    std::string label_;
    std::uint32_t expected_;
    struct ModuleCloser {
        void operator()(HMODULE module) const noexcept { FreeLibrary(module); }
    };
    std::unique_ptr<std::remove_pointer_t<HMODULE>, ModuleCloser> module_;
};

} // namespace qvn::adapters
