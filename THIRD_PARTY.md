# Third-party software

| Component | Licence | Use | How it enters the build |
|---|---|---|---|
| [TSDuck](https://tsduck.io) 3.45 | BSD-2-Clause | tuner access, tables, service filter | installed on the machine; without it the tuner and the host are left out |
| [cpp-httplib](https://github.com/yhirose/cpp-httplib) 0.70.0 | MIT | HTTP frontends | fetched by tag at configure time |
| [spdlog](https://github.com/gabime/spdlog), with [fmt](https://github.com/fmtlib/fmt) | MIT | logging | vcpkg |
| [Catch2](https://github.com/catchorg/Catch2) 3 | BSL-1.0 | tests only | vcpkg |
| [JSON for Modern C++](https://github.com/nlohmann/json) | MIT | tests only | vcpkg |
