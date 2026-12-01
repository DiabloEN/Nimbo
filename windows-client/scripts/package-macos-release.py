#!/usr/bin/env python3
"""Archive an existing signed ARM64 bundle without rebuilding or changing it."""

import argparse
import hashlib
import json
import os
import plistlib
import re
import stat
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MACH_MAGICS = {
    b"\xcf\xfa\xed\xfe",
    b"\xfe\xed\xfa\xcf",
    b"\xca\xfe\xba\xbe",
    b"\xbe\xba\xfe\xca",
    b"\xca\xfe\xba\xbf",
    b"\xbf\xba\xfe\xca",
}


def command(*args, check=True):
    result = subprocess.run([str(x) for x in args], capture_output=True, text=True, check=False)
    if check and result.returncode:
        raise RuntimeError(f"{args[0]}: {result.stderr.strip()}")
    return result


def sha256(path):
    with path.open("rb") as stream:
        digest = hashlib.sha256()
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
        return digest.hexdigest()


def inventory(app):
    result = {}
    for path in sorted(app.rglob("*")):
        relative = str(path.relative_to(app))
        mode = stat.S_IMODE(path.lstat().st_mode)
        if path.is_symlink():
            if not path.resolve().is_relative_to(app.resolve()):
                raise RuntimeError(f"External symlink: {relative}")
            result[relative] = {"link": os.readlink(path), "mode": mode}
        elif path.is_file():
            if path.suffix.lower() in {
                ".nimbo",
                ".p12",
                ".pfx",
                ".key",
                ".pem",
                ".keychain",
                ".keychain-db",
                ".sqlite",
                ".db",
            } or path.name in {".DS_Store", ".env", "identity.password"}:
                raise RuntimeError(f"Unexpected private/development file: {relative}")
            result[relative] = {"sha256": sha256(path), "bytes": path.stat().st_size, "mode": mode}
        elif not path.is_dir():
            raise RuntimeError(f"Unsupported bundle entry: {relative}")
    return result


def binaries(app):
    result = {}
    for path in sorted(app.rglob("*")):
        if not path.is_file() or path.is_symlink():
            continue
        with path.open("rb") as stream:
            if stream.read(4) not in MACH_MAGICS:
                continue
        archs = command("/usr/bin/lipo", "-archs", path).stdout.split()
        if archs != ["arm64"]:
            raise RuntimeError(f"Not ARM64-only: {path.name}: {archs}")
        for line in command("/usr/bin/otool", "-L", path).stdout.splitlines()[1:]:
            dep = line.strip().split(" (")[0]
            if dep.startswith("/") and not dep.startswith(("/System/Library/", "/usr/lib/")):
                raise RuntimeError(f"External dependency: {path.name}: {dep}")
        build = command("/usr/bin/vtool", "-show-build", path).stdout
        result[str(path.relative_to(app))] = {
            "architectures": archs,
            "minimumOSMetadata": re.findall(r"\bminos\s+(\S+)", build),
        }
    if not result:
        raise RuntimeError("No Mach-O binaries found")
    return result


def signature(path):
    output = command("/usr/bin/codesign", "-dv", "--verbose=4", path).stderr
    return [
        line
        for line in output.splitlines()
        if line.startswith(
            (
                "Identifier=",
                "Authority=",
                "TeamIdentifier=",
                "CDHash=",
                "Signed Time=",
                "Timestamp=",
            )
        )
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", type=Path, default=ROOT.parent / "dist/Nimbo.app")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    app = args.app.resolve(strict=True)
    if app.name != "Nimbo.app":
        raise RuntimeError("Expected Nimbo.app")
    info = plistlib.loads((app / "Contents/Info.plist").read_bytes())
    version = info["CFBundleShortVersionString"]
    if (
        not re.fullmatch(r"\d+\.\d+\.\d+", version)
        or info["CFBundleIdentifier"] != "com.nimbo.desktop"
    ):
        raise RuntimeError("Unexpected bundle identity/version")
    output = (args.output or ROOT.parent / f"dist/releases/macOS-v{version}").resolve()
    if output.is_relative_to(app):
        raise RuntimeError("Release output must be outside the application")
    output.mkdir(parents=True, exist_ok=True)
    name = f"Nimbo-{version}-macOS-arm64.zip"
    targets = [output / name, output / "SHA256SUMS", output / "Nimbo-macOS-manifest.json"]
    if any(path.exists() for path in targets):
        raise RuntimeError("Release output already exists; choose a fresh directory")
    before = inventory(app)
    command("/usr/bin/codesign", "--verify", "--deep", "--strict", app)
    helper = app / "Contents/Helpers/NimboKeychain"
    command("/usr/bin/codesign", "--verify", "--strict", helper)
    binary_report = binaries(app)
    with tempfile.TemporaryDirectory(prefix=".macOS-release-", dir=output) as temp:
        temp = Path(temp)
        archive = temp / name
        command("/usr/bin/ditto", "-c", "-k", "--sequesterRsrc", "--keepParent", app, archive)
        extracted = temp / "extracted"
        command("/usr/bin/ditto", "-x", "-k", archive, extracted)
        restored = extracted / "Nimbo.app"
        if inventory(restored) != before or inventory(app) != before:
            raise RuntimeError(
                "Bundle changed during packaging or extraction changed content/modes/links"
            )
        command("/usr/bin/codesign", "--verify", "--deep", "--strict", restored)
        command(
            "/usr/bin/codesign", "--verify", "--strict", restored / "Contents/Helpers/NimboKeychain"
        )
        if binaries(restored) != binary_report:
            raise RuntimeError("Extracted binary metadata differs")
        assessment = command(
            "/usr/sbin/spctl", "--assess", "--type", "execute", "--verbose=4", restored, check=False
        )
        staple = command("/usr/bin/xcrun", "stapler", "validate", restored, check=False)
        report = {
            "version": version,
            "platform": "macOS",
            "architecture": "arm64",
            "archive": name,
            "archiveSHA256": sha256(archive),
            "archiveBytes": archive.stat().st_size,
            "configuredMinimumOS": info.get("LSMinimumSystemVersion"),
            "compatibility": "Tested on macOS 15.3 (24D60), Apple Silicon. macOS 14 unverified. Dependency minimum-OS metadata is inconsistent; see macOS/README.md.",
            "signature": signature(restored),
            "keychainHelperSignature": signature(restored / "Contents/Helpers/NimboKeychain"),
            "verification": {
                "codesignDeepStrict": True,
                "helperCodesignStrict": True,
                "extractedInventoryMatches": True,
                "sourceBundleUnchanged": True,
                "arm64Only": True,
            },
            "gatekeeper": {
                "exitCode": assessment.returncode,
                "accepted": assessment.returncode == 0,
            },
            "stapledNotarizationTicket": staple.returncode == 0,
            "binaries": binary_report,
            "bundleInventory": before,
        }
        manifest = temp / "Nimbo-macOS-manifest.json"
        manifest.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
        sums = temp / "SHA256SUMS"
        sums.write_text(f"{sha256(archive)}  {name}\n{sha256(manifest)}  {manifest.name}\n")
        for path in (archive, manifest, sums):
            path.rename(output / path.name)
    print(
        json.dumps(
            {
                "archive": str(output / name),
                "sha256": report["archiveSHA256"],
                "bytes": report["archiveBytes"],
                "binaries": len(binary_report),
                "gatekeeperAccepted": report["gatekeeper"]["accepted"],
                "notarizationTicket": report["stapledNotarizationTicket"],
            },
            indent=2,
        )
    )


if __name__ == "__main__":
    main()
