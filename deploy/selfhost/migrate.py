#!/usr/bin/env python3
"""Nimbo transfer helper 1, Python standard library only. Linux root for host actions.

Archives contain credentials and private messages. They are NOT encrypted.
Never run an untrusted archive or replace installation executables from one.
"""

import argparse
import base64
import contextlib
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import uuid

FORMAT = 1
IDENTITY = (
    "LIVEKIT_API_KEY",
    "LIVEKIT_API_SECRET",
    "NIMBO_TEST_PASSWORD",
    "NIMBO_SESSION_NAMESPACE",
    "NIMBO_OWNER_KEY",
    "NIMBO_ADMIN_PASSWORD",
    "NIMBO_ADMIN_PROFILE_KEY",
)
REQUIRED = IDENTITY[:4]


class TransferError(Exception):
    pass


def require(condition, code):
    if not condition:
        raise TransferError(code)


def digest(path):
    with path.open("rb") as source:
        return stream_digest(source)


def stream_digest(source):
    result = hashlib.sha256()
    while block := source.read(1024 * 1024):
        result.update(block)
    return result.hexdigest()


def atomic(path, body):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as output:
        temporary = Path(output.name)
        try:
            os.chmod(temporary, 0o600)
            output.write(body)
            output.flush()
            os.fsync(output.fileno())
        except BaseException:
            temporary.unlink(missing_ok=True)
            raise
    temporary.replace(path)
    sync_directory(path.parent)


def sync_directory(path):
    if sys.platform == "linux":
        fd = os.open(path, os.O_RDONLY | os.O_DIRECTORY)
        try:
            os.fsync(fd)
        finally:
            os.close(fd)


def durable_rename(source, target):
    source.rename(target)
    sync_directory(source.parent)
    sync_directory(target.parent)


def write_json(path, value):
    atomic(path, json.dumps(value, ensure_ascii=False).encode())


def env_values(body):
    result = {}
    for line in body.splitlines():
        if not line or line.startswith("#"):
            continue
        key, sep, value = line.partition("=")
        require(
            sep and key not in result and re.fullmatch(r"[A-Z_0-9]+", key), "TRANSFER_ENV_FORMAT"
        )
        result[key] = value
    return result


def metadata(path):
    info = path.lstat()
    require(stat.S_ISREG(info.st_mode) or stat.S_ISDIR(info.st_mode), "TRANSFER_SPECIAL_FILE")
    attrs = {}
    if hasattr(os, "listxattr"):
        for key in os.listxattr(path, follow_symlinks=False):
            attrs[key] = base64.b64encode(os.getxattr(path, key, follow_symlinks=False)).decode()
    result = dict(
        mode=stat.S_IMODE(info.st_mode),
        uid=info.st_uid,
        gid=info.st_gid,
        kind="directory" if path.is_dir() else "file",
        xattrs=attrs,
    )
    require(not result["mode"] & 0o7000, "TRANSFER_SPECIAL_MODE")
    if path.is_file():
        result.update(size=info.st_size, sha256=digest(path))
    return result


def inventory(data):
    require(data.is_dir() and not data.is_symlink(), "TRANSFER_DATA_PATH")
    result = {"data": metadata(data)}
    for path in sorted(data.rglob("*")):
        result["data/" + path.relative_to(data).as_posix()] = metadata(path)
    return result


def create_archive(root, archive):
    require(not archive.exists(), "TRANSFER_ARCHIVE_EXISTS")
    data = root / "storage/data"
    require((data / "workspace.json").is_file(), "TRANSFER_SOURCE_EMPTY")
    env = env_values((root / "private/nimbo.env").read_text())
    require(all(env.get(key) for key in REQUIRED), "TRANSFER_IDENTITY_MISSING")
    identity = {key: env[key] for key in IDENTITY if key in env}
    keys = json.loads((root / "private/livekit.yaml").read_text())["keys"]
    require(
        keys.get(identity["LIVEKIT_API_KEY"]) == identity["LIVEKIT_API_SECRET"],
        "TRANSFER_LIVEKIT_KEYS",
    )
    entries = inventory(data)
    identity_body, keys_body = json.dumps(identity).encode(), json.dumps(keys).encode()
    manifest = dict(
        format=FORMAT,
        serverSHA256=digest(root / "nimbo-server"),
        entries=entries,
        identitySHA256=hashlib.sha256(identity_body).hexdigest(),
        keysSHA256=hashlib.sha256(keys_body).hexdigest(),
    )
    # Exclusive private creation; a failed snapshot is never presented as complete.
    partial = archive.with_name(archive.name + ".partial")
    with partial.open("xb") as raw:
        os.chmod(partial, 0o600)
        with tarfile.open(fileobj=raw, mode="w:gz") as tar:
            for name, body in (
                ("manifest.json", json.dumps(manifest).encode()),
                ("identity.json", identity_body),
                ("livekit-keys.json", keys_body),
            ):
                info = tarfile.TarInfo(name)
                info.size, info.mode = len(body), 0o600
                tar.addfile(info, io.BytesIO(body))
            for name, entry in entries.items():
                path = data if name == "data" else data / name[5:]
                info = tarfile.TarInfo(name)
                info.mode, info.uid, info.gid = entry["mode"], entry["uid"], entry["gid"]
                if entry["kind"] == "directory":
                    info.type = tarfile.DIRTYPE
                    tar.addfile(info)
                else:
                    info.size = entry["size"]
                    with path.open("rb") as source:
                        tar.addfile(info, source)
        raw.flush()
        os.fsync(raw.fileno())
    verify_archive(partial)
    # Hard link publishes without replacing a concurrently created destination.
    os.link(partial, archive)
    partial.unlink()
    sync_directory(archive.parent)
    return digest(archive)


