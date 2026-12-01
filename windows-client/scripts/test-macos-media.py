#!/usr/bin/env python3
"""Exercise native macOS RTC clients with temporary loopback-only credentials."""

import argparse
import base64
import hashlib
import hmac
import json
import os
import re
import secrets
import socket
import subprocess
import tempfile
import time
from pathlib import Path
from urllib.request import urlopen


def port(kind=socket.SOCK_STREAM):
    with socket.socket(socket.AF_INET, kind) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def jwt(key, secret, identity, room):
    def b64(data):
        return base64.urlsafe_b64encode(data).rstrip(b"=")

    now = int(time.time())
    claims = {
        "iss": key,
        "sub": identity,
        "nbf": now - 5,
        "exp": now + 600,
        "video": {
            "roomJoin": True,
            "room": room,
            "canPublish": True,
            "canSubscribe": True,
            "canPublishData": True,
        },
    }
    body = b64(b'{"alg":"HS256","typ":"JWT"}') + b"." + b64(json.dumps(claims).encode())
    signature = hmac.new(secret.encode(), body, hashlib.sha256).digest()
    return (body + b"." + b64(signature)).decode()


def footprint(pid):
    try:
        output = subprocess.check_output(
            ["vmmap", "-summary", str(pid)], stderr=subprocess.STDOUT, timeout=8
        ).decode(errors="replace")
        return {
            match.group(1).strip(): match.group(2).strip()
            for match in re.finditer(
                r"^(Physical footprint(?: \(peak\))?):\s*(.+)$", output, re.MULTILINE
            )
        }
    except (subprocess.SubprocessError, OSError):
        return {"unavailable": True}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--output", type=Path, default=Path("artifacts/macos-media"))
    parser.add_argument(
        "--phase", choices=["voice-only", "voice-video", "ink-five-cycles", "hardware-video"]
    )
    parser.add_argument(
        "--check-leaks", action="store_true", help="Run each client under macOS Leaks at exit"
    )
    parser.add_argument("--stop-idle-seconds", type=int, default=0, choices=range(31))
    args = parser.parse_args()
    root = args.root.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    env = {
        key: value
        for key, value in os.environ.items()
        if not key.startswith(("NIMBO_", "LIVEKIT_"))
    }
    env.update(QT_QPA_PLATFORM="offscreen", LANG="en_US.UTF-8", LC_ALL="en_US.UTF-8")
    summary = {
        "synthetic": True,
        "scope": "two macOS arm64 processes on loopback; not Mac-Windows acceptance",
        "phases": [],
    }
    with tempfile.TemporaryDirectory(prefix="nimbo-mac-rtc-") as temp_name:
        temp = Path(temp_name)
        signal, tcp, udp = port(), port(), port(socket.SOCK_DGRAM)
        while signal == tcp:
            tcp = port()
        key, secret = "nimbo-local-test", secrets.token_urlsafe(40)
        config = temp / "livekit.yaml"
        config.write_text(
            f"port: {signal}\nbind_addresses: ['127.0.0.1']\nrtc:\n"
            f"  ips:\n    includes: ['127.0.0.1/32']\n  use_external_ip: false\n"
            f"  enable_loopback_candidate: true\n  tcp_port: {tcp}\n  udp_port: {udp}\n"
            f"keys:\n  {key}: '{secret}'\nlogging:\n  level: warn\n"
        )
        with (output / "livekit.log").open("wb") as server_log:
            server = subprocess.Popen(
                [root / ".tools/livekit-server", "--config", config],
                env=env,
                stdout=server_log,
                stderr=server_log,
            )
            try:
                for _ in range(100):
                    if server.poll() is not None:
                        raise RuntimeError("Local LiveKit exited; inspect livekit.log")
                    try:
                        with urlopen(f"http://127.0.0.1:{signal}/", timeout=0.3):
                            break
                    except OSError:
                        time.sleep(0.1)
                else:
                    raise RuntimeError("Local LiveKit did not start")
                phases = [
                    ("voice-video", 20, ["--video"], []),
                    (
                        "ink-five-cycles",
                        45,
                        ["--video", "--ink-role", "host"],
                        ["--video", "--ink-role", "viewer"],
                    ),
                    ("hardware-video", 15, ["--video", "--hardware"], ["--video", "--hardware"]),
                ]
                if args.phase == "voice-only":
                    phases = [("voice-only", 20, [], [])]
                elif args.phase:
                    phases = [phase for phase in phases if phase[0] == args.phase]
                for name, duration, first, second in phases:
                    print(f"Starting {name}", flush=True)
                    clients, logs = [], []
                    phase = {"name": name, "memory": [], "clients": []}
                    try:
                        for index, flags in enumerate((first, second or first)):
                            identity = f"mac-{index}"
                            invite = temp / f"{name}-{index}.json"
                            invite.write_text(
                                json.dumps(
                                    {
                                        "url": f"ws://127.0.0.1:{signal}",
                                        "token": jwt(key, secret, identity, name),
                                    }
                                )
                            )
                            report = output / f"{name}-{index}.json"
                            log = (output / f"{name}-{index}.log").open("wb")
                            logs.append(log)
                            command = [
                                root / "build-macos/nimbo_media_probe",
                                "--invite",
                                invite,
                                "--report",
                                report,
                                "--seconds",
                                str(duration),
                                "--stop-idle-seconds",
                                str(args.stop_idle_seconds),
                                *flags,
                            ]
                            if args.check_leaks:
                                command = ["leaks", "--atExit", "--", *command]
                            clients.append(
                                subprocess.Popen(command, env=env, stdout=log, stderr=log)
                            )
                        started = time.monotonic()
                        sampled = set()
                        while any(client.poll() is None for client in clients):
                            elapsed = time.monotonic() - started
                            if elapsed > duration + args.stop_idle_seconds + 20:
                                raise TimeoutError(f"{name} client did not exit")
                            for moment in [6, 20, 35] if duration > 30 else [6]:
                                if (
                                    not args.check_leaks
                                    and elapsed >= moment
                                    and moment not in sampled
                                ):
                                    sampled.add(moment)
                                    phase["memory"].append(
                                        {
                                            "seconds": round(elapsed, 1),
                                            "processes": [
                                                {"client": index, **footprint(client.pid)}
                                                for index, client in enumerate(clients)
                                                if client.poll() is None
                                            ],
                                        }
                                    )
                            time.sleep(0.2)
                        for index, client in enumerate(clients):
                            report = output / f"{name}-{index}.json"
                            data = (
                                json.loads(report.read_text())
                                if report.exists()
                                else {"passed": False, "missingReport": True}
                            )
                            data["exitCode"] = client.returncode
                            if args.check_leaks:
                                log_text = (output / f"{name}-{index}.log").read_text(
                                    errors="replace"
                                )
                                leak_count = re.search(
                                    r": (\d+) leaks? for (\d+) total leaked bytes", log_text
                                )
                                data["leaks"] = int(leak_count[1]) if leak_count else None
                                data["leakedBytes"] = int(leak_count[2]) if leak_count else None
                                data["passed"] = data["passed"] and data["leaks"] == 0
                            phase["clients"].append(data)
                        phase["passed"] = all(
                            client["passed"] and client["exitCode"] == 0
                            for client in phase["clients"]
                        )
                        summary["phases"].append(phase)
                        print(f"Finished {name}: passed={phase['passed']}", flush=True)
                    finally:
                        for client in clients:
                            if client.poll() is None:
                                client.terminate()
                                try:
                                    client.wait(timeout=8)
                                except subprocess.TimeoutExpired:
                                    client.kill()
                                    client.wait()
                        for log in logs:
                            log.close()
            finally:
                server.terminate()
                try:
                    server.wait(timeout=8)
                except subprocess.TimeoutExpired:
                    server.kill()
                    server.wait()
    summary["passed"] = len(summary["phases"]) == (1 if args.phase else 3) and all(
        phase["passed"] for phase in summary["phases"]
    )
    (output / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(
        json.dumps({"passed": summary["passed"], "report": str(output / "summary.json")}),
        flush=True,
    )
    return 0 if summary["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
