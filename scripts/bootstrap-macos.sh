#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
export LANG=en_US.UTF-8 LC_ALL=en_US.UTF-8
python3 -m venv .tools/python
.tools/python/bin/pip install -r windows-client/scripts/requirements-macos.txt
.tools/python/bin/python scripts/fetch-macos-deps.py
cd .tools/openssl-3.5.4
./Configure darwin64-arm64-cc shared no-tests -mmacosx-version-min=14.0 --prefix="$ROOT/.tools/openssl"
make -j6
make install_sw
cd "$ROOT"
cp .tools/openssl/lib/libcrypto.3.dylib .tools/wabt-1.0.39/lib/
install_name_tool -change /opt/homebrew/opt/openssl@3/lib/libcrypto.3.dylib @executable_path/../lib/libcrypto.3.dylib .tools/wabt-1.0.39/bin/wasm2c
codesign --force --sign - .tools/wabt-1.0.39/bin/wasm2c
