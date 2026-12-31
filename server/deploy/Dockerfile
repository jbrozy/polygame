# From the project folder (the one with CMakeLists.txt):
#   docker build -f server/deploy/Dockerfile -t polygame-server .
FROM debian:trixie-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends gcc libc6-dev cmake make && rm -rf /var/lib/apt/lists/*
WORKDIR /polygame
COPY CMakeLists.txt ./
COPY src ./src
COPY server ./server
COPY assets/quests ./assets/quests
RUN cmake -S . -B /build -DPOLYGAME_BUILD_GAME=OFF -DPOLYGAME_BUILD_TESTS=OFF -DPOLYGAME_BUILD_SERVER=ON -DCMAKE_BUILD_TYPE=Release \
 && cmake --build /build -j --target polygame_server polygame_net_cli \
 && cmake --install /build --prefix /out

FROM debian:trixie-slim
RUN useradd --system --uid 7777 polygame && install -d -o polygame -g polygame -m 700 /data
COPY --from=build /out/ /usr/local/
USER polygame
VOLUME /data
EXPOSE 7777/tcp
ENTRYPOINT ["polygame_server", "--data", "/data"]
