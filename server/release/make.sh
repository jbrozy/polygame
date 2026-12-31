#!/bin/sh
# Builds the server package: one archive with static binaries that run on any
# x86_64 Linux. Run on Linux (or WSL): sh server/release/make.sh [OUTPUT_DIR]
# Needs cmake, make and musl-tools.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out=${1:-$root/build/release}
mkdir -p "$out"
out=$(cd "$out" && pwd)

cmake -S "$root" -B "$out/build" -DCMAKE_C_COMPILER=musl-gcc -DCMAKE_EXE_LINKER_FLAGS=-static \
    -DPOLYGAME_BUILD_GAME=OFF -DPOLYGAME_BUILD_SERVER=ON -DPOLYGAME_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build "$out/build" -j "$(nproc)"
ctest --test-dir "$out/build" --output-on-failure

version=$(sed -n 's/^#define SIM_VERSION  *\([0-9]*\)u.*/\1/p' "$root/src/sim/sim.h")
name=polygame-server-$version-linux-x86_64
rm -rf "${out:?}/$name"
mkdir -p "$out/$name/docker/data"
cd "$out/$name"
install -m 755 "$out/build/server/polygame_server" "$out/build/server/polygame_net_cli" .
strip polygame_server polygame_net_cli
install -m 755 "$here/install.sh" .
install -m 644 "$here/LIESMICH.md" "$root/assets/quests/quests.txt" "$here/../deploy/polygame-server.service" .
install -m 644 "$here/Dockerfile" "$here/compose.yaml" docker/
cd "$out"
tar --owner=0 --group=0 --numeric-owner -czf "$name.tar.gz" "$name"
sha256sum "$name.tar.gz" > "$name.tar.gz.sha256"
echo "$out/$name.tar.gz"
