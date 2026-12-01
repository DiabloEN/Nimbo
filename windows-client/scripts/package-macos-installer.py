#!/usr/bin/env python3
"""Build and inspect a current-user-only installer; never perform installation.

Apple's currentUserHome domain rebases /Applications to ~/Applications and runs
without root. No install scripts, bundle relocation, app launch, or signing-key
access are used. The existing app's local signature is preserved; the installer
itself is unsigned until a Developer ID Installer identity is available.
"""

import argparse
import importlib.util
import json
import plistlib
import re
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PACKAGE_ID = "com.nimbo.desktop.home"
INSTALLER_MINIMUM_OS = "15.3"
WELCOME = (
    "Nimbo для Apple Silicon\n\n"
    "Установщик поместит Nimbo в папку Программы вашего пользователя:\n"
    "~/Applications/Nimbo.app\n\n"
    "Перед обновлением завершите Nimbo. Ваши профили и настройки сохранятся.\n"
)
CONCLUSION = (
    "Nimbo установлено в ~/Applications/Nimbo.app.\n\n"
    "Откройте эту папку в Finder и запустите Nimbo. При первом запуске создайте профиль "
    "или импортируйте свой .nimbo.\n"
)
DOMAINS = {
    "enable_anywhere": "false",
    "enable_currentUserHome": "true",
    "enable_localSystem": "false",
}

spec = importlib.util.spec_from_file_location(
    "macos_release", Path(__file__).with_name("package-macos-release.py")
)
release = importlib.util.module_from_spec(spec)
spec.loader.exec_module(release)
command = release.command


def distribution(version, component):
    root = ET.Element("installer-gui-script", minSpecVersion="2")
    ET.SubElement(root, "title").text = "Nimbo"
    ET.SubElement(
        root,
        "options",
        customize="never",
        **{"require-scripts": "false", "hostArchitectures": "arm64"},
    )
    ET.SubElement(root, "domains", **DOMAINS)
    ET.SubElement(root, "welcome", file="welcome.txt", **{"mime-type": "text/plain"})
    ET.SubElement(root, "conclusion", file="conclusion.txt", **{"mime-type": "text/plain"})
    check = ET.SubElement(root, "volume-check")
    versions = ET.SubElement(check, "allowed-os-versions")
    ET.SubElement(versions, "os-version", min=INSTALLER_MINIMUM_OS)
    outline = ET.SubElement(root, "choices-outline")
    ET.SubElement(outline, "line", choice="nimbo")
    choice = ET.SubElement(
        root, "choice", id="nimbo", title="Nimbo", visible="false", start_selected="true"
    )
    ET.SubElement(choice, "pkg-ref", id=PACKAGE_ID)
    ET.SubElement(
        root, "pkg-ref", id=PACKAGE_ID, version=version, auth="none", onConclusion="none"
    ).text = component
    return root


