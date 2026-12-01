#!/usr/bin/env python3
"""Build the Qt 6.8.3 camera lifetime fix without replacing the installed SDK.

Run after bootstrap-macos.sh. Output: .tools/qt-camera-patch/output/
The upstream sources, license files and applied patch remain in the work folder.
Only FFmpeg headers are configured; existing Qt SDK FFmpeg binaries are linked.
"""

import hashlib
import json
import os
import re
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / ".tools/qt-camera-patch"
QT = ROOT / ".tools/qt"
SOURCES = WORK / "qtmultimedia-6.8.3"
FFMPEG = WORK / "ffmpeg-7.1"
SHADERS = WORK / "shadertools"
BUILD = WORK / "build"
PATCH = ROOT / "scripts/patch-qt-macos-camera.patch"

DOWNLOADS = {
    "qtmultimedia-6.8.3.tar.gz": (
        "https://codeload.github.com/qt/qtmultimedia/tar.gz/refs/tags/v6.8.3",
        "e8b96dc1b5cc541a870a4bcd3d1011e841e59d3a4fb8fbd104a8f0a3d3d1cd42",
    ),
    "ffmpeg-7.1.tar.xz": (
        "https://ffmpeg.org/releases/ffmpeg-7.1.tar.xz",
        "40973d44970dbc83ef302b0609f2e74982be2d85916dd2ee7472d30678a7abe6",
    ),
    "qtshadertools.7z": (
        (
            "https://mirrors.dotsrc.org/qtproject/online/qtsdkrepository/"
            "mac_x64/desktop/qt6_683/qt6_683/qt.qt6.683.addons.qtshadertools.clang_64/"
            "6.8.3-0-202503201723qtshadertools-MacOS-MacOS_14-Clang-MacOS-MacOS_14-X86_64-ARM64.7z"
        ),
        "89718349bad70845f023012f426e984f08d2e67c7721d82545b120a93eda63c7",
    ),
}


def run(*args, cwd=WORK):
    subprocess.run([str(x) for x in args], cwd=cwd, check=True)


