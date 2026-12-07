# TSDuck as a library on macOS

TSDuck can be linked into a C++23 program with AppleClang and reads PAT, NIT, SDT and EIT from a
transport stream. It cannot drive a physical tuner on macOS, so the tuner itself has to come from
elsewhere. The code behind these results is in [`proofs/macos-tsduck`](../proofs/macos-tsduck).

Measured on 7 December 2026 on an Apple silicon Mac with macOS 27.2.1.

| Component | Version |
|---|---|
| TSDuck | 3.45-4798, the latest release (Homebrew bottle `3.45-4798_1`; the GitHub release has no macOS asset) |
| CMake | 4.5.1 |
| Ninja | 1.13.2 |
| Compiler | Apple clang 21.0.0, Xcode 27.2, SDK 27.2 |

```sh
cmake -S proofs/macos-tsduck -B build -G Ninja
cmake --build build
ctest --test-dir build
```

The cases generate their streams with `tsp` at run time, including damaged ones: a wrong CRC, a
packet without sync byte, a cut tail, an empty file and a file that is not a transport stream.

## Linking

- TSDuck installs no CMake package.
- `pkg-config --libs tsduck` fails: `tsduck.pc` requires `libpcsclite`, while on macOS PCSC is a
  system framework.
- Do not use `tscore.pc` either. It adds `-std=c++20` after the flag CMake writes, and a project
  set to C++23 is compiled as C++20 without a warning (`__cplusplus` printed `202002`).
- [`FindTSDuck.cmake`](../proofs/macos-tsduck/cmake/FindTSDuck.cmake) finds `include/tscore`,
  `include/tsduck` and the two libraries. `libtsduck.dylib` loads `@rpath/libtscore.dylib`.

`std::expected` with its monadic operations, `std::views::zip`, `std::ranges::to` and
`std::jthread` with a stop token all build and run in a program that loads TSDuck, with deployment
targets 27 and 14 and no experimental flag.

## Older versions of macOS

The Homebrew libraries require macOS 27.0, so a product for an earlier system has to build TSDuck.
This produced `libtscore` and `libtsduck` with a minimum of 14.0 in about two minutes, and every
case passed against them:

```sh
export MACOSX_DEPLOYMENT_TARGET=14.0
flags="NOPCSC=1 NOSRT=1 NORIST=1 NOVATEK=1 NODEKTEC=1 NOHIDES=1 NOJAVA=1 NOPYTHON=1 NODOXYGEN=1 NOGITHUB=1"
make -C src/libtscore $flags
make -C src/libtsduck $flags
```

- `NOCURL=1` does not compile on macOS in this release (`reactor/unix/tsReactiveWebRequest.cpp:56`),
  and neither does `NOOPENSSL=1` (`tls/unix/tsTLSContextGuts.cpp:50`).
- `libtscore` therefore still loads OpenSSL. Homebrew's OpenSSL also requires 27.0, so a shipped
  build needs OpenSSL built for the same target.

## Reading the tables

- PAT, NIT and SDT are taken as complete tables (`TableHandlerInterface`).
- EIT is taken section by section: a schedule leaves section numbers unused, so the table never
  completes. `BinaryTable::packSections` turns one section into a table that decodes.
- `TSFile` drops an incomplete last packet without saying so
  (`libtsduck/dtv/transport/tsTSPacketStream.cpp:197`) and looks for the sync byte in the first
  packet only (`:103`). A reader has to count both anomalies itself.
- A repeat count of zero in `TSFile::openRead` repeats the file for ever.

## `ts::Tuner` on macOS

Paths are relative to `src/libtsduck/dtv/broadcast` at tag `v3.45-4798`.

| Source | Behaviour |
|---|---|
| `mac/tsTunerDevice.h:24` | `using TunerDevice = TunerBase;`: there is no macOS device class |
| `mac/tsTunerDevice.cpp:17` | Listing tuners fails with "Digital tuners are not implemented on macOS" |
| `tsTunerBase.cpp:34-63` | `open`, `tune`, `start`, `receive` and `getCurrentTuning` fail with "Digital tuners are not implemented" |
| `tsTunerBase.cpp:70-114` | The other methods return `false` or an empty value and report nothing |
| `tsTuner.cpp:60` | A device name ending in `.xml` opens `TunerEmulator` |
| `tsTunerEmulator.cpp:309-380` | The emulator reads each channel from a file or from the output of a command |

`tslsdvb` and `tsp -I dvb` report the same two errors. The emulator works on macOS and is a way to
develop the code above a tuner without one. It replays its file for ever, so bound every run: an
unbounded `-O file` wrote 59 GB in thirty seconds.

## Not proved

- No tuner hardware was used.
- The macOS 14 build ran on macOS 27 only, never on a macOS 14 system.
- Static linking against `libtsduck.a`, Intel Macs and a signed, redistributable bundle were not
  tried.
