"""Task 7: synthetic transfer fixtures only; no Docker, host or personal data."""

import contextlib
import io
import json
import os
from pathlib import Path
import struct
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch

import migrate


class MigrationTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.source = self.install("source")
        data = self.source / "storage/data"
        (data / "files").mkdir()
        (data / "files/sample.bin").write_bytes(b"example attachment\x00")
        (data / "workspace.json").write_text(
            json.dumps(
                {
                    "users": [{"name": "Synthetic", "key": "fixture-profile-key"}],
                    "roles": {"reader": ["read"]},
                    "storage": {"limit": 1048576},
                    "channels": [{"acl": {"write": ["owner"]}}],
                }
            )
        )
        self.archive = self.base / "transfer.tar.gz"

    def install(self, name):
        root = self.base / name
        (root / "storage/data").mkdir(parents=True)
        (root / "private").mkdir()
        (root / "nimbo-server").write_bytes(b"same-version-binary-fixture")
        env = {key: name + "-" + key.lower() for key in migrate.REQUIRED}
        env.update(NIMBO_ORIGIN="https://" + name + ".example", NIMBO_OWNER_KEY=name + "-owner")
        (root / "private/nimbo.env").write_text(
            "\n".join(k + "=" + v for k, v in env.items()) + "\n"
        )
        (root / "private/livekit.yaml").write_text(
            json.dumps(
                {
                    "keys": {env["LIVEKIT_API_KEY"]: env["LIVEKIT_API_SECRET"]},
                    "port": 7880 if name == "source" else 8880,
                }
            )
        )
        return root

    def snapshot(self):
        with contextlib.redirect_stdout(io.StringIO()):
            migrate.create_archive(self.source, self.archive)

    def host_mocks(self):
        stack = contextlib.ExitStack()
        stack.enter_context(
            patch.object(migrate, "installation_lock", lambda _: contextlib.nullcontext())
        )
        stack.enter_context(
            patch.object(migrate, "validate_root", return_value={"project": "test"})
        )
        stack.enter_context(patch.object(migrate, "pause_updates", return_value=[]))
        stack.enter_context(patch.object(migrate, "running", return_value=[]))
        stack.enter_context(patch.object(migrate, "compose", return_value=""))
        stack.enter_context(contextlib.redirect_stdout(io.StringIO()))
        return stack

    def mutate(self, transform):
        other = self.base / "changed.tar.gz"
        with tarfile.open(self.archive, "r:gz") as source, tarfile.open(other, "w:gz") as target:
            for item in source:
                body = source.extractfile(item).read() if item.isfile() else None
                item, body = transform(item, body)
                target.addfile(item, io.BytesIO(body) if body is not None else None)
        self.archive = other

    def test_verify_and_complete_data_restore(self):
        self.snapshot()
        manifest, identity, _ = migrate.verify_archive(self.archive, self.base / "stage")
        self.assertEqual(migrate.inventory(self.base / "stage/data"), manifest["entries"])
        self.assertEqual(identity["NIMBO_SESSION_NAMESPACE"], "source-nimbo_session_namespace")
        self.assertEqual(
            (self.base / "stage/data/workspace.json").read_bytes(),
            (self.source / "storage/data/workspace.json").read_bytes(),
        )

    def test_restore_keeps_destination_network_and_rollback_then_final_restore(self):
        self.snapshot()
        dest = self.install("destination")
        pristine = (dest / "private/nimbo.env").read_bytes()
        with self.host_mocks():
            migrate.restore(dest, self.archive)
            env = migrate.env_values((dest / "private/nimbo.env").read_text())
            self.assertEqual(env["NIMBO_ORIGIN"], "https://destination.example")
            self.assertEqual(env["NIMBO_OWNER_KEY"], "source-owner")
            self.assertEqual(json.loads((dest / "private/livekit.yaml").read_text())["port"], 8880)
            with self.assertRaisesRegex(migrate.TransferError, "DESTINATION_NOT_EMPTY"):
                migrate.restore(dest, self.archive)
            migrate.rollback_locked(dest)
            migrate.rollback_locked(dest)
            self.assertEqual((dest / "private/nimbo.env").read_bytes(), pristine)
            self.assertFalse(any((dest / "storage/data").iterdir()))
            self.assertEqual(
                len(list((dest / "storage").glob("migration-*/retained-import/workspace.json"))), 1
            )
            migrate.restore(dest, self.archive)

    def test_version_mismatch_no_mutation(self):
        self.snapshot()
        dest = self.install("destination")
        (dest / "nimbo-server").write_bytes(b"different version")
        with self.host_mocks(), self.assertRaisesRegex(migrate.TransferError, "VERSION_MISMATCH"):
            migrate.restore(dest, self.archive)
        self.assertFalse((dest / ".migration.json").exists())

    def test_running_destination_rejected(self):
        self.snapshot()
        dest = self.install("destination")
        with self.host_mocks(), patch.object(migrate, "running", return_value=["nimbo"]):
            with self.assertRaisesRegex(migrate.TransferError, "DESTINATION_RUNNING"):
                migrate.restore(dest, self.archive)

    def test_restore_failure_rolls_back(self):
        self.snapshot()
        dest = self.install("destination")
        original = (dest / "private/nimbo.env").read_bytes()
        with (
            self.host_mocks(),
            patch.object(migrate, "compose", side_effect=migrate.TransferError("fixture")),
        ):
            with self.assertRaisesRegex(migrate.TransferError, "fixture"):
                migrate.restore(dest, self.archive)
        self.assertFalse(any((dest / "storage/data").iterdir()))
        self.assertEqual((dest / "private/nimbo.env").read_bytes(), original)

    def test_changed_file_hash_rejected(self):
        self.snapshot()
        self.mutate(
            lambda item, body: (item, b"X" * len(body))
            if item.name == "data/workspace.json"
            else (item, body)
        )
        with self.assertRaisesRegex(migrate.TransferError, "CHECKSUM"):
            migrate.verify_archive(self.archive)

    def test_archive_cannot_overwrite(self):
        self.snapshot()
        with self.assertRaisesRegex(migrate.TransferError, "ARCHIVE_EXISTS"):
            migrate.create_archive(self.source, self.archive)

    def test_link_rejected(self):
        self.snapshot()

        def link(item, body):
            if item.name == "data/workspace.json":
                item.type, item.linkname, item.size = tarfile.SYMTYPE, "/etc/passwd", 0
                body = None
            return item, body

        self.mutate(link)
        with self.assertRaisesRegex(migrate.TransferError, "SPECIAL_FILE"):
            migrate.verify_archive(self.archive)

    def test_parent_escape_rejected(self):
        self.snapshot()
        old, new = "data/workspace.json", "data/../../escape"

        def escape(item, body):
            if item.name == "manifest.json":
                value = json.loads(body)
                value["entries"][new] = value["entries"].pop(old)
                body = json.dumps(value).encode()
                item.size = len(body)
            elif item.name == old:
                item.name = new
            return item, body

        self.mutate(escape)
        with self.assertRaisesRegex(migrate.TransferError, "UNSAFE_PATH"):
            migrate.verify_archive(self.archive)
        self.assertFalse((self.base / "escape").exists())

    def test_source_resumed_after_snapshot_failure(self):
        with (
            self.host_mocks(),
            patch.object(migrate, "running", side_effect=[["nimbo", "livekit"], []]),
            patch.object(migrate, "create_archive", side_effect=OSError("fixture")),
            patch.object(migrate, "compose") as command,
        ):
            with self.assertRaises(OSError):
                migrate.export(self.source, self.archive, True)
            self.assertIn(
                unittest.mock.call(self.source, "start", "nimbo", "livekit"), command.call_args_list
            )

    def test_final_snapshot_does_not_resume(self):
        with (
            self.host_mocks(),
            patch.object(migrate, "running", side_effect=[["nimbo"], []]),
            patch.object(migrate, "compose") as command,
        ):
            migrate.export(self.source, self.archive, False)
            self.assertFalse(any("start" in call.args for call in command.call_args_list))

    def test_failed_pause_restores_all_already_touched_units(self):
        calls = []

        def command(*args):
            calls.append(args)
            if args[1] == "stop" and args[2].endswith(".path"):
                raise migrate.TransferError("fixture-pause")

        with (
            patch.object(migrate.subprocess, "run", return_value=unittest.mock.Mock(returncode=0)),
            patch.object(migrate, "run", side_effect=command),
        ):
            with self.assertRaisesRegex(migrate.TransferError, "fixture-pause"):
                migrate.pause_updates({"project": "test"})
        self.assertIn(("systemctl", "start", "nimbo-test-updates.timer"), calls)
        self.assertIn(("systemctl", "start", "nimbo-test-updates.path"), calls)

    def test_failed_source_start_still_restores_update_triggers(self):
        with (
            patch.object(migrate, "compose", side_effect=OSError("fixture")),
            patch.object(migrate, "run") as command,
            contextlib.redirect_stderr(io.StringIO()),
        ):
            with self.assertRaisesRegex(migrate.TransferError, "RESUME_INCOMPLETE"):
                migrate.resume_source(self.source, ["nimbo"], ["test.timer", "test.path"])
            self.assertEqual(command.call_count, 2)

    @unittest.skipUnless(hasattr(os, "setxattr"), "Linux xattr support required")
    def test_xattr_preserved(self):
        path = self.source / "storage/data/workspace.json"
        os.setxattr(path, "user.nimbo-test", b"synthetic-acl-marker")
        self.snapshot()
        migrate.verify_archive(self.archive, self.base / "stage")
        self.assertEqual(
            os.getxattr(self.base / "stage/data/workspace.json", "user.nimbo-test"),
            b"synthetic-acl-marker",
        )

    @unittest.skipUnless(
        sys.platform == "linux" and hasattr(os, "geteuid") and os.geteuid() == 0,
        "Linux root and POSIX ACL filesystem required",
    )
    def test_linux_service_uid_and_posix_acl_preserved(self):
        path = self.source / "storage/data/workspace.json"
        os.chown(path, 65532, 65532)
        os.chmod(path, 0o600)
        acl = struct.pack("<I", 2) + b"".join(
            struct.pack("<HHI", tag, permissions, identity)
            for tag, permissions, identity in (
                (1, 6, 0xFFFFFFFF),
                (2, 4, 12345),
                (4, 0, 0xFFFFFFFF),
                (16, 4, 0xFFFFFFFF),
                (32, 0, 0xFFFFFFFF),
            )
        )
        os.setxattr(path, "system.posix_acl_access", acl)
        self.snapshot()
        manifest, _, _ = migrate.verify_archive(self.archive, self.base / "stage")
        target = self.base / "stage/data/workspace.json"
        self.assertEqual((target.stat().st_uid, target.stat().st_gid), (65532, 65532))
        self.assertEqual(os.getxattr(target, "system.posix_acl_access"), acl)
        self.assertEqual(migrate.inventory(self.base / "stage/data"), manifest["entries"])


if __name__ == "__main__":
    unittest.main()
