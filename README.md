# qvntunerlib

Access to TV tuners on Windows, Linux and macOS, developed by [Quven](https://quven.tv).

`qvntuner` is going to be a C++23 process that drives whatever tuners a machine has and hands their channels to a media server, so nobody has to install a separate TV program first. It isn't there yet. The repository holds the domain values in `src/domain`, their tests, and the notes from the trials below, and that's all you can build today.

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
