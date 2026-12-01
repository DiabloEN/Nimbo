#!/usr/bin/env python3
"""Run the same Cocoa raster test with the SDK and patched Qt plugins."""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RELEASE_PATTERN = re.compile(r"Released idle backing buffers from (\d+) to (\d+)")


def run_test(binary, plugin, label, output, env):
    report = output / f"{label}.txt"
    with tempfile.TemporaryDirectory(prefix="nimbo-backingstore-test-") as temporary:
        work = Path(temporary)
        executable = work / binary.name
        shutil.copy2(binary, executable)
        platforms = work / "plugins/platforms"
        platforms.mkdir(parents=True)
        shutil.copy2(plugin, platforms / "libqcocoa.dylib")
        (work / "qt.conf").write_text("[Paths]\nPlugins=plugins\n")
        with report.open("w") as log:
            subprocess.run(
                [executable], env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=45
            )
    log = report.read_text()
    releases = [(int(before), int(after)) for before, after in RELEASE_PATTERN.findall(log)]
    return {
        "plugin": str(plugin),
        "pluginSha256": hashlib.sha256(plugin.read_bytes()).hexdigest(),
        "releases": releases,
        "report": str(report),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--binary", type=Path, default=ROOT / "build-macos/nimbo_mac_backingstore_tests"
    )
    parser.add_argument(
        "--stock-plugin", type=Path, default=ROOT / ".tools/qt/plugins/platforms/libqcocoa.dylib"
    )
    parser.add_argument(
        "--patched-plugin",
        type=Path,
        default=ROOT / ".tools/qt-backingstore-patch/output/libqcocoa.dylib",
    )
    parser.add_argument(
        "--output", type=Path, default=ROOT / "artifacts/macos-backingstore-regression"
    )
    args = parser.parse_args()
    binary = args.binary.resolve()
    stock = args.stock_plugin.resolve()
    patched = args.patched_plugin.resolve()
    for path in (binary, stock, patched):
        if not path.is_file():
            parser.error(f"Missing build input: {path}")
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    summary_path = output / "summary.json"
    summary_path.unlink(missing_ok=True)
    env = {
        name: value
        for name, value in os.environ.items()
        if not name.startswith(("Malloc", "QT_", "DYLD_"))
    }
    env.update(
        QT_QPA_PLATFORM="cocoa",
        QT_LOGGING_RULES="qt.qpa.backingstore.debug=true",
        LANG="en_US.UTF-8",
        LC_ALL="en_US.UTF-8",
    )
    stock_result = run_test(binary, stock, "stock", output, env)
    patched_result = run_test(binary, patched, "patched", output, env)
    releases = patched_result["releases"]
    if stock_result["releases"]:
        raise RuntimeError(
            f"Stock run reported patched idle releases. See {stock_result['report']}"
        )
    if not any(before > 2 and after == 2 for before, after in releases) or (2, 1) not in releases:
        raise RuntimeError(f"Expected both idle release stages. See {patched_result['report']}")
    summary = {
        "binarySha256": hashlib.sha256(binary.read_bytes()).hexdigest(),
        "stock": stock_result,
        "patched": patched_result,
    }
    summary_path.write_text(json.dumps(summary, indent=2) + "\n")
    print(f"Cocoa raster stress passed with both plugins. Reports: {output}")


if __name__ == "__main__":
    main()
