#!/usr/bin/env python3
"""Synthetic, loopback-only DesktopWindow integration tests; no user profiles or Keychain."""

import os
import re
import secrets
import socket
import subprocess
import tempfile
import time
import urllib.request
from pathlib import Path

root = Path(__file__).resolve().parents[2]
server = root / ".tools/nimbo-server"
test = root / "build-macos/nimbo_mac_desktop_integration_tests"
artifacts = root / "artifacts/mac-desktop-integration"
artifacts.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix="nimbo-desktop-qa-") as temporary:
    work = Path(temporary)
    database = work / "workspace.json"
    subprocess.run(
        [server, "init", "--offline", "--data", database], check=True, stdout=subprocess.DEVNULL
    )
    output = subprocess.check_output([server, "owner-code", "--offline", "--data", database])
    code = re.search(rb"(?m)^([A-Za-z0-9_-]{43})\r?$", output)[1].decode()
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    origin = f"http://127.0.0.1:{port}"
    env = {k: v for k, v in os.environ.items() if not k.startswith(("NIMBO_", "LIVEKIT_"))}
    env.update(
        NIMBO_DATA_FILE=str(database),
        NIMBO_LISTEN=f"127.0.0.1:{port}",
        NIMBO_ORIGIN=origin,
        NIMBO_TEST_PASSWORD=secrets.token_urlsafe(30),
        LIVEKIT_API_KEY="synthetic-desktop-qa",
        LIVEKIT_API_SECRET=secrets.token_urlsafe(40),
        LIVEKIT_URL="ws://127.0.0.1:1",
        LIVEKIT_API_URL="http://127.0.0.1:1",
    )
    # Voice is intentionally not exercised by this UI test; a separate real media suite does that.
    with (work / "server.log").open("wb") as log:
        process = subprocess.Popen([server], cwd=work, env=env, stdout=log, stderr=log)
        try:
            for attempt in range(100):
                if process.poll() is not None:
                    raise RuntimeError("Synthetic server exited during startup")
                try:
                    with urllib.request.urlopen(origin + "/healthz", timeout=0.3):
                        break
                except OSError:
                    time.sleep(0.1)
            else:
                raise TimeoutError("Synthetic server did not start")
            env.update(
                NIMBO_NATIVE_TEST_URL=origin,
                NIMBO_NATIVE_TEST_CODE=code,
                NIMBO_QA_ARTIFACTS=str(artifacts),
                NIMBO_QA_SILENT_OUTPUT="1",
            )
            result = subprocess.run(
                [
                    test,
                    "-o",
                    str(artifacts / "tests.txt") + ",txt",
                    "-o",
                    str(artifacts / "tests.xml") + ",junitxml",
                ],
                check=False,
                cwd=root,
                env=env,
                timeout=180,
            )
            print((artifacts / "tests.txt").read_text())
            raise SystemExit(result.returncode)
        finally:
            process.terminate()
            try:
                process.wait(timeout=8)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