def verify_expanded(expanded, before, binary_report):
    dist = ET.parse(expanded / "Distribution").getroot()
    if dist.find("domains").attrib != DOMAINS:
        raise RuntimeError("Installer domains changed")
    if dist.findall(".//script") or dist.findall(".//installation-check"):
        raise RuntimeError("Unexpected installation JavaScript")
    minimum = dist.find("volume-check/allowed-os-versions/os-version")
    if minimum is None or minimum.get("min") != INSTALLER_MINIMUM_OS:
        raise RuntimeError("Installer minimum OS changed")
    for tag, filename, content in (
        ("welcome", "welcome.txt", WELCOME),
        ("conclusion", "conclusion.txt", CONCLUSION),
    ):
        node = dist.find(tag)
        candidates = list((expanded / "Resources").rglob(filename))
        if (
            node is None
            or node.get("file") != filename
            or node.get("mime-type") != "text/plain"
            or len(candidates) != 1
            or candidates[0].read_text(encoding="utf-8") != content
        ):
            raise RuntimeError(f"Installer {tag} text/resource differs")
    parts = list(expanded.glob("*.pkg"))
    if len(parts) != 1:
        raise RuntimeError("Expected exactly one app component")
    part = parts[0]
    info = ET.parse(part / "PackageInfo").getroot()
    if info.get("identifier") != PACKAGE_ID or info.get("install-location") != "/Applications":
        raise RuntimeError("Unexpected component destination")
    if (
        info.findall(".//scripts/*")
        or info.findall(".//relocate/*")
        or info.get("relocatable") != "false"
        or (part / "Scripts").exists()
    ):
        raise RuntimeError("Scripts or bundle relocation must not be present")
    if info.findall("bundle-version/bundle"):
        raise RuntimeError("Version gating would interfere with explicit same-version updates")
    upgrades = info.findall("upgrade-bundle/bundle")
    if len(upgrades) != 1 or upgrades[0].get("id") != "com.nimbo.desktop":
        raise RuntimeError("Expected full application replacement")
    payload = part / "Payload"
    if sorted(path.name for path in payload.iterdir()) != ["Nimbo.app"]:
        raise RuntimeError("Payload must contain only Nimbo.app")
    restored = payload / "Nimbo.app"
    if release.inventory(restored) != before:
        raise RuntimeError("Extracted installer payload differs from the signed app")
    if release.binaries(restored) != binary_report:
        raise RuntimeError("Extracted binary metadata differs")
    command("/usr/bin/codesign", "--verify", "--deep", "--strict", restored)
    command(
        "/usr/bin/codesign", "--verify", "--strict", restored / "Contents/Helpers/NimboKeychain"
    )
    bom = command("/usr/bin/lsbom", "-f", "-l", "-s", part / "Bom").stdout.splitlines()
    expected = {"./Nimbo.app/" + path for path in before}
    # pkgbuild stores extended attributes in AppleDouble BOM entries; expand-full
    # restores them to their owning files/directories instead of leaving sidecars.
    metadata = set()
    for entry in set(bom) - expected:
        sidecar = Path(entry)
        owner = sidecar.with_name(sidecar.name[2:]) if sidecar.name.startswith("._") else None
        if owner is None or not (payload / owner).exists():
            raise RuntimeError(f"Unexpected BOM payload entry: {entry}")
        metadata.add(entry)
    if set(bom) - metadata != expected:
        raise RuntimeError("BOM does not cover the complete file/link inventory")
    return {
        "domains": dist.find("domains").attrib,
        "componentInstallLocation": info.get("install-location"),
        "resolvedDestination": "~/Applications/Nimbo.app",
        "bomFilesAndLinks": len(expected),
        "bomAppleDoubleMetadataEntries": len(metadata),
        "scriptsPresent": False,
        "bundleRelocation": False,
        "bundleVersionChecking": False,
        "bundleOverwriteAction": "upgrade",
        "installerTextResourcesMatch": True,
        "payloadMatches": True,
        "payloadCodesignDeepStrict": True,
        "helperCodesignStrict": True,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", type=Path, default=ROOT.parent / "dist/Nimbo.app")
    parser.add_argument("--output", type=Path, default=ROOT.parent / "dist/candidates")
    args = parser.parse_args()
    app = args.app.resolve(strict=True)
    info = plistlib.loads((app / "Contents/Info.plist").read_bytes())
    version = info["CFBundleShortVersionString"]
    if (
        app.name != "Nimbo.app"
        or info["CFBundleIdentifier"] != "com.nimbo.desktop"
        or not re.fullmatch(r"\d+\.\d+\.\d+", version)
    ):
        raise RuntimeError("Unexpected source app identity/version")
    output = args.output.resolve()
    if output.is_relative_to(app):
        raise RuntimeError("Output must be outside the source app")
    output.mkdir(parents=True, exist_ok=True)
    name = f"Nimbo-{version}-macOS-arm64.pkg"
    report_name = name + ".json"
    checksum_name = name + ".sha256"
    if any((output / name).exists() for name in (name, report_name, checksum_name)):
        raise RuntimeError("Installer output exists; choose a fresh --output directory")
    before = release.inventory(app)
    binary_report = release.binaries(app)
    command("/usr/bin/codesign", "--verify", "--deep", "--strict", app)
    with tempfile.TemporaryDirectory(prefix=".macOS-installer-", dir=output) as temp:
        temp = Path(temp)
        stage = temp / "root"
        command("/usr/bin/ditto", app, stage / "Nimbo.app")
        components = [
            {
                "RootRelativeBundlePath": "Nimbo.app",
                "BundleIsRelocatable": False,
                # Deliberately allow an explicit same-version repair/update.
                # This also permits installing an older chosen package; see docs.
                "BundleIsVersionChecked": False,
                "BundleHasStrictIdentifier": True,
                "BundleOverwriteAction": "upgrade",
            }
        ]
        components_file = temp / "components.plist"
        components_file.write_bytes(plistlib.dumps(components))
        component_name = "Nimbo-component.pkg"
        command(
            "/usr/bin/pkgbuild",
            "--root",
            stage,
            "--component-plist",
            components_file,
            "--identifier",
            PACKAGE_ID,
            "--version",
            version,
            "--install-location",
            "/Applications",
            temp / component_name,
        )
        dist_file = temp / "Distribution.xml"
        ET.ElementTree(distribution(version, component_name)).write(
            dist_file, encoding="utf-8", xml_declaration=True
        )
        resources = temp / "resources"
        resources.mkdir()
        (resources / "welcome.txt").write_text(WELCOME, encoding="utf-8")
        (resources / "conclusion.txt").write_text(CONCLUSION, encoding="utf-8")
        package = temp / name
        command(
            "/usr/bin/productbuild",
            "--distribution",
            dist_file,
            "--package-path",
            temp,
            "--resources",
            resources,
            package,
        )
        expanded = temp / "expanded"
        command("/usr/sbin/pkgutil", "--expand-full", package, expanded)
        verification = verify_expanded(expanded, before, binary_report)
        # These information modes are read-only. Never call installer in its
        # installation mode (-pkg ... -target ... without an information flag).
        domains = command("/usr/sbin/installer", "-dominfo", "-pkg", package).stdout.strip()
        if domains.split() != ["CurrentUserHomeDirectory"]:
            raise RuntimeError(f"Unexpected available install domains: {domains}")
        choices = command(
            "/usr/sbin/installer",
            "-showChoicesXML",
            "-pkg",
            package,
            "-target",
            "CurrentUserHomeDirectory",
        ).stdout
        parsed_choices = plistlib.loads(choices.encode())
        leaves = []
        pending = list(parsed_choices)
        while pending:
            item = pending.pop()
            if item.get("childItems"):
                pending.extend(item["childItems"])
            else:
                leaves.append(item)
        if (
            len(leaves) != 1
            or leaves[0].get("choiceIdentifier") != "nimbo"
            or not leaves[0].get("choiceIsEnabled")
            or not leaves[0].get("choiceIsSelected")
        ):
            raise RuntimeError("Unexpected or disabled installer choices")
        public_choices = [
            {key: value for key, value in item.items() if key.startswith("choice")}
            for item in leaves
        ]
        signature = command("/usr/sbin/pkgutil", "--check-signature", package, check=False)
        if release.inventory(app) != before:
            raise RuntimeError("Source app changed during packaging")
        report = {
            "version": version,
            "platform": "macOS",
            "architecture": "arm64",
            "package": name,
            "packageSHA256": release.sha256(package),
            "packageBytes": package.stat().st_size,
            "installerMinimumOS": INSTALLER_MINIMUM_OS,
            "runtimeTestedOS": "15.3 (24D60)",
            "sourceExecutableSHA256": before["Contents/MacOS/Nimbo"]["sha256"],
            "verification": verification,
            "availableDomains": domains.split(),
            "choices": public_choices,
            "packageSignature": {
                "exitCode": signature.returncode,
                "signed": False,
                "developerIDInstaller": False,
                "status": (signature.stdout + signature.stderr).replace(str(package), name).strip(),
            },
            "notarized": False,
            "appSignature": release.signature(app),
            "helperSignature": release.signature(app / "Contents/Helpers/NimboKeychain"),
            "binaries": binary_report,
            "sourceAppUnchanged": True,
            "installationExecuted": False,
            "limitation": "No installation was run. Current-user domain avoids administrator installation privileges; Gatekeeper may still block this unsigned installer and locally signed app.",
            "bundleInventory": before,
        }
        report_file = temp / report_name
        report_file.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
        sums = temp / checksum_name
        sums.write_text(
            f"{release.sha256(package)}  {name}\n{release.sha256(report_file)}  {report_name}\n"
        )
        for path in (package, report_file, sums):
            path.rename(output / path.name)
    print(
        json.dumps(
            {
                "installer": str(output / name),
                "sha256": report["packageSHA256"],
                "bytes": report["packageBytes"],
                "domain": domains,
                "installed": False,
            },
            indent=2,
        )
    )


if __name__ == "__main__":
    main()
