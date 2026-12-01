#!/usr/bin/env python3
"""One DesktopWindow on disposable loopback Go/LiveKit servers; no user data."""

import argparse
import ctypes
import hashlib
import http.server
import json
import os
import re
import secrets
import shutil
import socket
import subprocess
import tempfile
import threading
import time
import urllib.request
import wave
from contextlib import ExitStack
from functools import partial
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def port(kind=socket.SOCK_STREAM):
    with socket.socket(socket.AF_INET, kind) as reservation:
        reservation.bind(("127.0.0.1", 0))
        return reservation.getsockname()[1]


def wait_ready(process, url):
    for _ in range(100):
        if process.poll() is not None:
            raise RuntimeError("Synthetic server exited during startup")
        try:
            with urllib.request.urlopen(url, timeout=0.3):
                return
        except OSError:
            time.sleep(0.1)
    raise TimeoutError("Synthetic server did not start")


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=8)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def capture_webkit_processes(output, item):
    report = {
        "phase": item["phase"],
        "state": item["state"],
        "cycle": item["cycle"],
        "mainPid": item["pid"],
        "attribution": "responsibility_get_pid_responsible_for_pid",
        "children": [],
    }
    try:
        responsible = ctypes.CDLL(None).responsibility_get_pid_responsible_for_pid
        responsible.argtypes = [ctypes.c_int]
        responsible.restype = ctypes.c_int
        processes = subprocess.check_output(["ps", "-axo", "pid=,comm="], text=True)
        for line in processes.splitlines():
            parts = line.strip().split(None, 1)
            if len(parts) != 2 or "WebKit" not in parts[1]:
                continue
            pid = int(parts[0])
            if responsible(pid) != item["pid"]:
                continue
            mapping = subprocess.run(
                ["vmmap", "-summary", str(pid)],
                capture_output=True,
                text=True,
                timeout=20,
                check=False,
            )
            footprint = [
                line.strip()
                for line in mapping.stdout.splitlines()
                if line.startswith("Physical footprint:")
            ]
            report["children"].append(
                {
                    "pid": pid,
                    "executable": parts[1],
                    "physicalFootprint": footprint,
                    "vmmapStatus": mapping.returncode,
                }
            )
    except (AttributeError, OSError, subprocess.SubprocessError) as error:
        report["error"] = str(error)
    with (output / "webkit-processes.jsonl").open("a") as log:
        log.write(json.dumps(report) + "\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--binary", type=Path, default=ROOT / "build-macos/nimbo_mac_memory_cycle_tests"
    )
    parser.add_argument(
        "--output", type=Path, default=ROOT / "artifacts/mac-memory-cycles-baseline"
    )
    parser.add_argument("--phase", choices=["all", "voice", "camera", "sequence"], default="all")
    parser.add_argument("--cycles", type=int, default=5)
    parser.add_argument("--offscreen", action="store_true")
    parser.add_argument("--online-youtube", action="store_true")
    parser.add_argument("--vmmap", action="store_true")
    parser.add_argument("--quiet-cleanup", action="store_true")
    parser.add_argument("--final-quiet-cleanup", action="store_true")
    parser.add_argument("--heap-stacks", action="store_true")
    parser.add_argument("--heap-addresses", action="store_true")
    parser.add_argument("--allocator-relief-experiment", action="store_true")
    parser.add_argument("--allocator-relief-zone", choices=["default", "all"], default="default")
    parser.add_argument("--webkit-processes", action="store_true")
    parser.add_argument("--production-memory-relief", action="store_true")
    parser.add_argument("--sequence-stages", default="camera,video,audio,online")
    parser.add_argument("--physical-camera", action="store_true")
    parser.add_argument("--blur", action="store_true")
    parser.add_argument("--show-window", action="store_true")
    parser.add_argument("--check-leaks", action="store_true")
    parser.add_argument("--launchservices", action="store_true")
    args = parser.parse_args()
    if args.allocator_relief_experiment and not args.quiet_cleanup:
        parser.error("--allocator-relief-experiment requires --quiet-cleanup")
    if args.heap_addresses and not args.heap_stacks:
        parser.error("--heap-addresses requires --heap-stacks")
    if set(args.sequence_stages.split(",")) - {"camera", "video", "audio", "online"}:
        parser.error("--sequence-stages accepts camera,video,audio,online")
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    # A previous run's PID must never be treated as this run's Leaks target.
    for name in (
        "memory.jsonl",
        "tests.txt",
        "camera-metadata.json",
        "leaks.txt",
        "app.log",
        "webkit-processes.jsonl",
    ):
        (output / name).unlink(missing_ok=True)
    for ack in output.glob(".vmmap-*"):
        ack.unlink()
    plugin = args.binary.resolve().parents[1] / "PlugIns/multimedia/libffmpegmediaplugin.dylib"
    cocoa = args.binary.resolve().parents[1] / "PlugIns/platforms/libqcocoa.dylib"
    (output / "run.json").write_text(
        json.dumps(
            {
                "binary": str(args.binary.resolve()),
                "binaryUuid": subprocess.check_output(
                    ["dwarfdump", "--uuid", args.binary], text=True
                )
                .splitlines()[0]
                .split()[1],
                "binarySha256": hashlib.sha256(args.binary.read_bytes()).hexdigest(),
                "multimediaPluginSha256": hashlib.sha256(plugin.read_bytes()).hexdigest()
                if plugin.exists()
                else None,
                "cocoaPluginSha256": hashlib.sha256(cocoa.read_bytes()).hexdigest()
                if cocoa.exists()
                else None,
                "phase": args.phase,
                "cycles": args.cycles,
                "quietCleanup": args.quiet_cleanup,
                "finalQuietCleanup": args.final_quiet_cleanup,
                "offscreen": args.offscreen,
                "onlineSource": "youtube" if args.online_youtube else "local-h264-fixture",
                "physicalCamera": args.physical_camera,
                "blur": args.blur,
                "hiddenWindow": not (args.show_window or args.offscreen),
                "mallocStackLogging": args.check_leaks or args.heap_stacks,
                "heapStacks": args.heap_stacks,
                "heapAddresses": args.heap_addresses,
                "sequenceStages": args.sequence_stages,
                "webkitProcessAttribution": args.webkit_processes,
                "footprintComparableToUninstrumented": not (args.check_leaks or args.heap_stacks),
                "profile": "ephemeral-test-only",
                "network": "loopback API/LiveKit plus public YouTube"
                if args.online_youtube
                else "disposable-loopback-servers",
                "framesSaved": False,
                "heapPurged": args.allocator_relief_experiment or args.production_memory_relief,
                "allocatorReclamationEnabled": args.production_memory_relief,
                "allocatorReliefExperiment": args.allocator_relief_experiment,
                "allocatorReliefZone": args.allocator_relief_zone,
                "launchServices": args.launchservices,
            },
            indent=2,
        )
        + "\n"
    )
    server = ROOT / ".tools/nimbo-server"
    env = {
        k: v for k, v in os.environ.items() if not k.startswith(("NIMBO_", "LIVEKIT_", "Malloc"))
    }
    env.update(LANG="en_US.UTF-8", LC_ALL="en_US.UTF-8")
    if not args.production_memory_relief:
        env["NIMBO_QA_DISABLE_HEAP_RELEASE"] = "1"
    with tempfile.TemporaryDirectory(prefix="nimbo-memory-qa-") as temporary, ExitStack() as stack:
        work = Path(temporary)
        fixtures = ROOT / ".tools/memory-fixtures"
        if args.phase == "sequence":
            bundle = args.binary.resolve().parents[2]
            if (
                bundle.suffix != ".app"
                or not bundle.is_relative_to(ROOT / ".tools")
                or "Memory" not in bundle.name
            ):
                raise ValueError("Sequence requires an isolated .tools/*Memory*.app QA bundle")
            fixtures.mkdir(exist_ok=True)
            if not (fixtures / "video.mp4").exists():
                subprocess.run(
                    [
                        "xcrun",
                        "clang++",
                        "-O2",
                        "-fobjc-arc",
                        ROOT / "windows-client/tests/mac_memory_fixture.mm",
                        "-framework",
                        "AVFoundation",
                        "-framework",
                        "Foundation",
                        "-framework",
                        "CoreVideo",
                        "-framework",
                        "CoreMedia",
                        "-o",
                        fixtures / "generate-video",
                    ],
                    check=True,
                )
                subprocess.run([fixtures / "generate-video", fixtures / "video.mp4"], check=True)
            with wave.open(str(fixtures / "audio.wav"), "wb") as audio:
                audio.setnchannels(1)
                audio.setsampwidth(2)
                audio.setframerate(48000)
                audio.writeframes(bytes(48000 * 2 * 30))

            class QuietHandler(http.server.SimpleHTTPRequestHandler):
                def log_message(self, *_):
                    pass

            fixture_server = http.server.ThreadingHTTPServer(
                ("127.0.0.1", 0), partial(QuietHandler, directory=str(fixtures))
            )
            threading.Thread(target=fixture_server.serve_forever, daemon=True).start()
            stack.callback(fixture_server.server_close)
            stack.callback(fixture_server.shutdown)
            player_html = bundle / "Contents/MacOS/assets/player/video.html"
            if args.online_youtube:
                html = (ROOT / "windows-client/desktop/player/video.html").read_text()
            else:
                video_url = f"http://127.0.0.1:{fixture_server.server_port}/video.mp4"
                html = f'''<!doctype html><meta charset="utf-8"><style>html,body{{margin:0;width:100%;height:100%;background:#000}}video{{width:100%;height:100%}}</style>
<video id="fixture" muted playsinline src="{video_url}"></video><script>
const video=document.getElementById('fixture'),report=v=>window.chrome.webview.postMessage(v);
window.startRequestedVideo=()=>{{video.currentTime=Number(new URLSearchParams(location.search).get('start')||0)/1000;
video.play().then(()=>report('playing')).catch(()=>report('error'));}};
video.onpause=()=>report('pause:'+Math.round(video.currentTime*1000));
video.onerror=()=>report('error');report('ready');</script>'''
            player_html.write_text(html)
            subprocess.run(
                [
                    ROOT / ".tools/python/bin/python",
                    ROOT / "windows-client/scripts/sign-macos-local.py",
                    "--prepare-helper",
                    bundle,
                    bundle,
                ],
                check=True,
                stdout=subprocess.DEVNULL,
            )
            run = json.loads((output / "run.json").read_text())
            run["binarySha256"] = hashlib.sha256(args.binary.read_bytes()).hexdigest()
            run["onlineHtmlSha256"] = hashlib.sha256(player_html.read_bytes()).hexdigest()
            (output / "run.json").write_text(json.dumps(run, indent=2) + "\n")
        database = work / "workspace.json"
        subprocess.run(
            [server, "init", "--offline", "--data", database], check=True, stdout=subprocess.DEVNULL
        )
        owner = subprocess.check_output([server, "owner-code", "--offline", "--data", database])
        code = re.search(rb"(?m)^([A-Za-z0-9_-]{43})\r?$", owner)[1].decode()
        if args.phase == "sequence":
            data = json.loads(database.read_text())
            channel = next(c["id"] for c in data["channels"] if c["kind"] == "text")
            data["filesByDefault"] = True
            files = work / "files"
            files.mkdir()
            attachments = []
            for name in ("video.mp4", "audio.wav"):
                identifier = secrets.token_urlsafe(32)
                shutil.copyfile(fixtures / name, files / identifier)
                attachments.append(
                    {"id": identifier, "name": name, "size": (fixtures / name).stat().st_size}
                )
            author = secrets.token_urlsafe(32)
            base_message = {
                "authorId": author,
                "name": "Synthetic memory fixture",
                "createdAt": int(time.time() * 1000),
            }
            link_id = secrets.token_urlsafe(32)
            data["messages"].setdefault(channel, []).extend(
                [
                    {
                        **base_message,
                        "id": secrets.token_urlsafe(32),
                        "clientId": secrets.token_urlsafe(32),
                        "text": "Synthetic local media",
                        "attachments": attachments,
                    },
                    {
                        **base_message,
                        "id": link_id,
                        "clientId": secrets.token_urlsafe(32),
                        "text": "https://www.youtube.com/watch?v=umogLehRxgc",
                    },
                ]
            )
            database.write_text(json.dumps(data))
            env["NIMBO_QA_LINK_MESSAGE_ID"] = link_id
        signal, tcp, udp, api = port(), port(), port(socket.SOCK_DGRAM), port()
        key, secret = "nimbo-memory-local", secrets.token_urlsafe(40)
        config = work / "livekit.yaml"
        config.write_text(
            f"port: {signal}\nbind_addresses: ['127.0.0.1']\nrtc:\n"
            "  ips:\n    includes: ['127.0.0.1/32']\n  use_external_ip: false\n"
            f"  enable_loopback_candidate: true\n  tcp_port: {tcp}\n  udp_port: {udp}\n"
            f"keys:\n  {key}: '{secret}'\nlogging:\n  level: warn\n"
        )
        rtc_log = stack.enter_context((work / "rtc.log").open("wb"))
        rtc = subprocess.Popen(
            [ROOT / ".tools/livekit-server", "--config", config],
            env=env,
            stdout=rtc_log,
            stderr=rtc_log,
        )
        stack.callback(stop, rtc)
        wait_ready(rtc, f"http://127.0.0.1:{signal}/")
        origin = f"http://127.0.0.1:{api}"
        env.update(
            NIMBO_DATA_FILE=str(database),
            NIMBO_LISTEN=f"127.0.0.1:{api}",
            NIMBO_ORIGIN=origin,
            NIMBO_TEST_PASSWORD=secrets.token_urlsafe(30),
            LIVEKIT_API_KEY=key,
            LIVEKIT_API_SECRET=secret,
            LIVEKIT_URL=f"ws://127.0.0.1:{signal}",
            LIVEKIT_API_URL=f"http://127.0.0.1:{signal}",
        )
        api_log = stack.enter_context((work / "api.log").open("wb"))
        api_process = subprocess.Popen([server], cwd=work, env=env, stdout=api_log, stderr=api_log)
        stack.callback(stop, api_process)
        wait_ready(api_process, origin + "/healthz")
        env.update(
            NIMBO_NATIVE_TEST_URL=origin,
            NIMBO_NATIVE_TEST_CODE=code,
            NIMBO_QA_ARTIFACTS=str(output),
            NIMBO_QA_SILENT_OUTPUT="1",
            NIMBO_QA_MEMORY_PHASE=args.phase,
            NIMBO_QA_MEMORY_CYCLES=str(args.cycles),
            NIMBO_QA_SEQUENCE_STAGES=args.sequence_stages,
            QTEST_FUNCTION_TIMEOUT="900000" if args.phase == "sequence" else "300000",
        )
        if args.phase == "sequence":
            env["NIMBO_QA_VIDEO_FIXTURE"] = str(fixtures / "video.mp4")
            env["NIMBO_QA_AUDIO_FIXTURE"] = str(fixtures / "audio.wav")
        if args.offscreen:
            env["NIMBO_QA_MEMORY_OFFSCREEN"] = "1"
        if args.vmmap:
            env["NIMBO_QA_VM_SNAPSHOT"] = "1"
        if args.heap_stacks:
            env["MallocStackLogging"] = "1"
            env["NIMBO_QA_VM_SNAPSHOT"] = "1"
            env["NIMBO_QA_HEAP_STACKS"] = "1"
        if args.allocator_relief_experiment:
            env["NIMBO_QA_ALLOCATOR_RELIEF_EXPERIMENT"] = "1"
            if args.allocator_relief_zone == "all":
                env["NIMBO_QA_ALLOCATOR_RELIEF_ALL_ZONES"] = "1"
        if args.final_quiet_cleanup:
            env["NIMBO_QA_FINAL_QUIET_CLEANUP"] = "1"
        if args.quiet_cleanup:
            env["NIMBO_QA_QUIET_CLEANUP"] = "1"
        if args.online_youtube:
            env["NIMBO_QA_ONLINE_YOUTUBE"] = "1"
        if args.physical_camera:
            env["NIMBO_QA_PHYSICAL_CAMERA"] = "1"
        if not args.show_window and not args.offscreen:
            env["NIMBO_QA_MEMORY_HIDE"] = "1"
        if args.blur:
            env["NIMBO_QA_MEMORY_BLUR"] = "1"
        command = [args.binary.resolve(), "-o", str(output / "tests.txt") + ",txt"]
        if args.check_leaks:
            env["MallocStackLogging"] = "1"
            if not args.launchservices:
                command = ["leaks", "--atExit", "--", *command]
        if args.launchservices:
            bundle = args.binary.resolve().parents[2]
            if bundle.suffix != ".app":
                raise ValueError("LaunchServices requires a binary inside a QA .app")
            if args.check_leaks:
                env["NIMBO_QA_MEMORY_LEAK_HOLD"] = "1"
            command = ["open", "-n", "-g", "-W", str(bundle)]
            if not args.show_window and not args.offscreen:
                command.insert(3, "-j")
            for name, value in env.items():
                if name.startswith(("NIMBO_", "Malloc", "QTEST_")) or name in ("LANG", "LC_ALL"):
                    command.extend(["--env", f"{name}={value}"])
            command.extend(
                [
                    "--stdout",
                    str(output / "app.log"),
                    "--stderr",
                    str(output / "app.log"),
                    "--args",
                    "-o",
                    str(output / "tests.txt") + ",txt",
                ]
            )
        result = subprocess.Popen(command, cwd=ROOT, env=env)
        stack.callback(stop, result)
        deadline = time.monotonic() + (900 if args.phase == "sequence" else 300)
        leaks_checked = False
        seen_samples = 0
        while result.poll() is None:
            if time.monotonic() > deadline:
                raise TimeoutError("Memory cycle test timed out")
            memory = output / "memory.jsonl"
            if (args.vmmap or args.heap_stacks or args.webkit_processes) and memory.exists():
                lines = memory.read_text().splitlines()
                for index, line in enumerate(lines[seen_samples:], seen_samples):
                    item = json.loads(line)
                    if item["state"] in (
                        "quiet-server",
                        "loaded",
                        "active",
                        "paused-1s",
                        "paused-30s",
                    ):
                        name = f"vmmap-{index:03d}-{item['phase']}-{item['state']}.txt"
                        with (output / name).open("w") as mapping:
                            subprocess.run(
                                ["vmmap", "-summary", str(item["pid"])],
                                stdout=mapping,
                                stderr=subprocess.STDOUT,
                                timeout=20,
                                check=False,
                            )
                        if args.heap_stacks and item["state"] in (
                            "quiet-server",
                            "loaded",
                            "paused-1s",
                            "paused-30s",
                        ):
                            prefix = f"heap-{index:03d}-{item['phase']}-{item['state']}"
                            for suffix, invocation in [
                                (
                                    "classes",
                                    ["heap", "--noContent", "--showSizes", "-s", str(item["pid"])],
                                ),
                                ("stacks", ["malloc_history", str(item["pid"]), "-allBySize"]),
                            ]:
                                with (output / f"{prefix}-{suffix}.txt").open("w") as heap_log:
                                    subprocess.run(
                                        invocation,
                                        stdout=heap_log,
                                        stderr=subprocess.STDOUT,
                                        timeout=100,
                                        check=False,
                                    )
                        if (
                            args.heap_addresses
                            and item["phase"] in ("baseline", "quiet-channel")
                            and item["state"] in ("quiet-server", "paused-30s")
                        ):
                            prefix = f"heap-{index:03d}-{item['phase']}-{item['state']}"
                            for suffix, invocation in [
                                (
                                    "addresses",
                                    ["heap", "--noContent", "--addresses=all", str(item["pid"])],
                                ),
                                ("regions", ["vmmap", "-w", str(item["pid"])]),
                            ]:
                                with (output / f"{prefix}-{suffix}.txt").open("w") as capture:
                                    subprocess.run(
                                        invocation,
                                        stdout=capture,
                                        stderr=subprocess.STDOUT,
                                        timeout=100,
                                        check=False,
                                    )
                        (output / f".vmmap-{item['phase']}-{item['cycle']}-{item['state']}").touch()
                    if args.webkit_processes:
                        capture_webkit_processes(output, item)
                seen_samples = len(lines)
            if args.launchservices and args.check_leaks and not leaks_checked and memory.exists():
                lines = memory.read_text().splitlines()
                if lines:
                    last = json.loads(lines[-1])
                    if last.get("state") == "window-destroyed":
                        with (output / "leaks.txt").open("w") as leak_log:
                            subprocess.run(
                                ["leaks", str(last["pid"])],
                                stdout=leak_log,
                                stderr=subprocess.STDOUT,
                                timeout=30,
                                check=False,
                            )
                        leaks_checked = True
            time.sleep(0.25)
        report = (output / "tests.txt").read_text()
        (output / "synthetic-server.log").write_bytes((work / "api.log").read_bytes())
        print(report)
        if result.returncode:
            return result.returncode
        return 0 if re.search(r"Totals:\s*\d+ passed, 0 failed, 0 skipped", report) else 1


if __name__ == "__main__":
    raise SystemExit(main())
