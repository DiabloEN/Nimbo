#!/usr/bin/env python3
"""Sign local Mac builds with a stable private identity; never prompt for passwords.

This is a local development identity, not Developer ID or notarization. Keep the
.tools/macos-signing directory between builds to preserve Keychain/TCC identity.
Only a temporary isolated signing keychain is created; login keys and trust
settings are not changed. The private key never goes into the application bundle.
"""

import argparse
import hashlib
import json
import os
import secrets
import shlex
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def run(args, *, env=None):
    result = subprocess.run(
        [str(x) for x in args], capture_output=True, text=True, env=env, check=False
    )
    if result.returncode:
        # Do not log command arguments, which can include a generated tool password.
        raise RuntimeError(f"{Path(args[0]).name} failed: {result.stderr.strip()}")
    return result.stdout.strip()


def prepare_identity(directory: Path, openssl: Path):
    directory.mkdir(parents=True, exist_ok=True, mode=0o700)
    os.chmod(directory, 0o700)
    p12 = directory / "identity.p12"
    password_path = directory / "identity.password"
    cert = directory / "identity.crt"
    if p12.exists():
        if not password_path.exists() or not cert.exists():
            raise RuntimeError(
                "Signing identity is incomplete; restore it rather than replace the identity protecting existing profiles."
            )
        return p12, password_path.read_text().strip(), cert
    if password_path.exists() or cert.exists():
        raise RuntimeError(
            "Partial signing identity exists. Inspect it before retrying; no existing identity has been replaced."
        )
    password = secrets.token_urlsafe(48)
    with tempfile.TemporaryDirectory(prefix="prepare-", dir=directory) as work:
        work = Path(work)
        private = work / "key.pem"
        public = work / "cert.pem"
        packed = work / "identity.p12"
        passfile = work / "password"
        passfile.write_text(password)
        os.chmod(passfile, 0o600)
        run(
            [
                openssl,
                "req",
                "-config",
                "/dev/null",
                "-x509",
                "-newkey",
                "rsa:3072",
                "-sha256",
                "-nodes",
                "-days",
                "3650",
                "-subj",
                "/CN=Nimbo Local Development Signing/",
                "-addext",
                "basicConstraints=critical,CA:FALSE",
                "-addext",
                "keyUsage=critical,digitalSignature",
                "-addext",
                "extendedKeyUsage=critical,codeSigning",
                "-keyout",
                private,
                "-out",
                public,
            ]
        )
        os.chmod(private, 0o600)
        # macOS Security.framework imports this interoperable PKCS#12 encoding.
        run(
            [
                openssl,
                "pkcs12",
                "-export",
                "-inkey",
                private,
                "-in",
                public,
                "-out",
                packed,
                "-name",
                "Nimbo Local Development Signing",
                "-keypbe",
                "PBE-SHA1-3DES",
                "-certpbe",
                "PBE-SHA1-3DES",
                "-macalg",
                "sha1",
                "-passout",
                f"file:{passfile}",
            ]
        )
        # Publish only a fully generated identity. Files are owner-only before rename.
        os.chmod(packed, 0o600)
        os.chmod(public, 0o600)
        passfile.replace(password_path)
        public.replace(cert)
        packed.replace(p12)
    return p12, password, cert


def prepare_helper(bundle, directory, fingerprint, keychain):
    source = ROOT / "windows-client" / "macos" / "keychain_helper.cpp"
    source_hash = hashlib.sha256(source.read_bytes()).hexdigest()
    helper = directory / "NimboKeychain"
    manifest_path = directory / "helper-manifest.json"
    if helper.exists():
        if not manifest_path.exists():
            raise RuntimeError(
                "Cached Keychain helper has no manifest; restore the original helper before continuing."
            )
        manifest = json.loads(manifest_path.read_text())
        if manifest["sourceSha256"] != source_hash or manifest["certificateSha1"] != fingerprint:
            raise RuntimeError(
                "The immutable Keychain helper source/certificate changed. Preserve the old helper and export profiles before an explicit migration."
            )
        if manifest["binarySha256"] != hashlib.sha256(helper.read_bytes()).hexdigest():
            raise RuntimeError(
                "Cached Keychain helper was modified; restore it. Do not silently replace the identity protecting local profiles."
            )
    else:
        if manifest_path.exists():
            raise RuntimeError(
                "The original Keychain helper is missing. Restore it rather than rebuild a different identity."
            )
        with tempfile.TemporaryDirectory(prefix="helper-", dir=directory) as work:
            compiled = Path(work) / "NimboKeychain"
            run(
                [
                    "/usr/bin/clang++",
                    "-std=c++20",
                    "-Os",
                    "-arch",
                    "arm64",
                    "-mmacosx-version-min=14.0",
                    "-Wno-deprecated-declarations",
                    source,
                    "-framework",
                    "Security",
                    "-framework",
                    "CoreFoundation",
                    "-o",
                    compiled,
                ]
            )
            run(
                [
                    "/usr/bin/codesign",
                    "--force",
                    "--sign",
                    fingerprint,
                    "--keychain",
                    keychain,
                    "--timestamp=none",
                    "--identifier",
                    "com.nimbo.desktop.keychain",
                    compiled,
                ]
            )
            run(["/usr/bin/codesign", "--verify", "--strict", compiled])
            manifest = {
                "sourceSha256": source_hash,
                "certificateSha1": fingerprint,
                "binarySha256": hashlib.sha256(compiled.read_bytes()).hexdigest(),
            }
            compiled.replace(helper)
            manifest_path.write_text(json.dumps(manifest, indent=2) + "\n")
    run(
        [
            "/usr/bin/codesign",
            "--verify",
            "--strict",
            f'-R=identifier "com.nimbo.desktop.keychain" and certificate leaf = H"{fingerprint}"',
            helper,
        ]
    )
    destination = bundle / "Contents" / "Helpers" / "NimboKeychain"
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(helper, destination)
    print(f"Copied immutable Keychain helper: {destination}")


