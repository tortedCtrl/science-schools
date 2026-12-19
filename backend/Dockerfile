FROM gcc:15.1-bookworm AS builder

ENV DEBIAN_FRONTEND=noninteractive VCPKG_ROOT=/opt/vcpkg VCPKG_FORCE_SYSTEM_BINARIES=1 VCPKG_BUILD_TYPE=release

# bookworm ships CMake 3.25, so take a newer one from backports.
RUN echo "deb http://deb.debian.org/debian bookworm-backports main" \
        > /etc/apt/sources.list.d/bookworm-backports.list \
    && apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates \
        cmake/bookworm-backports \
        curl \
        libgomp1 \
        git \
        ninja-build \
        pkg-config \
        tar \
        unzip \
        zip \
        python3 \
        bison \
        flex \
        ccache \
    && git clone --depth 1 https://github.com/microsoft/vcpkg.git "$VCPKG_ROOT" \
    && "$VCPKG_ROOT/bootstrap-vcpkg.sh" -disableMetrics \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src

# Кэширование библиотек
COPY vcpkg.json .
RUN --mount=type=cache,target=/root/.cache/vcpkg \
    echo "cmake_minimum_required(VERSION 3.30)\nproject(dummy LANGUAGES C CXX)" > CMakeLists.txt \
    && cmake -G Ninja -B build -S . \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_MAKE_PROGRAM=/usr/bin/ninja \
        -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"

RUN git clone --depth 1 https://github.com/snap-stanford/snap.git /opt/snap \
    && make -C /opt/snap/examples/bigclam -j4 \
        LDFLAGS="-static-libstdc++ -static-libgcc"
# Сборка кода
COPY . .

RUN --mount=type=cache,target=/root/.ccache \
    cmake -G Ninja -B build -S . \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_MAKE_PROGRAM=/usr/bin/ninja \
        -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
        -DSTATIC_RUNTIME=ON \
        -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
        -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    && cmake --build build \
    && find /usr/local /usr -name 'libgomp.so.1' -exec cp {} /tmp/libgomp.so.1 \; -quit

RUN mkdir -p /var/lib/science-schools/snapshot \
    && chown -R 65532:65532 /var/lib/science-schools
# Образ для исполнения
FROM gcr.io/distroless/cc-debian12 AS runtime

COPY --from=builder --chown=65532:65532 \
    /var/lib/science-schools \
    /var/lib/science-schools

COPY --from=builder /tmp/libgomp.so.1 /usr/lib/x86_64-linux-gnu/
COPY --from=builder /opt/snap/examples/bigclam/bigclam /usr/local/bin/bigclam

USER nonroot

COPY --from=builder /src/build/graphchi_worker /usr/local/bin/graphchi_worker
COPY --from=builder /src/build/backend_server /usr/local/bin/backend_server
COPY --from=builder /src/config.json /etc/science-schools/config.json
ENV CONFIG_PATH=/etc/science-schools/config.json

ENTRYPOINT ["/usr/local/bin/backend_server"]
