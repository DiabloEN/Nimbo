"""Bundle the native Apple Silicon client with original Windows UI assets."""

import argparse
import hashlib
import importlib.util
import json
import os
import shutil
import subprocess
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
CLIENT = ROOT / "windows-client"
TOOLS = ROOT / ".tools"


def run(*args, **kwargs):
    subprocess.run([str(x) for x in args], check=True, **kwargs)


def main():
    os.environ["PATH"] = (
        str(TOOLS / "node-v22.21.1-darwin-arm64/bin") + os.pathsep + os.environ["PATH"]
    )
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", type=Path, default=ROOT / "build-macos")
    parser.add_argument("--output", type=Path, default=ROOT.parent / "dist" / "Nimbo.app")
    args = parser.parse_args()
    app = args.output.resolve()
    if app.exists():
        if app.name != "Nimbo.app":
            raise ValueError("Refusing to replace non-Nimbo output")
        shutil.rmtree(app)
    app.parent.mkdir(parents=True, exist_ok=True)
    shutil.copytree(args.build / "Nimbo.app", app, symlinks=True)
    contents = app / "Contents"
    helpers = contents / "Helpers"
    helpers.mkdir(exist_ok=True)
    updater = args.build / "NimboUpdater"
    if not updater.is_file():
        raise RuntimeError("Build the NimboUpdater target before packaging")
    shutil.copy2(updater, helpers / "NimboUpdater")
    resources = contents / "Resources"
    resources.mkdir(exist_ok=True)
    frameworks = contents / "Frameworks"
    frameworks.mkdir(exist_ok=True)
    spec = importlib.util.spec_from_file_location(
        "windows_assets", CLIENT / "scripts/package-native-desktop.py"
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    module.assets(ROOT / "web", resources / "assets")
    shutil.copytree(CLIENT / "desktop/player", resources / "assets/player", dirs_exist_ok=True)
    asset_link = contents / "MacOS/assets"
    if not asset_link.exists():
        asset_link.symlink_to("../Resources/assets", target_is_directory=True)
    with Image.open(CLIENT / "desktop/nimbo.ico") as icon:
        icon.convert("RGBA").save(resources / "Nimbo.icns", format="ICNS")
    shutil.copytree(CLIENT / "licenses", resources / "licenses", dirs_exist_ok=True)
    shutil.copy2(CLIENT / "macos/THIRD_PARTY.md", resources / "MACOS-THIRD-PARTY.md")
    for src, name in [
        (ROOT / "LICENSE", "LICENSE"),
        (CLIENT / "desktop/THIRD_PARTY.md", "THIRD_PARTY.md"),
        (TOOLS / "openssl-3.5.4/LICENSE.txt", "licenses/OpenSSL-Apache-2.0.txt"),
        (ROOT / "web/src/assets/fonts/LICENSE.txt", "licenses/Roboto.txt"),
    ]:
        shutil.copy2(src, resources / name)
    sdk = TOOLS / "livekit/livekit-sdk-macos-arm64-1.12.3"
    for name in ("liblivekit.dylib", "liblivekit_ffi.dylib"):
        shutil.copy2(sdk / "lib" / name, frameworks / name)
    shutil.copy2(TOOLS / "mediapipe/libmediapipe.dylib", frameworks / "libmediapipe.dylib")
    run("install_name_tool", "-id", "@rpath/libmediapipe.dylib", frameworks / "libmediapipe.dylib")
    qt = TOOLS / "qt"
    run(qt / "bin/macdeployqt", app, "-always-overwrite", "-verbose=1")
    # Keep the pinned Qt ABI and original SDK, replacing only the camera backend
    # with the reproducible stop/detach/drain/release lifetime fix.
    camera_plugin = TOOLS / "qt-camera-patch/output/libffmpegmediaplugin.dylib"
    if not camera_plugin.is_file():
        raise RuntimeError("Run scripts/patch-qt-macos-camera.py before packaging")
    shutil.copy2(camera_plugin, contents / "PlugIns/multimedia/libffmpegmediaplugin.dylib")
    shutil.copy2(
        ROOT / "scripts/patch-qt-macos-camera.patch", resources / "licenses/Qt-macOS-camera.patch"
    )
    cocoa_plugin = TOOLS / "qt-backingstore-patch/output/libqcocoa.dylib"
    if not cocoa_plugin.is_file():
        raise RuntimeError("Run scripts/patch-qt-macos-backingstore.py before packaging")
    shutil.copy2(cocoa_plugin, contents / "PlugIns/platforms/libqcocoa.dylib")
    shutil.copy2(
        ROOT / "scripts/patch-qt-macos-backingstore.patch",
        resources / "licenses/Qt-macOS-backingstore.patch",
    )
    # The Qt SDK is universal; the delivered product contains only arm64 code.
    binaries = []
    for path in contents.rglob("*"):
        if not path.is_file() or path.is_symlink():
            continue
        with path.open("rb") as f:
            magic = f.read(4)
        if magic not in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe", b"\xca\xfe\xba\xbf"):
            continue
        archs = subprocess.check_output(["lipo", "-archs", str(path)], text=True).split()
        if "arm64" not in archs:
            raise RuntimeError(f"No arm64 code: {path}")
        if len(archs) > 1:
            tmp = path.with_name(path.name + ".arm64")
            run("lipo", path, "-thin", "arm64", "-output", tmp)
            tmp.chmod(path.stat().st_mode)
            tmp.replace(path)
        binaries.append(path)
    for path in binaries:
        deps = subprocess.check_output(["otool", "-L", str(path)], text=True).splitlines()[1:]
        for dep in deps:
            name = dep.strip().split(" (")[0]
            if name.startswith("/") and not name.startswith(("/System/Library/", "/usr/lib/")):
                raise RuntimeError(f"Unbundled dependency: {path}: {name}")
    # Signing is performed last, after binary thinning and install-name changes.
    for path in sorted(binaries, key=lambda p: len(p.parts), reverse=True):
        run("codesign", "--force", "--sign", "-", path)
    for path in sorted(contents.rglob("*.framework"), key=lambda p: len(p.parts), reverse=True):
        run("codesign", "--force", "--sign", "-", path)
    run(os.sys.executable, CLIENT / "scripts/sign-macos-local.py", "--prepare-helper", app, app)
    run("codesign", "--verify", "--deep", "--strict", app)
    manifest = {
        str(p.relative_to(resources / "assets")): hashlib.sha256(p.read_bytes()).hexdigest()
        for p in (resources / "assets").rglob("*")
        if p.is_file()
    }
    # External report leaves the verified application seal unchanged.
    (app.parent / "Nimbo-assets-sha256.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(app)


if __name__ == "__main__":
    main()
