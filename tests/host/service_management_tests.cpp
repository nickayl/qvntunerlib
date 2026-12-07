#include <filesystem>
#include <fstream>
#include <chrono>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "host/service_management.hpp"

using qvn::host::ServiceAction;
using qvn::host::ServiceCommandReader;
using qvn::host::ServiceDefinition;
using Catch::Matchers::ContainsSubstring;

TEST_CASE("Service registration has one exclusive action and an absolute configuration", "[host][services]")
{
    const auto config = (std::filesystem::current_path().root_path() / "quven folder" / "settings.ini").string();
    const std::vector<std::string_view> install{"--install-service", "--config", config, "--user"};
    const auto command = ServiceCommandReader().read(install);
    REQUIRE(command.has_value());
    CHECK(command->action == ServiceAction::install);
    CHECK(command->configuration == config);
    CHECK(command->user);
    const std::vector<std::string_view> relative{"--install-service", "--config", "settings.ini"};
    CHECK_THAT(ServiceCommandReader().read(relative).error(), ContainsSubstring("absolute"));
    const std::vector<std::string_view> missing{"--install-service"};
    CHECK_THAT(ServiceCommandReader().read(missing).error(), ContainsSubstring("requires --config"));
    const std::vector<std::string_view> conflicting{"--remove-service", "--install-service"};
    CHECK_FALSE(ServiceCommandReader().read(conflicting).has_value());
    const std::vector<std::string_view> duplicate{"--install-service", "--config", config, "--config", config};
    CHECK_FALSE(ServiceCommandReader().read(duplicate).has_value());
    const std::vector<std::string_view> unrelated{"--carrier", "546000000", "--name", "--service"};
    CHECK(ServiceCommandReader().read(unrelated)->host_arguments == unrelated);
}

TEST_CASE("Service unit text is literal, manager paths are quoted, and system identity is restricted", "[host][services]")
{
    auto root = std::filesystem::current_path().root_path();
    const auto executable = root / "Quven tuner" / "qvntuner";
    const auto config = root / "Quven%data" / "settings.ini";
    const auto service = ServiceDefinition::make(executable, config);
    REQUIRE(service.has_value());
    const auto exec_text = executable.generic_string();
    const auto config_text = (root / "Quven%%data" / "settings.ini").generic_string();
    const std::string common = "# qvntuner managed service\n[Unit]\nDescription=Quven tuner\nAfter=network.target\n\n[Service]\n"
        "Type=notify\nNotifyAccess=main\nExecStart=:\"" + exec_text + "\" --service --config \"" + config_text + "\"\nEnvironmentFile=-"
        + config_text + ".env\nTimeoutStopSec=5\nRestart=on-failure\nNoNewPrivileges=true\n";
    CHECK(service->systemd_unit(false) == common +
        "DynamicUser=yes\nSupplementaryGroups=video\nStateDirectory=qvntuner\nProtectSystem=strict\nProtectHome=true\nPrivateTmp=true\n"
        "DevicePolicy=closed\nDeviceAllow=char-DVB rw\nRestrictAddressFamilies=AF_INET AF_UNIX AF_NETLINK\n\n[Install]\nWantedBy=multi-user.target\n");
    CHECK(service->systemd_unit(true) == common + "\n[Install]\nWantedBy=default.target\n");
    CHECK(service->windows_command() == L"\"" + executable.wstring() + L"\" --service --config \"" + config.wstring() + L"\"");
    CHECK_FALSE(ServiceDefinition::make("relative", config).has_value());
    CHECK_FALSE(ServiceDefinition::make(executable, root / "config\nnewline").has_value());
    CHECK_FALSE(ServiceDefinition::make(executable, root / "config*.ini").has_value());
}

