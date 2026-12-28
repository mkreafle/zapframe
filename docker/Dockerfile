# Zapframe Recorder: records television on a server. Build from the top folder:
#   docker build -f docker/Dockerfile -t zapframe-recorder .
FROM ubuntu:26.04 AS build
RUN apt-get update && apt-get install -y --no-install-recommends g++ cmake ninja-build pkgconf git ca-certificates \
        qt6-base-dev libavformat-dev libavcodec-dev libavutil-dev zlib1g-dev
RUN git clone -q --depth 1 -b libsmb2-6.2 https://github.com/sahlberg/libsmb2.git /smb2 \
    && test "$(git -C /smb2 rev-parse HEAD)" = d67e213a5c4e7e4969fd81f0b95e4ca5831fbba1 \
    && cmake -S /smb2 -B /smb2/b -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
        -DENABLE_LIBKRB5=OFF -DENABLE_GSSAPI=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_INSTALL_PREFIX=/usr/local \
    && cmake --build /smb2/b --target install
COPY CMakeLists.txt /src/
COPY src /src/src
COPY tests /src/tests
RUN PKG_CONFIG_PATH=/usr/local/lib/pkgconfig:/usr/local/lib/$(uname -m)-linux-gnu/pkgconfig \
    cmake -S /src -B /b -G Ninja -DCMAKE_BUILD_TYPE=Release -DZAPFRAME_APP=OFF && cmake --build /b --target zapframe-recorder && strip /b/zapframe-recorder

FROM ubuntu:26.04
RUN apt-get update && apt-get install -y --no-install-recommends libqt6core6t64 libqt6network6 libqt6concurrent6 \
        libavformat62 libavcodec62 libavutil60 zlib1g ca-certificates tzdata && rm -rf /var/lib/apt/lists/*
COPY --from=build /b/zapframe-recorder /usr/local/bin/
COPY docker/start.sh /usr/local/bin/start.sh
ENV LANG=C.UTF-8
VOLUME /config /recordings
EXPOSE 47853/tcp 47853/udp
ENTRYPOINT ["/bin/sh", "/usr/local/bin/start.sh"]
LABEL org.opencontainers.image.title="Zapframe Recorder" org.opencontainers.image.description="Records live TV on a server for Zapframe" \
    org.opencontainers.image.source="https://github.com/mkreafle/zapframe" org.opencontainers.image.version="1.7.0" org.opencontainers.image.licenses="GPL-3.0-or-later"
