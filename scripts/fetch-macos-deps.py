"""Fetch hash-pinned upstream dependencies; no Homebrew or administrator access."""

import concurrent.futures
import hashlib
import json
import subprocess
import tarfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / ".tools"


def fetch(item):
    name, entry = item
    target = TOOLS / name

    def valid():
        return (
            target.is_file() and hashlib.sha256(target.read_bytes()).hexdigest() == entry["sha256"]
        )

    if not valid():
        part = target.with_suffix(target.suffix + ".part")
        subprocess.run(
            ["curl", "-L", "--fail", "--retry", "3", "-sS", entry["url"], "-o", str(part)],
            check=True,
        )
        if hashlib.sha256(part.read_bytes()).hexdigest() != entry["sha256"]:
            raise RuntimeError("Checksum mismatch: " + name)
        part.replace(target)
    print("Verified", name, flush=True)
    return target


def main():
    TOOLS.mkdir(exist_ok=True)
    entries = json.loads((ROOT / "windows-client/scripts/macos-dependencies.json").read_text())
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        archives = list(pool.map(fetch, entries.items()))
    for path in archives:
        if path.suffix == ".7z":
            target = TOOLS / "qt"
            target.mkdir(exist_ok=True)
            subprocess.run(["tar", "-xf", str(path), "-C", str(target)], check=True)
        elif path.name.endswith((".tar.gz", ".tgz")):
            target = TOOLS / "livekit" if path.name == "livekit.tar.gz" else TOOLS
            target.mkdir(exist_ok=True)
            # Validate archive paths before extracting (also works on Python 3.10).
            with tarfile.open(path) as archive:
                for member in archive.getmembers():
                    dest = (target / member.name).resolve()
                    if target.resolve() not in dest.parents:
                        raise ValueError(member.name)
                    if (
                        member.issym()
                        and target.resolve()
                        not in (dest.parent / member.linkname).resolve().parents
                    ):
                        raise ValueError(member.linkname)
                archive.extractall(target)
        elif path.name == "mediapipe.whl":
            with zipfile.ZipFile(path) as archive:
                dest = TOOLS / "mediapipe"
                dest.mkdir(exist_ok=True)
                for name in archive.namelist():
                    if name.endswith(".dylib"):
                        (dest / Path(name).name).write_bytes(archive.read(name))
        print("Extracted", path.name, flush=True)


if __name__ == "__main__":
    main()