def read_small(tar, name, limit=16 * 1024 * 1024):
    info = tar.getmember(name)
    require(info.isfile() and info.size <= limit, "TRANSFER_METADATA_SIZE")
    return json.load(tar.extractfile(info))


def verify_archive(archive, destination=None):
    """Validate before any live mutation; extract manually, never tar.extractall."""
    with tarfile.open(archive, "r:gz") as tar:
        members = tar.getmembers()
        names = [item.name for item in members]
        require(len(names) == len(set(names)), "TRANSFER_DUPLICATE_PATH")
        manifest = read_small(tar, "manifest.json")
        require(manifest["format"] == FORMAT, "TRANSFER_FORMAT")
        entries = manifest["entries"]
        require(
            set(names) == set(entries) | {"manifest.json", "identity.json", "livekit-keys.json"},
            "TRANSFER_MANIFEST_FILES",
        )
        require(entries.get("data", {}).get("kind") == "directory", "TRANSFER_DATA_PATH")
        for name, entry in entries.items():
            parts = PurePosixPath(name).parts
            require(
                name == PurePosixPath(name).as_posix()
                and parts[0] == "data"
                and all(p not in (".", "..") and ":" not in p and "\\" not in p for p in parts),
                "TRANSFER_UNSAFE_PATH",
            )
            info = tar.getmember(name)
            require(
                (info.isdir() and entry["kind"] == "directory")
                or (info.isfile() and entry["kind"] == "file"),
                "TRANSFER_SPECIAL_FILE",
            )
            require(
                entry["mode"] == info.mode
                and not info.mode & 0o7000
                and entry["uid"] == info.uid
                and entry["gid"] == info.gid,
                "TRANSFER_METADATA_MISMATCH",
            )
            if info.isfile():
                require(info.size == entry["size"], "TRANSFER_SIZE_MISMATCH")
                with tar.extractfile(info) as stream:
                    require(stream_digest(stream) == entry["sha256"], "TRANSFER_CHECKSUM")
        identity, keys = read_small(tar, "identity.json"), read_small(tar, "livekit-keys.json")
        for name, field in (
            ("identity.json", "identitySHA256"),
            ("livekit-keys.json", "keysSHA256"),
        ):
            with tar.extractfile(name) as source:
                require(stream_digest(source) == manifest[field], "TRANSFER_CHECKSUM")
        require(
            set(identity) <= set(IDENTITY) and all(identity.get(k) for k in REQUIRED),
            "TRANSFER_IDENTITY_MISSING",
        )
        require(
            all(isinstance(v, str) and "\n" not in v and "\r" not in v for v in identity.values()),
            "TRANSFER_ENV_FORMAT",
        )
        require(
            keys.get(identity["LIVEKIT_API_KEY"]) == identity["LIVEKIT_API_SECRET"],
            "TRANSFER_LIVEKIT_KEYS",
        )
        if destination is not None:
            require(not destination.exists(), "TRANSFER_STAGE_EXISTS")
            destination.mkdir(mode=0o700)
            for name, entry in sorted(
                entries.items(), key=lambda item: (len(PurePosixPath(item[0]).parts), item[0])
            ):
                target = destination / name
                if entry["kind"] == "directory":
                    target.mkdir(mode=0o700)
                else:
                    with tar.extractfile(name) as source, target.open("xb") as out:
                        shutil.copyfileobj(source, out)
                        out.flush()
                        os.fsync(out.fileno())
            # Directories last: restrictive ACLs cannot obstruct extraction.
            for name, entry in sorted(entries.items(), reverse=True):
                target = destination / name
                if hasattr(os, "chown"):
                    os.chown(target, entry["uid"], entry["gid"])
                os.chmod(target, entry["mode"])
                for key, value in entry.get("xattrs", {}).items():
                    require(hasattr(os, "setxattr"), "TRANSFER_XATTR_UNSUPPORTED")
                    os.setxattr(
                        target, key, base64.b64decode(value, validate=True), follow_symlinks=False
                    )
                if target.is_dir():
                    sync_directory(target)
                elif sys.platform == "linux":
                    with target.open("rb") as synced:
                        os.fsync(synced.fileno())
            sync_directory(destination)
    return manifest, identity, keys


