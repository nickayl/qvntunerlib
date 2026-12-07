# qvntunerlib

TV tuner access for Windows, Linux and macOS, developed by [Quven](https://quven.tv).

`qvntuner` is a C++26 process that reads the TV channels and programme information a tuner receives, then hands them to a media server which can use it as an HDHomeRun device or read the native guide and scan interface. You don't need a second TV application.

```sh
qvntuner --carrier 546000000 --data ./tuner-data
```

The channels are on `127.0.0.1:5004` and the XMLTV guide is at `http://127.0.0.1:5005/api/v1/guide.xml`, so the same process gives your media server both the broadcasts and their listings. Leave out the carrier to scan the European VHF and UHF bands. If you've already scanned, the line-up survives a restart. And you can use a recording with `--emulate <file.ts>`.

Want another computer to reach the tuner? Choose `--listen 0.0.0.0` and enable discovery if needed. Anyone who reaches the stream port can watch the channels, so don't expose it to an untrusted network. Scan requests need a token set through the environment.

Quven can run the process as its child, and the console and service modes use the very same native interface, which is described in [the versioned HTTP contract](docs/native-api.md), while the [host configuration](docs/host-configuration.md) covers the configuration file and the commands for Windows SCM and systemd. External diagnostics are off unless you supply a Sentry DSN. There's no crash dump upload.

## Build

GCC 16 is the reference compiler, although on Windows the TSDuck libraries use Microsoft's C++ ABI, so they're reached through a separate DLL that you can build from a Visual Studio developer prompt with `VCPKG_ROOT` set.

```powershell
cmake --preset msvc
cmake --build --preset msvc --target qvn_tsduck_bridge
```

Then configure GCC in MSYS2 UCRT64 with `QVN_TSDUCK_BRIDGE_DIR` pointing at the bridge output and `QVN_SENTRY_PREFIX` pointing at the MSVC vcpkg SDK prefix; set `QVN_SENTRY=ON` for the transport-enabled build. The [Linux prerequisites](docs/linux-build-prerequisites.md) list its dependencies and configure command.

SAT>IP is conditional on LIVE555 for the chosen toolchain, and the shipped Windows GCC build doesn't contain that adapter.

CI artifacts use a RID directory and a SHA-256 manifest. They're not releases.

## What has been verified

- [WinTV-soloHD on Windows through TSDuck](docs/f0-field-trial.md): reception and guide evidence.
- Windows process tests with GCC and MSVC cover the emulated tuner and both HTTP frontends.
- Linux process tests in WSL use GCC 16.0.1 experimental. They cover the systemd notification socket and a restored line-up.
- [TSDuck as a library on macOS](docs/macos-tsduck.md): the library probe, not the complete host.

But an emulated recording doesn't establish whether the Windows LocalService account can access a physical tuner through its ACL, or whether systemd's dynamic Linux account in the video group can do the same, and there is still no physical proof of reception by the complete host on macOS.

## Licence

Apache License 2.0. See `LICENSE` and `NOTICE`. The [third-party notices](THIRD_PARTY.md) identify the other software in a build.
