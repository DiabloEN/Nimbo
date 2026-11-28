import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import host
import retire_scanner
import server_update


@unittest.skipUnless(os.name == "posix", "Linux host migration")
class RetirementTests(unittest.TestCase):
    def test_retries_after_api_restart_without_touching_data_or_other_instances(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for folder in ("private", "data", "storage/antivirus-db", "antivirus", "registry"):
                (root / folder).mkdir(parents=True)
            (root / "data/workspace.json").write_bytes(b"history")
            (root / "storage/antivirus-db/daily").write_bytes(b"database")
            (root / "private/nimbo.env").write_text("KEEP=1\nNIMBO_CLAMD_ADDRESS=old\n")
            (root / "installation.json").write_text(json.dumps(dict(project="nimbo-1234", apiPort=1234, antivirus=True)))
            services = {"antivirus": {"image": "nimbo-1234-antivirus:local", "mem_limit": "3g"},
                        "nimbo": {"volumes": ["keep", retire_scanner.MOUNT]}, "livekit": {}, "caddy": {}}
            (root / "compose.json").write_text(json.dumps(dict(name="nimbo-1234", services=services)))
            registry = root / "registry/instances.json"
            registry.write_text(json.dumps({"other": {"memoryMiB": 1280}, "nimbo-1234": {"directory": str(root), "memoryMiB": 4608}}))
            with (patch.object(host, "REGISTRY", registry.parent),
                  patch.object(os.path, "ismount", side_effect=lambda p: Path(p) == root/"storage"),
                  patch.object(server_update.Instance, "running_version", return_value="server-v0.5.21"),
                  patch.object(server_update.Instance, "compose") as compose,
                  patch.object(server_update.Instance, "ready", side_effect=[ValueError("interrupted"), None])):
                with self.assertRaisesRegex(ValueError, "interrupted"):
                    retire_scanner.retire(root)
                retire_scanner.retire(root)
                count = compose.call_count
                retire_scanner.retire(root)
                self.assertEqual(compose.call_count, count)
            self.assertEqual(json.loads(registry.read_bytes())["nimbo-1234"]["memoryMiB"], 1536)
            self.assertEqual(json.loads(registry.read_bytes())["other"], {"memoryMiB": 1280})
            self.assertEqual((root / "data/workspace.json").read_bytes(), b"history")
            self.assertEqual((root / "private/nimbo.env").read_text(), "KEEP=1\n")
            self.assertEqual((root / "private/before-scanner-retirement/antivirus-db/daily").read_bytes(), b"database")
            self.assertEqual(json.loads((root/"compose.json").read_bytes())["services"],
                             {"nimbo": {"volumes": ["keep"]}, "livekit": {}, "caddy": {}})