def run(*args):
    # Do not expose subprocess output: config and command failures may contain credentials.
    result = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    require(result.returncode == 0, "TRANSFER_COMMAND_FAILED")
    return result.stdout


def compose(root, *args):
    return run(
        "docker",
        "compose",
        "--project-directory",
        str(root),
        "-f",
        str(root / "compose.json"),
        *args,
    )


def running(root):
    return compose(root, "ps", "--status", "running", "--services").split()


def validate_root(root, prepare=False):
    require(
        root.is_absolute() and root.is_dir() and not root.is_symlink(), "TRANSFER_INSTALLATION_PATH"
    )
    for path in (
        root,
        root / "private",
        root / "installation.json",
        root / "compose.json",
        root / "nimbo-server",
        root / "host.py",
        root / "private/nimbo.env",
        root / "private/livekit.yaml",
    ):
        info = path.lstat()
        require(
            not path.is_symlink() and info.st_uid == 0 and not info.st_mode & 0o022,
            "TRANSFER_UNSAFE_INSTALLATION",
        )
    settings = json.loads((root / "installation.json").read_text())
    require(
        (settings.get("boundedStorage") or settings.get("storageMode") == "host")
        and re.fullmatch(r"[a-z][a-z0-9-]{2,39}", settings["project"]),
        "TRANSFER_UNSUPPORTED_LAYOUT",
    )
    env = env_values((root / "private/nimbo.env").read_text())
    require(
        env.get("NIMBO_DATA_FILE") == "/var/lib/nimbo/workspace.json", "TRANSFER_UNSUPPORTED_LAYOUT"
    )
    if prepare and not (root / "storage").exists() and not (root / "storage.ext4").exists():
        spec = importlib.util.spec_from_file_location("nimbo_migration_host", root / "host.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        if settings.get("boundedStorage"):
            # The installation-local host module matches that older installer.
            module.prepare_storage(root, settings["storageGiB"])
        else:
            module.prepare_storage(root)
    require(
        (os.path.ismount(root / "storage") if settings.get("boundedStorage") else
         (root / "storage").is_dir() and not (root / "storage.ext4").exists())
        and not (root / "storage").is_symlink(),
        "TRANSFER_STORAGE_NOT_MOUNTED",
    )
    require((root / "data").resolve() == (root / "storage/data").resolve(), "TRANSFER_DATA_PATH")
    require(not (root / "storage/data").is_symlink(), "TRANSFER_DATA_PATH")
    require(not (root / "private/update-transaction.json").exists(), "TRANSFER_UPDATE_PENDING")
    return settings


def pause_updates(settings):
    active = []
    try:
        for suffix in ("timer", "path"):
            unit = "nimbo-" + settings["project"] + "-updates." + suffix
            state = subprocess.run(["systemctl", "is-active", unit], capture_output=True, text=True)
            if state.returncode == 0:
                active.append(unit)
                run("systemctl", "stop", unit)
    except BaseException:
        resume_source(None, [], active, primary_failure=True)
        raise
    return active


def resume_source(root, services, units, primary_failure=False):
    failures = False
    if services:
        try:
            compose(root, "start", *services)
        except Exception:
            failures = True
            print(
                "TRANSFER_SOURCE_RESTART_FAILED: run nimbo start/check manually.", file=sys.stderr
            )
    for unit in units:
        try:
            run("systemctl", "start", unit)
        except Exception:
            failures = True
            print(
                "TRANSFER_UPDATE_TRIGGER_RESTART_FAILED: restore update scheduling manually.",
                file=sys.stderr,
            )
    if failures and not primary_failure:
        raise TransferError("TRANSFER_RESUME_INCOMPLETE")


@contextlib.contextmanager
def installation_lock(root):
    import fcntl

    with (root / ".control.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


def export(root, archive, resume):
    with installation_lock(root):
        settings = validate_root(root)
        require(not archive.is_relative_to(root), "TRANSFER_ARCHIVE_INSIDE_INSTALLATION")
        active = running(root)
        units = pause_updates(settings)
        try:
            compose(root, "stop")
            require(not running(root), "TRANSFER_SOURCE_RUNNING")
            sha = create_archive(root, archive)
        finally:
            if resume:
                resume_source(root, active, units, primary_failure=sys.exc_info()[0] is not None)
        print("TRANSFER_EXPORTED sha256=" + sha)
        print(
            "Source resumed."
            if resume
            else "Source stopped. Keep it stopped until cutover or rollback."
        )


def restore(root, archive):
    with installation_lock(root):
        manifest, identity, keys = verify_archive(archive)
        require(
            manifest["serverSHA256"] == digest(root / "nimbo-server"), "TRANSFER_VERSION_MISMATCH"
        )
        require(not running(root), "TRANSFER_DESTINATION_RUNNING")
        settings = validate_root(root, prepare=True)
        require(not any((root / "storage/data").iterdir()), "TRANSFER_DESTINATION_NOT_EMPTY")
        journal = root / ".migration.json"
        if journal.exists():
            require(
                json.loads(journal.read_text())["state"] == "rolled-back",
                "TRANSFER_RESTORE_PENDING",
            )
        pause_updates(settings)
        folder = "migration-" + uuid.uuid4().hex
        stage = root / "storage" / folder
        verify_archive(archive, stage)
        require(inventory(stage / "data") == manifest["entries"], "TRANSFER_RESTORE_VERIFY")
        for name in ("nimbo.env", "livekit.yaml"):
            atomic(stage / name, (root / "private" / name).read_bytes())
        state = dict(format=FORMAT, state="prepared", folder=folder, archiveSHA256=digest(archive))
        write_json(journal, state)
        try:
            durable_rename(root / "storage/data", stage / "pristine-data")
            durable_rename(stage / "data", root / "storage/data")
            env = env_values((stage / "nimbo.env").read_text())
            for key in IDENTITY:
                env.pop(key, None)
            env.update(identity)
            atomic(
                root / "private/nimbo.env",
                ("\n".join(f"{k}={v}" for k, v in env.items()) + "\n").encode(),
            )
            livekit = json.loads((stage / "livekit.yaml").read_text())
            livekit["keys"] = keys
            write_json(root / "private/livekit.yaml", livekit)
            compose(root, "config", "--quiet")
            state["state"] = "restored"
            write_json(journal, state)
        except BaseException:
            rollback_locked(root)
            raise
        print("TRANSFER_RESTORED: destination remains stopped; inspect and build before starting.")


def rollback_locked(root):
    require(not running(root), "TRANSFER_DESTINATION_RUNNING")
    journal = root / ".migration.json"
    state = json.loads(journal.read_text())
    require(re.fullmatch(r"migration-[0-9a-f]{32}", state["folder"]), "TRANSFER_JOURNAL_INVALID")
    require(state["state"] in ("prepared", "restored", "rolled-back"), "TRANSFER_JOURNAL_INVALID")
    stage = root / "storage" / state["folder"]
    require(stage.is_dir() and not stage.is_symlink(), "TRANSFER_JOURNAL_INVALID")
    if state["state"] == "rolled-back":
        return
    if (stage / "pristine-data").exists():
        if (root / "storage/data").exists():
            durable_rename(root / "storage/data", stage / "retained-import")
        durable_rename(stage / "pristine-data", root / "storage/data")
    for name in ("nimbo.env", "livekit.yaml"):
        atomic(root / "private" / name, (stage / name).read_bytes())
    state["state"] = "rolled-back"
    write_json(journal, state)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("export", "verify", "restore", "rollback"))
    parser.add_argument("--directory", type=Path)
    parser.add_argument("--archive", type=Path)
    parser.add_argument("--resume-source", action="store_true")
    args = parser.parse_args()
    os.umask(0o077)
    require(not args.resume_source or args.action == "export", "TRANSFER_ARGUMENT")
    if args.action != "rollback":
        require(args.archive is not None, "TRANSFER_ARGUMENT")
        args.archive = args.archive.parent.resolve() / args.archive.name
    if args.action == "verify":
        manifest, _, _ = verify_archive(args.archive)
        print(
            "TRANSFER_VERIFIED serverSHA256="
            + manifest["serverSHA256"]
            + " archiveSHA256="
            + digest(args.archive)
        )
        return
    require(sys.platform == "linux" and os.geteuid() == 0, "TRANSFER_LINUX_ROOT_REQUIRED")
    require(args.directory is not None, "TRANSFER_ARGUMENT")
    root = args.directory.absolute()
    if args.action == "export":
        export(root, args.archive, args.resume_source)
    elif args.action == "restore":
        restore(root, args.archive)
    else:
        with installation_lock(root):
            validate_root(root)
            rollback_locked(root)
        print("TRANSFER_ROLLED_BACK: imported data retained; destination remains stopped.")


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        # Never print raw JSON, environment values, paths or subprocess stderr.
        code = (
            str(error)
            if isinstance(error, TransferError)
            else "TRANSFER_FAILED_" + type(error).__name__
        )
        sys.exit(
            code
            + ": operation incomplete; preserve files and inspect the documented recovery steps."
        )
