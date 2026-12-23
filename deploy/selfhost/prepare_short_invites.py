#!/usr/bin/env python3
"""Prepare the existing Nimbo reverse proxy before upgrading its API binary."""

import argparse
import copy
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile
import time
from urllib.parse import urlsplit

from not_found import SHORT_INVITATION_MATCH
from server_update import atomic


LOG_FIELDS = {
    "request>uri": {
        "filter": "regexp",
        "regexp": r"^/[A-Za-z0-9_-]{16}(?:[/?].*)?$|\?.*$",
        "value": "[redacted]",
    },
    "request>headers>Referer": {"filter": "delete"},
    "resp_headers>Location": {"filter": "regexp", "regexp": r"^/#/(?:invite|i)/.*$", "value": "[redacted]"},
}


def configure(caddy, domain, api_port):
    """Modify only the installed application's document matcher and log encoder."""
    result = copy.deepcopy(caddy)
    documents = []
    proxies = []
    for server in result["apps"]["http"]["servers"].values():
        for route in server.get("routes", []):
            matchers = route.get("match", [])
            if len(matchers) != 1 or matchers[0].get("host") != [domain]:
                continue
            match = matchers[0]
            handles = route.get("handle", [])
            if (len(handles) == 1 and handles[0].get("handler") == "static_response"
                    and handles[0].get("status_code") == 404
                    and match.get("method") == ["GET", "HEAD"]
                    and match.get("header", {}).get("Accept") == ["*text/html*"]
                    and isinstance(match.get("not"), list)):
                documents.append(match["not"])
            if (len(handles) == 1 and handles[0].get("handler") == "reverse_proxy"
                    and handles[0].get("upstreams") == [{"dial": f"127.0.0.1:{api_port}"}]):
                proxies.append((match, handles[0]))
    if len(documents) != 1 or len(proxies) != 1:
        raise ValueError("SHORT_INVITE_PROXY_LAYOUT: unsupported Caddy configuration; see self-host README")
    if SHORT_INVITATION_MATCH not in documents[0]:
        documents[0].append(copy.deepcopy(SHORT_INVITATION_MATCH))

    logs = result.setdefault("logging", {}).setdefault("logs", {})
    if set(logs) - {"default"}:
        raise ValueError("SHORT_INVITE_PROXY_LOGS: custom log encoders require manual review")
    default = logs.setdefault("default", {})
    encoder = default.get("encoder", {"format": "json"})
    if encoder.get("format") != "filter":
        if encoder.get("format") != "json":
            raise ValueError("SHORT_INVITE_PROXY_LOGS: expected JSON encoder")
        encoder = {"format": "filter", "wrap": encoder, "fields": {}}
        default["encoder"] = encoder
    fields = encoder.setdefault("fields", {})
    for name, rule in LOG_FIELDS.items():
        if name in fields and fields[name] != rule:
            raise ValueError("SHORT_INVITE_PROXY_LOGS: existing conflicting redaction rule")
        fields[name] = copy.deepcopy(rule)

    match, proxy = proxies[0]
    web_enabled = set(match) == {"host"}
    request_headers = proxy.setdefault("headers", {}).setdefault("request", {})
    if web_enabled:
        request_headers.setdefault("set", {})["X-Nimbo-Short-Invites"] = ["2"]
    else:
        # API-only installations keep the legacy URL and never advertise a web route.
        request_headers.setdefault("set", {}).pop("X-Nimbo-Short-Invites", None)
    return result, web_enabled


def prepare(root):
    import fcntl

    if os.geteuid() != 0:
        raise ValueError("Run as root on the Nimbo host")
    root = root.resolve(strict=True)
    for path in (root, root / "installation.json", root / "caddy.json", root / "private"):
        info = path.stat()
        if path.is_symlink() or info.st_uid != 0 or info.st_mode & 0o022:
            raise ValueError("Unsafe installation path")
    settings = json.loads((root / "installation.json").read_bytes())
    public_origin = settings.get("origin")
    if not public_origin:
        # Legacy instances keep the origin in the host-owned API environment.
        env = (root / "private/nimbo.env").read_text(encoding="utf-8")
        values = [line.partition("=")[2] for line in env.splitlines() if line.startswith("NIMBO_ORIGIN=")]
        if len(values) != 1:
            raise ValueError("Missing installed application origin")
        public_origin = values[0]
    origin = urlsplit(public_origin)
    if origin.scheme != "https" or not origin.hostname or origin.path not in ("", "/"):
        raise ValueError("Invalid installed HTTPS origin")
    composefile = root / settings.get("composeFile", "compose.json")
    if composefile.parent != root or composefile.name not in ("compose.json", "compose.yaml"):
        raise ValueError("Unexpected Compose configuration")
    compose = ["docker", "compose", "--project-directory", str(root), "-f", str(composefile)]
    proxy_file = root / "caddy.json"
    with (root / ".control.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if any((root / name).exists() for name in ("updates/requests/install", "updates/maintenance", "private/update-transaction.json")):
            raise ValueError("Another update is in progress")
        original = proxy_file.read_bytes()
        candidate, enabled = configure(json.loads(original), origin.hostname, settings["apiPort"])
        if candidate == json.loads(original):
            return {"changed": False, "webShortLinks": enabled}
        backup = Path(tempfile.mkdtemp(prefix="before-short-invites-", dir=root / "private"))
        shutil.copy2(proxy_file, backup / "caddy.json")
        staged = backup / "candidate.json"
        staged.write_text(json.dumps(candidate, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        subprocess.run(compose + ["run", "--rm", "--no-deps", "-v", f"{staged}:/etc/caddy/candidate.json:ro",
                                   "caddy", "validate", "--config", "/etc/caddy/candidate.json"], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        mode = stat.S_IMODE(proxy_file.stat().st_mode)
        def restart():
            subprocess.run(compose + ["up", "-d", "--no-deps", "--force-recreate", "caddy"], check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        def healthy():
            for _ in range(15):
                result = subprocess.run(["curl", "-fsS", "--max-time", "3", "--noproxy", "*", "--resolve",
                                         f"{origin.hostname}:{origin.port or 443}:127.0.0.1", public_origin.rstrip("/") + "/healthz"],
                                        capture_output=True)
                if result.returncode == 0 and json.loads(result.stdout).get("status") == "ok":
                    return
                time.sleep(1)
            raise RuntimeError("SHORT_INVITE_PROXY_HEALTH: Caddy health check failed")
        try:
            atomic(proxy_file, staged.read_bytes(), mode)
            restart()
            healthy()
        except BaseException:
            atomic(proxy_file, original, mode)
            restart()
            healthy()
            raise
        return {"changed": True, "webShortLinks": enabled, "backup": str(backup)}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--directory", required=True, type=Path)
    args = parser.parse_args()
    print(json.dumps(prepare(args.directory)))
