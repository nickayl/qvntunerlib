# qvntunerlib

Access to TV tuners on Windows, Linux and macOS, developed by [Quven](https://quven.tv).

`qvntuner` is going to be a C++23 process that drives whatever tuners a machine has and hands their channels to a media server, so nobody has to install a separate TV program first. It isn't a program yet. What the tree does today: it scans a real DVB tuner through TSDuck and numbers the channels the way the networks ask, shares a tuner between viewers and recordings, writes the on-air guide as XMLTV, and answers the first questions an HDHomeRun client asks. The stream itself, the service around it and Linux are still to come.

If you've got a DVB-T stick on Windows, `qvn_tuner_probe :0 546000000` prints the channels of that carrier.

## Build

On Windows, open a Visual Studio developer prompt, make sure `VCPKG_ROOT` points at a vcpkg, then:

```
cmake --preset msvc
cmake --build --preset msvc
ctest --preset msvc
```

Linux and macOS use the same tree through the `gcc` and `clang` presets; `asan` and `tsan` are there for the sanitizers.

## What has been verified

- [A WinTV-soloHD on Windows through TSDuck](docs/f0-field-trial.md): what locks, what the air carries for a guide, which faults showed up.
- [TSDuck as a library on macOS](docs/macos-tsduck.md)

## Licence

Apache License 2.0. See `LICENSE` and `NOTICE`.
