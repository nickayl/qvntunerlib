# qvntunerlib

Access to TV tuners on Windows, Linux and macOS, developed by [Quven](https://quven.tv).

`qvntuner` is a C++23 process that drives the TV tuners in a machine and hands their channels to a media server, so you don't need to install a second TV program just to watch what your antenna picks up.

It's early. On Windows, with a DVB-T tuner and TSDuck installed, it scans the carriers you name, answers as an HDHomeRun device, collects the guide from the air whenever the tuner is open and serves that guide as XMLTV, so a media server running on the same machine can get both the channels and their programme listings from this one process. It doesn't run as a system service yet. And it can't drive a tuner on Linux or macOS.

```
qvntuner --carrier 546000000
```

The channels are then on `127.0.0.1:5004` and the guide is at `http://127.0.0.1:5005/api/v1/guide.xml`. Add the first to your media server as an HDHomeRun tuner and the second as its XMLTV guide.

Want another computer to reach it? Start it with `--listen 0.0.0.0`, and add `--discovery` if the other side should find it by itself. Only do that on a network you trust, though. There's no password, so anyone who can reach those ports can watch your antenna.

## Build

On Windows, open a Visual Studio developer prompt, make sure `VCPKG_ROOT` points at a vcpkg, then:

```
cmake --preset msvc
cmake --build --preset msvc
ctest --preset msvc
```

GCC is the compiler everything is written for, at C++26: the `gcc` preset builds with it on Linux, on macOS and under MSYS2 on Windows, and `gcc-asan` and `gcc-tsan` add the sanitizers. The one thing GCC can't build on Windows is the TSDuck tuner, because TSDuck's Windows libraries only link with Visual Studio. That's what the `msvc` preset is still for.

## What has been verified

- [A WinTV-soloHD on Windows through TSDuck](docs/f0-field-trial.md): what locks, what the air carries for a guide, which faults showed up.
- [TSDuck as a library on macOS](docs/macos-tsduck.md)

## Licence

Apache License 2.0. See `LICENSE` and `NOTICE`. What else goes into a build is listed in `THIRD_PARTY.md`.
