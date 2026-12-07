# F0 field trial: WinTV-soloHD on Windows through TSDuck

Facts measured on 2026-12-07 with one tuner on one antenna in Sicily; the last table says what is still owed.

## Set-up

| Item | Value |
|---|---|
| Tuner | Hauppauge WinTV-soloHD, USB `2040:8268`, two BDA tuners: 0 DVB-T/T2, 1 DVB-C |
| Host | Windows 11 Pro 26300, TSDuck 3.45-4798 (`C:\Program Files\TSDuck\bin`) |
| Other holders | WinTV 10 and `HauppaugeTVServer` were running (stopping them needs administrator) |

## Measured

| Check | Result |
|---|---|
| `tslsdvb -v` | both tuners listed, signal locked |
| UHF scan, DVB-T | 14 multiplexes, 319 services |
| 60 s of the 546 MHz multiplex | TS id 0x00CB, 11 services, 0 invalid sync, 0 scrambled |
| EIT on 546 MHz, 120 s | present/following only (22 actual, 34 other tables), no schedule; Italian names keep their accents ("Caffè Italia") |
| EIT by multiplex, 25 s each | p/f on 498, 522, 546, 562, 634, 642, 658, 674 (11 to 91 tables); a schedule table only on 522 and 634 (one each); events reach at most the next morning; no data on 586, 594, 626, 666 in that run |
| Consequence for the guide | the air carries now and next, not days: `GuideAssembler` gives a short guide from EIT and the source still takes an XMLTV address for a week's guide |
| The four multiplexes with no data, asked again | 586 locks and carries 32 services with 0 errors (the first failure was transient); 594, 626 and 666 answer "cannot start DirectShow graph: a device attached to the system is not functioning" at once: asked a third time, 594 and 626 answer "no input DVB signal after 10000 milliseconds": the same multiplex gives a graph fault once and no lock the next time, so qvntuner names both, retries, and keeps a scan result apart from a reception state (WinTV and its service were running throughout) |
| `tsp -P tables --all-sections` with XML | refused; binary output works |

## Owed

| Check | Why |
|---|---|
| DVB-T2 lock and PLP | a scan asked as DVB-T2 locks the same carriers and prints no delivery system, so the BDA driver chooses by itself; whether any carrier is T2, and its pipes, is unread |
| EIT schedule depth (days) on 522 and 634, longer capture | 25 s holds one table |
| 594, 626, 666 with WinTV and its service stopped | tells a busy tuner from a driver fault |
| Two services of one multiplex on one tuner | sharing rule of `MultiplexSharing` |
| Faults: unplugged in capture, tuner held by WinTV, no antenna | error codes qvntuner must name |
| Library research at latest versions | HTTP and RTSP server, test framework, vcpkg ports, stdexec, sentry-native, libhdhomerun |

## macOS (session mbpro3, no hardware)

| Check | Result |
|---|---|
| TSDuck as a library | links under CMake 4.5.1 and AppleClang 21 in C++23; never through its `.pc` files (`tscore.pc` lowers the build to C++20); `ts::Tuner` has no macOS backend |
| Linux drivers in userspace | `2040:8268` is em28xx (EM28178, PCTV 292e board), si2168 at 0x64, si2157 at 0x60; they compile unchanged with webcamd's shim and probe on a simulated I2C bus |
| Not built | control, bulk and isochronous transfers, the socket bridge, any hardware proof |
| Firmware | si2168 and si2157 firmware is not in linux-firmware and carries no stated licence elsewhere: not redistributable without the owner's decision |
| Cheapest next fact | plug the stick into a Linux and read `dmesg`: transfer type, chip revisions, firmware file names |

## Libraries at their latest release (read from the publishers on 2026-12-07)

| Library | Version | Note |
|---|---|---|
| TSDuck | 3.45-4798 | no vcpkg port named in the 2026.10.16 registry notes; built or installed by its own package |
| cpp-httplib | 0.70.0 (2026-12-05) | vcpkg 2026.10.16 holds 0.59.0, older than the release: pin by overlay or fetch |
| Catch2 | 3.16.1 | vcpkg holds 3.16.0; GoogleTest in vcpkg is 1.18.0 |
| spdlog | 1.17.0 | bundles fmt 12.1.0 |
| sentry-native | 0.17.7 | vcpkg holds 0.17.3; the default backend is no longer crashpad, set `SENTRY_BACKEND=crashpad` |
| stdexec | 2026-05-25#1 (vcpkg) | |
| plf-hive | 1.55.0 (vcpkg) | |
| vcpkg registry | 2026.10.16 | baseline to pin |
| libhdhomerun | 20261204 | LGPL, linked dynamically |
| GoogleTest | 1.18.0 | needs C++17; mbpro3 used it for the macOS proof |
| RTSP server | owed | needed only by the SAT>IP variant (F4) |
