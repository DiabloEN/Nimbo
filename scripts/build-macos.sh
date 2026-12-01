#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
export PATH="$ROOT/.tools/python/bin:$ROOT/.tools/node-v22.21.1-darwin-arm64/bin:$PATH"
export LANG=en_US.UTF-8 LC_ALL=en_US.UTF-8
python "$ROOT/scripts/patch-qt-macos-camera.py"
python "$ROOT/scripts/patch-qt-macos-backingstore.py"
cmake -S "$ROOT/windows-client" -B "$ROOT/build-macos" -G Ninja \
  -DNIMBO_MEDIA=ON -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 -DCMAKE_PREFIX_PATH="$ROOT/.tools/qt" \
  -DNIMBO_LIVEKIT_ROOT="$ROOT/.tools/livekit/livekit-sdk-macos-arm64-1.12.3" \
  -DOPENSSL_ROOT_DIR="$ROOT/.tools/openssl" -DOPENSSL_USE_STATIC_LIBS=TRUE \
  -DDSP="$ROOT/.tools/package/dist"
cmake --build "$ROOT/build-macos" --parallel 6
python "$ROOT/windows-client/scripts/package-macos.py"
