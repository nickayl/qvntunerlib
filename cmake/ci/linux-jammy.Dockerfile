FROM --platform=linux/amd64 ubuntu:22.04@sha256:b000e69a50ff940390233025e7a337fb8469b509e2334fa4d018ac30f3e18cdb

ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates curl git zip unzip pkg-config software-properties-common build-essential \
    autoconf autoconf-archive automake libtool make bison flex python3 patchelf binutils \
    libicu-dev libssl-dev libkrb5-3 zlib1g-dev && \
    add-apt-repository -y ppa:ubuntu-toolchain-r/test && apt-get update && \
    apt-get install -y --no-install-recommends \
      gcc-16=16-20260315-1ubuntu1~22~ppa1 g++-16=16-20260315-1ubuntu1~22~ppa1 && \
    rm -rf /var/lib/apt/lists/*

RUN set -eux; \
    curl --fail --location --retry 2 https://github.com/Kitware/CMake/releases/download/v4.5.1/cmake-4.5.1-linux-x86_64.tar.gz -o /tmp/cmake.tar.gz; \
    echo '83b71181fb62b4fe8f26067a9321448572e7a43bd04ff6c7f54a24c33698f16d  /tmp/cmake.tar.gz' | sha256sum --check; \
    mkdir -p /opt/cmake; tar -xzf /tmp/cmake.tar.gz -C /opt/cmake --strip-components=1; rm /tmp/cmake.tar.gz; \
    curl --fail --location --retry 2 https://github.com/PowerShell/PowerShell/releases/download/v7.7.0/powershell-7.7.0-linux-x64.tar.gz -o /tmp/pwsh.tar.gz; \
    echo 'c89d9c682d2c403dfe726f3df948e359675235a5bd6fab535776de69729ca0cb  /tmp/pwsh.tar.gz' | sha256sum --check; \
    mkdir -p /opt/pwsh; tar -xzf /tmp/pwsh.tar.gz -C /opt/pwsh; chmod +x /opt/pwsh/pwsh; rm /tmp/pwsh.tar.gz; \
    curl --fail --location --retry 2 https://github.com/ninja-build/ninja/releases/download/v1.12.1/ninja-linux.zip -o /tmp/ninja.zip; \
    echo '6f98805688d19672bd699fbbfa2c2cf0fc054ac3df1f0e6a47664d963d530255  /tmp/ninja.zip' | sha256sum --check; \
    mkdir -p /opt/ninja; unzip -q /tmp/ninja.zip -d /opt/ninja; chmod +x /opt/ninja/ninja; rm /tmp/ninja.zip

ENV PATH="/opt/cmake/bin:/opt/ninja:/opt/pwsh:${PATH}"
ENV CC=gcc-16 CXX=g++-16 VCPKG_MAX_CONCURRENCY=2 LC_ALL=C.UTF-8 TSDUCK=/usr
ENV QVN_CONTAINER_DIGEST=sha256:b000e69a50ff940390233025e7a337fb8469b509e2334fa4d018ac30f3e18cdb

RUN set -eux; \
    git clone --filter=blob:none --no-checkout https://github.com/nickayl/tsduck.git /tmp/tsduck; \
    git -C /tmp/tsduck checkout --detach 9c599d7672e22e89954a37295a604e49efea3b52; \
    test "$(git -C /tmp/tsduck rev-parse HEAD)" = 9c599d7672e22e89954a37295a604e49efea3b52; \
    cd /tmp/tsduck; \
    make -j2 CC=gcc-16 CXX=g++-16 NODEKTEC=1 NODTAPI=1 NOHIDES=1 NOVATEK=1 NOCURL=1 NOPCSC=1 NOOPENSSL=1 NOZLIB=1 NOSRT=1 NORIST=1 NOJAVA=1 NOPYTHON=1 NOEDITLINE=1 NOHWACCEL=1; \
    make install CC=gcc-16 CXX=g++-16 NODEKTEC=1 NODTAPI=1 NOHIDES=1 NOVATEK=1 NOCURL=1 NOPCSC=1 NOOPENSSL=1 NOZLIB=1 NOSRT=1 NORIST=1 NOJAVA=1 NOPYTHON=1 NOEDITLINE=1 NOHWACCEL=1; \
    ldconfig; cd /; rm -rf /tmp/tsduck
WORKDIR /src
