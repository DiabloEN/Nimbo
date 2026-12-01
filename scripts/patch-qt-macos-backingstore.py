#!/usr/bin/env python3
"""Build the Qt 6.8.3 Cocoa backing-store fix against the existing macOS SDK."""

import hashlib
import json
import os
import re
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
QT_VERSION = "6.8.3"
WORK = ROOT / ".tools/qt-backingstore-patch"
QT = ROOT / ".tools/qt"
SOURCE = WORK / f"qtbase-{QT_VERSION}"
URL = f"https://codeload.github.com/qt/qtbase/tar.gz/refs/tags/v{QT_VERSION}"
SHA256 = "cea5c8f2c20d9cbd684f8a402721e63b87a2886e906f6ec7e0f7e1ff69c83206"
PATCH = ROOT / "scripts/patch-qt-macos-backingstore.patch"

# Use Qt's Cocoa CMake target with the same SDK features and cursor resources.
# The patched target name avoids colliding with the imported SDK plugin target.
CMAKE = f"""\
cmake_minimum_required(VERSION 3.21)
project(NimboQtCocoaPatch VERSION {QT_VERSION} LANGUAGES C CXX OBJCXX)
find_package(Qt6 {QT_VERSION} EXACT REQUIRED CONFIG COMPONENTS BuildInternals Core Gui)
qt_internal_project_setup()
qt_build_repo_begin()
set(QT_QPA_PLATFORMS cocoa)
foreach(FRAMEWORK IN ITEMS AppKit Carbon CoreServices CoreVideo IOKit IOSurface Metal QuartzCore UniformTypeIdentifiers)
    find_library(FW${{FRAMEWORK}} ${{FRAMEWORK}} REQUIRED)
endforeach()
add_subdirectory("${{QTBASE_SOURCE_DIR}}/src/plugins/platforms/cocoa" cocoa)
# Newer Clang diagnoses casts in the original Qt source.
qt_skip_warnings_are_errors(NimboQCocoaIntegrationPlugin)
qt_build_repo_end()
"""


def run(*args, cwd=WORK):
    subprocess.run([str(arg) for arg in args], cwd=cwd, check=True)


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    WORK.mkdir(parents=True, exist_ok=True)
    os.environ["PATH"] = str(ROOT / ".tools/python/bin") + os.pathsep + os.environ["PATH"]
    os.environ["LANG"] = os.environ["LC_ALL"] = "en_US.UTF-8"
    archive = WORK / f"{SOURCE.name}.tar.gz"
    if not archive.is_file():
        part = archive.with_suffix(".part")
        run("curl", "--fail", "--location", "--retry", "3", URL, "-o", part)
        if sha256(part) != SHA256:
            raise RuntimeError(f"Checksum mismatch: {part}")
        part.replace(archive)
    if sha256(archive) != SHA256:
        raise RuntimeError(f"Checksum mismatch: {archive}")
    if not SOURCE.is_dir():
        run("tar", "-xf", archive)

    patch_args = ["-p1", "-i", str(PATCH)]
    applied = subprocess.run(
        ["patch", "--dry-run", "--force", "--reverse", *patch_args],
        cwd=SOURCE,
        check=False,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    if applied.returncode != 0:
        run("patch", "--batch", "--forward", *patch_args, cwd=SOURCE)

    project = WORK / "wrapper"
    project.mkdir(exist_ok=True)
    (project / "CMakeLists.txt").write_text(CMAKE)
    build = WORK / "build"
    run(
        "cmake",
        "-S",
        project,
        "-B",
        build,
        "-G",
        "Ninja",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_OSX_ARCHITECTURES=arm64",
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=14.0",
        f"-DCMAKE_PREFIX_PATH={QT}",
        f"-DQTBASE_SOURCE_DIR={SOURCE}",
        # Command Line Tools provides the SDK but not an Xcode.app version.
        "-DQT_FORCE_WARN_APPLE_SDK_AND_XCODE_CHECK=ON",
        "-DQT_GENERATE_SBOM=OFF",
    )
    run("cmake", "--build", build, "--target", "NimboQCocoaIntegrationPlugin", "--parallel", "6")
    output = WORK / "output"
    output.mkdir(exist_ok=True)
    plugin = output / "libqcocoa.dylib"
    shutil.copy2(build / "plugins/platforms/libqcocoa.dylib", plugin)
    loads = subprocess.check_output(["otool", "-l", str(plugin)], text=True)
    for rpath in re.findall(r"cmd LC_RPATH\s+cmdsize \d+\s+path (.*?) \(offset", loads):
        run("install_name_tool", "-delete_rpath", rpath, plugin)
    run("install_name_tool", "-add_rpath", "@loader_path/../../Frameworks", plugin)
    run("codesign", "--force", "--sign", "-", plugin)
    archs = subprocess.check_output(["lipo", "-archs", str(plugin)], text=True).strip()
    if archs != "arm64":
        raise RuntimeError(f"Expected an ARM64-only Cocoa plugin, got {archs}")
    shutil.copy2(PATCH, output / PATCH.name)
    manifest = {
        "qt_version": QT_VERSION,
        "architecture": archs,
        "plugin_sha256": sha256(plugin),
        "patch_sha256": sha256(PATCH),
        "source": {"url": URL, "sha256": SHA256},
    }
    (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Built isolated plugin: {plugin}")


if __name__ == "__main__":
    main()