TEST_CASE("A service cannot run outside its manager", "[host][services]")
{
#ifdef _WIN32
    const std::atomic_bool stop = false;
    bool called = false;
    const auto outcome = qvn::host::PlatformService().run(stop, [&](qvn::application::HostLifecycle&) { called = true; return 0; });
    CHECK_FALSE(outcome.has_value());
    CHECK_FALSE(called);
    CHECK_THAT(outcome.error(), ContainsSubstring("SCM dispatcher"));
#elif defined(__linux__)
    const char* value = std::getenv("NOTIFY_SOCKET");
    const auto previous = value ? std::optional<std::string>(value) : std::nullopt;
    REQUIRE(unsetenv("NOTIFY_SOCKET") == 0);
    const std::atomic_bool stop = false;
    bool called = false;
    const auto outcome = qvn::host::PlatformService().run(stop, [&](qvn::application::HostLifecycle&) { called = true; return 0; });
    if (previous) { REQUIRE(setenv("NOTIFY_SOCKET", previous->c_str(), 1) == 0); }
    CHECK_FALSE(outcome.has_value());
    CHECK_FALSE(called);
    CHECK_THAT(outcome.error(), ContainsSubstring("notification socket"));
#else
    const std::atomic_bool stop = false;
    const auto outcome = qvn::host::PlatformService().run(stop, [](qvn::application::HostLifecycle&) { return 0; });
    CHECK_FALSE(outcome.has_value());
    CHECK_THAT(outcome.error(), ContainsSubstring("unsupported on macOS"));
#endif
}

TEST_CASE("Service argument quoting handles literal quotes, backslashes and manager metacharacters", "[host][services]")
{
    const auto root = std::filesystem::current_path().root_path();
    const auto config = root / "data $state%" / "settings.ini";
    const auto executable = root / "Quven \"quoted\"";
    const auto defined = ServiceDefinition::make(executable, config);
    REQUIRE(defined.has_value());
    const auto prefix = root.generic_string();
    CHECK_THAT(defined->systemd_unit(true), ContainsSubstring("ExecStart=:\"" + prefix +
        "Quven \\\"quoted\\\"\" --service --config \"" + prefix + "data $state%%/settings.ini\"\n"));
    CHECK_THAT(defined->systemd_unit(true), ContainsSubstring("EnvironmentFile=-" + prefix + "data $state%%/settings.ini.env\n"));
    const auto native_prefix = root.wstring();
    const auto separator = std::wstring(1, std::filesystem::path::preferred_separator);
    CHECK(defined->windows_command() == L"\"" + native_prefix + L"Quven \\\"quoted\\\"\" --service --config \""
        + native_prefix + L"data $state%" + separator + L"settings.ini\"");

    const auto trailing = ServiceDefinition::make(root / "tail\\", config);
    REQUIRE(trailing.has_value());
    CHECK(trailing->windows_command() == L"\"" + native_prefix + L"tail\\\\\" --service --config \""
        + native_prefix + L"data $state%" + separator + L"settings.ini\"");
#ifdef _WIN32
    const auto accented = ServiceDefinition::make(root / L"caff\u00e8", config);
    REQUIRE(accented.has_value());
    CHECK(accented->windows_command().starts_with(L"\"" + native_prefix + L"caff\u00e8\" --service"));
#endif
    const auto utf8 = ServiceDefinition::make(root / std::filesystem::path(u8"caff\u00e8"), config);
    REQUIRE(utf8.has_value());
    CHECK_THAT(utf8->systemd_unit(true), ContainsSubstring("ExecStart=:\"" + prefix + "caff\xC3\xA8\" --service"));
    CHECK_FALSE(ServiceDefinition::make(executable, root / "line\nfeed.ini").has_value());
    CHECK_FALSE(ServiceDefinition::make(executable, "relative.ini").has_value());
}

#if defined(__linux__)
TEST_CASE("A systemd environment file must be private without changing its mode", "[host][services]")
{
    namespace fs = std::filesystem;
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto folder = fs::temp_directory_path() / ("qvn-env-" + std::to_string(nonce));
    REQUIRE(fs::create_directory(folder));
    const auto definition = ServiceDefinition::make("/usr/bin/qvntuner", folder / "config.ini");
    REQUIRE(definition.has_value());
    const qvn::host::PlatformService manager;
    CHECK(manager.validate_environment(*definition, true).has_value());
    const auto file = definition->environment_file();
    std::ofstream(file) << "FIXTURE_TOKEN=not-a-real-secret\n";
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read);
    CHECK_THAT(manager.validate_environment(*definition, true).error(), ContainsSubstring("owner-only"));
    CHECK((fs::status(file).permissions() & fs::perms::group_read) != fs::perms::none);
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write | fs::perms::others_read);
    CHECK_THAT(manager.validate_environment(*definition, true).error(), ContainsSubstring("owner-only"));
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write);
    CHECK(manager.validate_environment(*definition, true).has_value());
    fs::remove(file);
    fs::remove(folder);
}
#endif