def main():
    WORK.mkdir(parents=True, exist_ok=True)
    os.environ["PATH"] = str(ROOT / ".tools/python/bin") + os.pathsep + os.environ["PATH"]
    os.environ["LANG"] = os.environ["LC_ALL"] = "en_US.UTF-8"
    for name, (url, expected) in DOWNLOADS.items():
        path = WORK / name
        if not path.exists():
            part = path.with_suffix(path.suffix + ".part")
            run("curl", "--fail", "--location", "--retry", "3", url, "-o", part)
            if hashlib.sha256(part.read_bytes()).hexdigest() != expected:
                raise RuntimeError(f"Checksum mismatch: {part}")
            part.replace(path)
        if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            raise RuntimeError(f"Checksum mismatch: {path}")

    for archive, target, dest in [
        ("qtmultimedia-6.8.3.tar.gz", SOURCES, WORK),
        ("ffmpeg-7.1.tar.xz", FFMPEG, WORK),
        ("qtshadertools.7z", SHADERS / "bin/qsb", SHADERS),
    ]:
        if not target.exists():
            dest.mkdir(parents=True, exist_ok=True)
            run("tar", "-xf", WORK / archive, "-C", dest)

    # Keep the existing Qt SDK untouched, including its multimedia plugin.
    for framework in (QT / "lib").glob("Qt*.framework"):
        link = SHADERS / "lib" / framework.name
        if not link.exists():
            link.symlink_to(framework, target_is_directory=True)
    sdk = WORK / "ffmpeg-sdk"
    sdk.mkdir(exist_ok=True)
    # Do not expose FFmpeg's root VERSION file as C++ <version> on macOS.
    include = sdk / "include"
    include.mkdir(exist_ok=True)
    for name in ["libavcodec", "libavformat", "libavutil", "libswresample", "libswscale"]:
        link = include / name
        if not link.exists():
            link.symlink_to(FFMPEG / name, target_is_directory=True)
    for name, target in [("lib", QT / "lib")]:
        link = sdk / name
        if not link.exists():
            link.symlink_to(target, target_is_directory=True)
    if not (FFMPEG / "libavutil/avconfig.h").exists():
        run(
            "./configure",
            "--disable-everything",
            "--disable-programs",
            "--disable-doc",
            "--disable-x86asm",
            "--arch=arm64",
            "--target-os=darwin",
            cwd=FFMPEG,
        )

    already_applied = (
        subprocess.run(
            ["patch", "--dry-run", "--reverse", "-p1", "-i", str(PATCH)],
            cwd=SOURCES,
            check=False,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        ).returncode
        == 0
    )
    if not already_applied:
        run("patch", "--batch", "--forward", "-p1", "-i", PATCH, cwd=SOURCES)

    run(
        "cmake",
        "-S",
        SOURCES,
        "-B",
        BUILD,
        "-G",
        "Ninja",
        "-DCMAKE_BUILD_TYPE=Release",
        # Clang in the newer Command Line Tools diagnoses this old Qt source.
        "-DCMAKE_CXX_FLAGS=-Wno-error=perf-constraint-implies-noexcept -Wno-error=vla-cxx-extension",
        "-DCMAKE_OBJCXX_FLAGS=-Wno-error=vla-cxx-extension",
        "-DCMAKE_OSX_ARCHITECTURES=arm64",
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=14.0",
        f"-DCMAKE_PREFIX_PATH={QT};{SHADERS}",
        f"-DQt6ShaderTools_DIR={SHADERS}/lib/cmake/Qt6ShaderTools",
        f"-DQt6ShaderToolsTools_DIR={SHADERS}/lib/cmake/Qt6ShaderToolsTools",
        f"-DFFMPEG_DIR={sdk}",
        "-DQT_BUILD_TESTS=OFF",
        "-DQT_BUILD_EXAMPLES=OFF",
        "-DQT_GENERATE_SBOM=OFF",
        "-DQT_DEPLOY_FFMPEG=OFF",
        # Command Line Tools provides the SDK but not an Xcode.app version.
        "-DQT_FORCE_WARN_APPLE_SDK_AND_XCODE_CHECK=ON",
    )
    run("cmake", "--build", BUILD, "--target", "QFFmpegMediaPlugin", "--parallel", "6")
    output = WORK / "output"
    output.mkdir(exist_ok=True)
    plugin = output / "libffmpegmediaplugin.dylib"
    shutil.copy2(BUILD / "plugins/multimedia/libffmpegmediaplugin.dylib", plugin)
    load_commands = subprocess.check_output(["otool", "-l", str(plugin)], text=True)
    for rpath in re.findall(r"cmd LC_RPATH\s+cmdsize \d+\s+path (.*?) \(offset", load_commands):
        run("install_name_tool", "-delete_rpath", rpath, plugin)
    # Never accidentally load the temporary rebuilt QtMultimedia framework.
    run("install_name_tool", "-add_rpath", "@loader_path/../../Frameworks", plugin)
    run("codesign", "--force", "--sign", "-", plugin)
    architecture = subprocess.check_output(["lipo", "-archs", str(plugin)], text=True).strip()
    if architecture != "arm64":
        raise RuntimeError(f"Expected an ARM64-only plugin, got {architecture}")
    shutil.copy2(PATCH, output / PATCH.name)
    manifest = {
        "qt_version": "6.8.3",
        "ffmpeg_headers_version": "7.1",
        "architecture": architecture,
        "plugin_sha256": hashlib.sha256(plugin.read_bytes()).hexdigest(),
        "patch_sha256": hashlib.sha256(PATCH.read_bytes()).hexdigest(),
        "sources": {name: {"url": url, "sha256": sha} for name, (url, sha) in DOWNLOADS.items()},
        "changes": "Camera queue teardown; ARM-only SIMD build flags",
    }
    (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Built isolated plugin: {plugin}\nInstalled SDK and Nimbo.app were not modified.")


if __name__ == "__main__":
    main()
