#!/usr/bin/env bash
set -euo pipefail

revision=${1:?Expected full source revision}
[[ "$revision" =~ ^[0-9a-f]{40}$ ]]
. /etc/os-release
[[ "$VERSION_CODENAME" == jammy && "$(uname -m)" == x86_64 ]]
: "${QVN_CONTAINER_DIGEST:?Pinned builder base digest required}"
export HOME=/work/home
mkdir -p "$HOME" /work/payloads
git config --global --add safe.directory /src
[[ "$(git -C /src rev-parse HEAD)" == "$revision" ]]
[[ -z "$(git -C /src status --porcelain)" ]]

baseline=$(python3 -c 'import json; print(json.load(open("/src/vcpkg.json"))["builtin-baseline"])')
[[ "$baseline" =~ ^[0-9a-f]{40}$ ]]
export VCPKG_ROOT=/work/vcpkg
if [[ ! -d "$VCPKG_ROOT/.git" ]]; then
    git clone --filter=blob:none --no-checkout https://github.com/microsoft/vcpkg.git "$VCPKG_ROOT"
    git -C "$VCPKG_ROOT" checkout --detach "$baseline"
fi
[[ "$(git -C "$VCPKG_ROOT" rev-parse HEAD)" == "$baseline" ]]
if [[ ! -x "$VCPKG_ROOT/vcpkg" ]]; then "$VCPKG_ROOT/bootstrap-vcpkg.sh" -disableMetrics; fi

cd /src
cmake --preset gcc -B /work/build -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
    -DCMAKE_C_COMPILER=gcc-16 -DCMAKE_CXX_COMPILER=g++-16 -DQVN_SOURCE_COMMIT="$revision"
cmake --build /work/build --parallel 2
ctest --test-dir /work/build --output-on-failure --timeout 90 -j 2
pwsh -NoProfile -File /src/cmake/ci/package-linux.ps1 -Rid linux-x64 -Build /work/build \
    -Output "/work/payloads/$revision" -SourceCommit "$revision" -ContainerDigest "$QVN_CONTAINER_DIGEST"