def sign(paths, identifier, directory, openssl, helper_bundle=None):
    p12, password, cert = prepare_identity(directory, openssl)
    fingerprint = (
        run([openssl, "x509", "-in", cert, "-noout", "-fingerprint", "-sha1"])
        .split("=", 1)[1]
        .replace(":", "")
    )
    with tempfile.TemporaryDirectory(prefix="keychain-", dir=directory) as work:
        keychain = Path(work) / "signing.keychain-db"
        unlock = secrets.token_urlsafe(48)
        created = False
        try:
            run(["/usr/bin/security", "create-keychain", "-p", unlock, keychain])
            created = True
            run(["/usr/bin/security", "set-keychain-settings", "-lut", "600", keychain])
            run(["/usr/bin/security", "unlock-keychain", "-p", unlock, keychain])
            run(
                [
                    "/usr/bin/security",
                    "import",
                    p12,
                    "-k",
                    keychain,
                    "-P",
                    password,
                    "-T",
                    "/usr/bin/codesign",
                ]
            )
            run(
                [
                    "/usr/bin/security",
                    "set-key-partition-list",
                    "-S",
                    "apple-tool:,apple:,codesign:",
                    "-s",
                    "-k",
                    unlock,
                    keychain,
                ]
            )
            # codesign resolves the private key through the search list even with
            # --keychain. Temporarily append our isolated keychain, retaining every
            # existing entry. Deleting it below unregisters only our own entry.
            search = shlex.split(run(["/usr/bin/security", "list-keychains", "-d", "user"]))
            if str(keychain) not in search:
                run(["/usr/bin/security", "list-keychains", "-d", "user", "-s", *search, keychain])
            if helper_bundle is not None:
                prepare_helper(helper_bundle, directory, fingerprint, keychain)
                updater = helper_bundle / "Contents/Helpers/NimboUpdater"
                if updater.is_file():
                    # The updater pins the publisher certificate from its own
                    # signature before accepting a replacement application.
                    run(
                        [
                            "/usr/bin/codesign",
                            "--force",
                            "--sign",
                            fingerprint,
                            "--keychain",
                            keychain,
                            "--timestamp=none",
                            "--identifier",
                            "com.nimbo.desktop.updater",
                            updater,
                        ]
                    )
                    run(["/usr/bin/codesign", "--verify", "--strict", updater])
            for path in paths:
                run(
                    [
                        "/usr/bin/codesign",
                        "--force",
                        "--sign",
                        fingerprint,
                        "--keychain",
                        keychain,
                        "--timestamp=none",
                        "--identifier",
                        identifier,
                        path,
                    ]
                )
                run(["/usr/bin/codesign", "--verify", "--deep", "--strict", path])
                print(f"Signed and verified: {path}")
        finally:
            if created:
                run(["/usr/bin/security", "delete-keychain", keychain])
    print(f"Stable local certificate SHA-1: {fingerprint}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--identifier", default="com.nimbo.desktop")
    parser.add_argument(
        "--prepare-helper",
        type=Path,
        help="Install the immutable helper into this app before final signing",
    )
    parser.add_argument("--identity-dir", type=Path, default=ROOT / ".tools" / "macos-signing")
    parser.add_argument(
        "--openssl", type=Path, default=ROOT / ".tools" / "openssl" / "bin" / "openssl"
    )
    args = parser.parse_args()
    sign(
        [p.resolve(strict=True) for p in args.paths],
        args.identifier,
        args.identity_dir.resolve(),
        args.openssl.resolve(strict=True),
        args.prepare_helper.resolve(strict=True) if args.prepare_helper else None,
    )


if __name__ == "__main__":
    main()
