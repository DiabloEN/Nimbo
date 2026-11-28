"""One-time host migration for official Compose installations upgraded from 0.5.20 or earlier."""
import argparse
import os
from pathlib import Path
import shutil
import tempfile

import host
import server_update as update


MOUNT = "./antivirus/run:/run/nimbo-antivirus:ro"
VARIABLES = ("NIMBO_CLAMD_ADDRESS=", "NIMBO_ANTIVIRUS_MANAGER_SOCKET=")


def retire(root):
    import fcntl

    root = root.resolve(strict=True)
    app = update.Instance(root)
    project = app.config["project"]
    if app.composefile != root / "compose.json" or not os.path.ismount(root / "storage"):
        raise ValueError("Expected an official installation with its storage mounted")
    with (root / ".control.lock").open("a") as lock, host.registry_lock() as records:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        current = app.running_version()
        if (update.version(current) or ()) < (0, 5, 21) or app.pending.exists() or app.journal.exists():
            raise ValueError("Finish the upgrade to server-v0.5.21 or newer first")
        record = records[project]
        if Path(record["directory"]).resolve() != root:
            raise ValueError("Instance registry does not match the selected directory")
        config = update.read_json(app.composefile)
        services = config["services"]
        backup = root / "private" / "before-scanner-retirement"
        env = root / "private" / "nimbo.env"
        if config.get("name") != project:
            raise ValueError("Compose project name mismatch")
        if not backup.exists():
            if "antivirus" not in services:
                return
            scanner = services["antivirus"]
            if scanner.get("image") != project + "-antivirus:local" or MOUNT not in services["nimbo"]["volumes"]:
                raise ValueError("Custom scanner configuration requires manual migration")
            if scanner.get("mem_limit") != "3g" or record["memoryMiB"] <= 3072:
                raise ValueError("Unexpected instance memory reservation")
            with tempfile.TemporaryDirectory(dir=backup.parent) as tmp:
                staged = Path(tmp) / "config"
                staged.mkdir(mode=0o700)
                for path in (app.composefile, root / "installation.json", env):
                    shutil.copy2(path, staged / path.name)
                update.write_json(staged / "reservation.json", record)
                staged.rename(backup)
        if (backup / "complete").exists():
            return
        if "antivirus" in services:
            app.compose("rm", "--stop", "--force", "antivirus")
            del services["antivirus"]
            services["nimbo"]["volumes"].remove(MOUNT)
            update.write_json(app.composefile, config)
        lines = env.read_text().splitlines(keepends=True)
        update.atomic(env, "".join(line for line in lines if not line.startswith(VARIABLES)).encode())
        app.config.pop("antivirus", None)
        update.write_json(root / "installation.json", app.config)
        app.compose("up", "-d", "--no-deps", "--no-build", "nimbo")
        app.ready(current)
        original = update.read_json(backup / "reservation.json")["memoryMiB"]
        if record["memoryMiB"] not in (original, original - 3072):
            raise ValueError("Instance memory reservation changed during migration")
        record["memoryMiB"] = original - 3072
        update.write_json(host.REGISTRY / "instances.json", records)
        # Retain the old files for a deliberate downgrade, outside active storage.
        for path in (root / "antivirus", root / "storage" / "antivirus-db"):
            dest = backup / path.name
            if path.is_symlink() or os.path.ismount(path):
                raise ValueError("Unexpected scanner directory: " + str(path))
            if path.exists():
                if dest.exists():
                    raise ValueError("Incomplete backup. Keep both paths and inspect: " + str(dest))
                shutil.move(str(path), str(dest))
        update.atomic(backup / "complete", b"ok\n")
        print("Retired scanner. Private rollback files:", backup)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    if os.geteuid() != 0:
        parser.error("Run with sudo")
    retire(args.directory)
