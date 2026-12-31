#!/bin/sh
# Builds the browser version and packs it for upload:
#   sh web/release.sh [OUTPUT_DIR]
# Needs Linux (or WSL) with emscripten (emcc in the PATH), cmake, make, zip
# and ffmpeg, which shrinks the sound effects from 23 MB to 3 MB.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/.." && pwd)
out=${1:-$root/build/web}
mkdir -p "$out"
out=$(cd "$out" && pwd)

# Only what the game loads, sound effects as .ogg.
rm -rf "$out/assets"
mkdir -p "$out/assets"
(cd "$root/assets" && find . -type f \( -name '*.glb' -o -name '*.png' -o -name '*.ogg' -o -name '*.wav' -o -name '*.fnt' -o -name '*.txt' \) -print0 \
    | tar cf - --null -T -) | tar xf - -C "$out/assets"
for wav in "$out"/assets/audio/sfx/*.wav; do
    ffmpeg -nostdin -v error -i "$wav" -c:a libvorbis -q:a 5 "${wav%.wav}.ogg"
    rm "$wav"
done

emcmake cmake -S "$root" -B "$out/build" -DCMAKE_BUILD_TYPE=Release -DPOLYGAME_BUILD_TESTS=OFF \
    -DPOLYGAME_WEB_ASSETS="$out/assets" ${POLYGAME_CMAKE_ARGS:-}
cmake --build "$out/build" -j "$(nproc)"

version=$(sed -n 's/^#define SIM_VERSION  *\([0-9]*\)u.*/\1/p' "$root/src/sim/sim.h")
name=polygame-web-$version
rm -rf "${out:?}/$name" "$out/$name.zip"
mkdir -p "$out/$name/polygame"
cp "$out/build/index.html" "$out/build/index.js" "$out/build/index.wasm" "$out/build/index.data" "$here/config.js" "$out/$name/polygame/"
cp "$here/LIESMICH.md" "$here/Caddyfile" "$here/nginx.conf" "$here/compose.yaml" "$here/Caddyfile.docker" "$out/$name/"
chmod -R u=rwX,go=rX "$out/$name"   # a web server that runs as another user reads them too
(cd "$out" && zip -qr "$name.zip" "$name")
echo "$out/$name.zip"
