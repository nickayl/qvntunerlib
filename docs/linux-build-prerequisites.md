# Linux build prerequisites

- Ubuntu 26.04 x64, GCC 16 (`g++-16` distro build reports 16.0.1 experimental), CMake, Ninja, Git, curl, zip, unzip, pkg-config.
- TSDuck runtime and development packages: [runtime](https://github.com/tsduck/tsduck/releases/download/v3.45-4798/tsduck_3.45-4798.ubuntu26_amd64.deb), [development](https://github.com/tsduck/tsduck/releases/download/v3.45-4798/tsduck-dev_3.45-4798.ubuntu26_amd64.deb). Use existing Ubuntu package sources; no additional apt repository or signing key is required.
- C++ dependencies resolve through `vcpkg.json` and its baseline. Build as an ordinary user with `CC=gcc-16 CXX=g++-16`.

## Resolved apt packages, Ubuntu 26.04 x64

| Package | Version |
|---|---|
| `comerr-dev` | `2.1-1.47.2-3ubuntu4` |
| `cpp-16-x86-64-linux-gnu` | `16-20260322-1ubuntu1` |
| `cpp-16` | `16-20260322-1ubuntu1` |
| `g++-16-x86-64-linux-gnu` | `16-20260322-1ubuntu1` |
| `g++-16` | `16-20260322-1ubuntu1` |
| `gcc-16-x86-64-linux-gnu` | `16-20260322-1ubuntu1` |
| `gcc-16` | `16-20260322-1ubuntu1` |
| `krb5-locales` | `1.22.1-2ubuntu4.3` |
| `krb5-multidev` | `1.22.1-2ubuntu4.3` |
| `libbrotli-dev` | `1.2.0-3ubuntu0.1` |
| `libbsd-dev` | `0.12.2-2build2` |
| `libcjson-dev` | `1.7.19-2` |
| `libcjson1` | `1.7.19-2` |
| `libcurl4-openssl-dev` | `8.18.0-1ubuntu2.8` |
| `libedit-dev` | `3.1-20251016-1` |
| `libevent-2.1-7t64` | `2.1.12-stable-10ubuntu0.3` |
| `libevent-core-2.1-7t64` | `2.1.12-stable-10ubuntu0.3` |
| `libgcc-16-dev` | `16-20260322-1ubuntu1` |
| `libgmp-dev` | `2:6.3.0+dfsg-5ubuntu2` |
| `libgmpxx4ldbl` | `2:6.3.0+dfsg-5ubuntu2` |
| `libgnutls-dane0t64` | `3.8.12-2ubuntu1.1` |
| `libgnutls-openssl27t64` | `3.8.12-2ubuntu1.1` |
| `libgnutls28-dev` | `3.8.12-2ubuntu1.1` |
| `libgssapi-krb5-2` | `1.22.1-2ubuntu4.3` |
| `libgssrpc4t64` | `1.22.1-2ubuntu4.3` |
| `libidn2-dev` | `2.3.8-4build1` |
| `libk5crypto3` | `1.22.1-2ubuntu4.3` |
| `libkadm5clnt-mit12` | `1.22.1-2ubuntu4.3` |
| `libkadm5srv-mit12` | `1.22.1-2ubuntu4.3` |
| `libkdb5-10t64` | `1.22.1-2ubuntu4.3` |
| `libkrb5-3` | `1.22.1-2ubuntu4.3` |
| `libkrb5-dev` | `1.22.1-2ubuntu4.3` |
| `libkrb5support0` | `1.22.1-2ubuntu4.3` |
| `libldap-dev` | `2.6.10+dfsg-1ubuntu5` |
| `libmbedcrypto16` | `3.6.5-0.1ubuntu2` |
| `libmbedtls-dev` | `3.6.5-0.1ubuntu2` |
| `libmbedtls21` | `3.6.5-0.1ubuntu2` |
| `libmbedx509-7` | `3.6.5-0.1ubuntu2` |
| `libmd-dev` | `1.1.0-2build4` |
| `libncurses-dev` | `6.6+20251231-1` |
| `libncurses6` | `6.6+20251231-1` |
| `libnghttp2-14` | `1.68.0-2ubuntu0.3` |
| `libnghttp2-dev` | `1.68.0-2ubuntu0.3` |
| `libp11-kit-dev` | `0.26.2-2` |
| `libpcsclite-dev` | `2.4.1-1` |
| `libpsl-dev` | `0.21.2-1.1build2` |
| `librist-dev` | `0.2.11+dfsg-1build1` |
| `librist4` | `0.2.11+dfsg-1build1` |
| `librtmp-dev` | `2.4+20151223.gitfa8646d.1-3` |
| `libsrt-openssl-dev` | `1.5.4-3` |
| `libsrt1.5-openssl` | `1.5.4-3` |
| `libssh2-1-dev` | `1.11.1-1ubuntu0.26.04.4` |
| `libssl-dev` | `3.5.5-1ubuntu3.8` |
| `libssl3t64` | `3.5.5-1ubuntu3.8` |
| `libstdc++-16-dev` | `16-20260322-1ubuntu1` |
| `libtasn1-6-dev` | `4.21.0-2` |
| `libunbound8` | `1.24.2-1ubuntu2.4` |
| `libusb-1.0-0-dev` | `2:1.0.29-2build1` |
| `libusb-1.0-0` | `2:1.0.29-2build1` |
| `libzstd-dev` | `1.5.7+dfsg-3ubuntu0.1` |
| `libzstd1` | `1.5.7+dfsg-3ubuntu0.1` |
| `nettle-dev` | `3.10.2-1` |
| `tsduck-dev` | `3.45-4798.ubuntu26` |
| `tsduck` | `3.45-4798.ubuntu26` |
| `zip` | `3.0-15ubuntu3.1` |
| `zstd` | `1.5.7+dfsg-3ubuntu0.1` |


## Configure and build (ordinary user)

```sh
export VCPKG_ROOT="$HOME/qvntuner-lane1/vcpkg" CC=gcc-16 CXX=g++-16 VCPKG_MAX_CONCURRENCY=4
cmake --preset gcc -B "$HOME/qvntuner-lane1/build" -DCMAKE_C_COMPILER=gcc-16 -DCMAKE_CXX_COMPILER=g++-16 -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build "$HOME/qvntuner-lane1/build" --parallel 4
ctest --test-dir "$HOME/qvntuner-lane1/build" --output-on-failure --timeout 90
```

Use a separate out-of-tree build and vcpkg install directory per worker. This distribution compiler is experimental; it is not proof of the released GCC 16 CI container.

The transport-enabled release uses the manifest `telemetry` feature (Sentry Native 0.17.7, transport only). The WSL focused proof without the unavailable SDK build uses `-DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON -DQVN_SENTRY=OFF`; this does not prove the Linux transport-enabled CI job. The CI job installs the unmodified port's autotools prerequisites.

## Distribution build

- linux-x64 minimum glibc: 2.35 (Ubuntu 22.04 LTS).
- Builder: `cmake/ci/linux-jammy.Dockerfile` (pinned Ubuntu image, pinned GCC 16 snapshot, CMake, Ninja, PowerShell and TSDuck fork revision).
- Toolchain package: GCC 16 Jammy PPA snapshot, not the stable Windows GCC 16.2 reference.
- Build entry point: `cmake/ci/build-linux-jammy.sh`, with the exact source revision and a writable lane-owned /work mount.
- Packaging rejects any required GLIBC symbol version above the declared minimum. The Ubuntu 26.04 development build is not a distributable Linux payload.
