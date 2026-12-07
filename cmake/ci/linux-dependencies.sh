#!/usr/bin/env bash
set -euo pipefail
. /etc/os-release
[[ "$VERSION_CODENAME" == trixie ]]
apt-get update
apt-get install -y --no-install-recommends ca-certificates curl git ninja-build zip unzip pkg-config patchelf \
  autoconf autoconf-archive automake libtool make bison flex python3 libicu-dev libssl-dev
case "$(uname -m)" in
  x86_64)
    debarch=amd64; cmakearch=x86_64; psarch=x64
    runtime_sha=b9960bb4347384342e583f3df7301c1c23489956ad0acf3e8f05703ff36c2259
    devel_sha=1e7b6e4f5dba06e3d949431e0f75a12dad0fc1cb1bb0103aeaa5df1bc5209787
    cmake_sha=83b71181fb62b4fe8f26067a9321448572e7a43bd04ff6c7f54a24c33698f16d
    ps_sha=c89d9c682d2c403dfe726f3df948e359675235a5bd6fab535776de69729ca0cb ;;
  aarch64)
    debarch=arm64; cmakearch=aarch64; psarch=arm64
    runtime_sha=f529beac3a5b7962d3d1c9be083e013212de03e4eba55d6d5288c64126f166fc
    devel_sha=520fd9c37affd9ebab669e246b3bb22afafe6da457f772f8867b51b17cbf4bb4
    cmake_sha=3bec208f11ed96c173032eeaf97937c54dd246acefee22acd7794a6b4e70d536
    ps_sha=e59c89776eaa59790d44b3edd14277435225ab08b6e7603763101b89de83d935 ;;
  *) exit 2 ;;
esac
work=$(mktemp -d)
fetch() {
  local url=$1 sha=$2
  local name=${url##*/}
  curl --fail --show-error --silent --location --retry 2 "$url" -o "$work/$name"
  printf '%s  %s\n' "$sha" "$work/$name" | sha256sum --check --status
}
release=https://github.com/tsduck/tsduck/releases/download/v3.45-4798
runtime="tsduck_3.45-4798.debian13_${debarch}.deb"
devel="tsduck-dev_3.45-4798.debian13_${debarch}.deb"
fetch "$release/$runtime" "$runtime_sha"
fetch "$release/$devel" "$devel_sha"
apt-get install -y --no-install-recommends "$work/$runtime" "$work/$devel"
fetch "https://github.com/Kitware/CMake/releases/download/v4.5.1/cmake-4.5.1-linux-${cmakearch}.tar.gz" "$cmake_sha"
mkdir -p /opt/cmake
tar -xzf "$work/cmake-4.5.1-linux-${cmakearch}.tar.gz" -C /opt/cmake --strip-components=1
fetch "https://github.com/PowerShell/PowerShell/releases/download/v7.7.0/powershell-7.7.0-linux-${psarch}.tar.gz" "$ps_sha"
mkdir -p /opt/pwsh
tar -xzf "$work/powershell-7.7.0-linux-${psarch}.tar.gz" -C /opt/pwsh
chmod +x /opt/pwsh/pwsh
printf '%s\n' /opt/cmake/bin /opt/pwsh >> "$GITHUB_PATH"
baseline=$(python3 -c 'import json; print(json.load(open("vcpkg.json"))["builtin-baseline"])')
git clone --filter=blob:none --no-checkout https://github.com/microsoft/vcpkg.git "$RUNNER_TEMP/vcpkg"
git -C "$RUNNER_TEMP/vcpkg" checkout --detach "$baseline"
test "$(git -C "$RUNNER_TEMP/vcpkg" rev-parse HEAD)" = "$baseline"
"$RUNNER_TEMP/vcpkg/bootstrap-vcpkg.sh" -disableMetrics
printf 'VCPKG_ROOT=%s\n' "$RUNNER_TEMP/vcpkg" >> "$GITHUB_ENV"
