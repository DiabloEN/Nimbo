# macOS additions

The application retains the original Nimbo third-party notices and license texts.
The local macOS package adds OpenSSL 3.5.4 (Apache-2.0, bundled license), Apple
system frameworks (linked from macOS), and WABT 1.0.39 wasm2c runtime
(Apache-2.0). Original OpenH264, MediaPipe, SIMDe, RNNoise, GTCRN, Qt, LiveKit and
FFmpeg versions/notices remain in Contents/Resources/licenses. Build-only Node,
Python, CMake and Ninja are not distributed in Nimbo.app.

Upstream runtime sources: https://github.com/WebAssembly/wabt/tree/1.0.39/wasm2c
The Apache-2.0 license text is included as licenses/MediaPipe-Apache-2.0.txt.
Local macOS dependency URLs and checksums are recorded in
windows-client/scripts/macos-dependencies.json.

The Qt 6.8.3 FFmpeg multimedia plugin includes a local camera lifetime fix:
stop capture, detach the delegate, drain and release its dispatch queue before
destroying camera state. ARM-only build exclusions are also applied to Qt's
x86 SIMD targets. The applied diff is bundled as licenses/Qt-macOS-camera.patch.
`scripts/patch-qt-macos-camera.py` downloads the exact upstream sources with
SHA-256 verification and rebuilds this plugin against the unchanged Qt SDK.
Qt source: https://github.com/qt/qtmultimedia/tree/v6.8.3
The plugin retains Qt's LGPL-3.0 licensing and can be rebuilt/replaced independently.

The Qt 6.8.3 Cocoa platform plugin releases unused spare IOSurface buffers after
painting becomes idle, retaining the submitted frame and normal buffering during
animation. The diff is included as licenses/Qt-macOS-backingstore.patch; the
reproducible builder is scripts/patch-qt-macos-backingstore.py. This changes owned
buffer lifetime; it does not purge the allocator or force single-buffer rendering.
Qt source: https://github.com/qt/qtbase/tree/v6.8.3 (LGPL-3.0).
