#include <filesystem>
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
