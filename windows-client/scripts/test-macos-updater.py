#!/usr/bin/env python3
"""Exercise the native updater only with isolated synthetic, locally signed apps.

Never passes the user's installed app or profile to the updater. No Installer,
server, network feed, Keychain item or remote publication is involved.
"""

import fcntl
import hashlib
import importlib.util
import json
import os
import plistlib
import shutil
import struct
import subprocess
import tempfile
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUTPUT = ROOT / ".tools/mac-updater-tests"
SOURCE = ROOT / "windows-client/src/mac_updater_main.mm"

FIXTURE = r"""
#import <AppKit/AppKit.h>
#include <unistd.h>
#include <sys/stat.h>
int main(int argc,char** argv){@autoreleasepool{
  if(argc==3 && !strcmp(argv[1],"--parent")){
    NSDictionary* conf=[NSJSONSerialization JSONObjectWithData:[NSData dataWithContentsOfFile:[NSString stringWithUTF8String:argv[2]]] options:0 error:nil];
    NSMutableArray* args=[conf[@"arguments"] mutableCopy];
    for(NSUInteger i=0;i<args.count;++i)if([args[i] isEqualToString:@"PARENT_PID"])args[i]=[NSString stringWithFormat:@"%d",getpid()];
    NSTask* helper=[NSTask new];helper.executableURL=[NSURL fileURLWithPath:conf[@"helper"]];helper.arguments=args;
    helper.standardOutput=[NSFileHandle fileHandleWithNullDevice];
    helper.standardError=[NSFileHandle fileHandleWithNullDevice];
    NSError* error=nil;if(![helper launchAndReturnError:&error])return 7;
    NSDate* end=[NSDate dateWithTimeIntervalSinceNow:90];
    while(end.timeIntervalSinceNow>0){
      if([[NSFileManager defaultManager] fileExistsAtPath:conf[@"failed"]]){[helper waitUntilExit];return 3;}
      if([[NSFileManager defaultManager] fileExistsAtPath:conf[@"ready"]]){
        [@"{\"channel\":\"latest\",\"mute\":true}" writeToFile:conf[@"view"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
        if([conf[@"blockSwap"] boolValue])chmod([conf[@"installParent"] UTF8String],0555);
        if([conf[@"hold"] boolValue]){[helper waitUntilExit];return 4;}
        return 0;
      }
      [NSThread sleepForTimeInterval:.02];
    }return 8;
  }
  NSString* data=nil;
  for(int i=1;i+1<argc;++i)if(!strcmp(argv[i],"--data-dir"))data=[NSString stringWithUTF8String:argv[i+1]];
  if(!data)return 9;
  if([[NSFileManager defaultManager] fileExistsAtPath:[[NSBundle mainBundle].bundlePath stringByAppendingPathComponent:@"Contents/Resources/fail-launch"]])return 10;
  [NSApplication sharedApplication];[NSApp finishLaunching];
  NSDictionary* report=@{@"pid":@(getpid()),@"view":[NSProcessInfo processInfo].environment[@"NIMBO_UPDATE_VIEW"]?:@"",
    @"version":[NSBundle mainBundle].infoDictionary[@"CFBundleShortVersionString"]?:@""};
  [[NSJSONSerialization dataWithJSONObject:report options:0 error:nil] writeToFile:[data stringByAppendingPathComponent:@"launch.json"] atomically:YES];
  NSDate* end=[NSDate dateWithTimeIntervalSinceNow:5];
  while(end.timeIntervalSinceNow>0)[[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.05]];
  return 0;
}}
"""


def run(*args, check=True, **kwargs):
    result = subprocess.run(
        [str(x) for x in args], capture_output=True, text=True, check=False, **kwargs
    )
    if check and result.returncode:
        raise RuntimeError(f"{args[0]} failed: {result.stderr}")
    return result


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def load_signer():
    spec = importlib.util.spec_from_file_location(
        "signer", ROOT / "windows-client/scripts/sign-macos-local.py"
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def bundle(path, version, executable, helper):
    (path / "Contents/MacOS").mkdir(parents=True)
    (path / "Contents/Helpers").mkdir()
    shutil.copy2(executable, path / "Contents/MacOS/Nimbo")
    shutil.copy2(helper, path / "Contents/Helpers/NimboUpdater")
    shutil.copy2(
        ROOT / ".tools/macos-signing/NimboKeychain", path / "Contents/Helpers/NimboKeychain"
    )
    (path / "Contents/Info.plist").write_bytes(
        plistlib.dumps(
            {
                "CFBundleIdentifier": "com.nimbo.desktop",
                "CFBundleExecutable": "Nimbo",
                "CFBundleName": "Nimbo Update Test",
                "CFBundlePackageType": "APPL",
                "CFBundleVersion": version,
                "CFBundleShortVersionString": version,
                "LSUIElement": True,
                "LSMinimumSystemVersion": "14.0",
            }
        )
    )
    # The real bundle uses this legitimate upward, in-bundle symlink.
    (path / "Contents/Resources").mkdir()
    (path / "Contents/Resources/assets").mkdir()
    (path / "Contents/Resources/assets/fixture.txt").write_text("synthetic content\n")
    (path / "Contents/MacOS/assets").symlink_to("../Resources/assets")


def main():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="run-", dir=OUTPUT))
    helper = work / "NimboUpdater"
    run(
        "xcrun",
        "clang++",
        "-std=c++17",
        "-fobjc-arc",
        "-mmacosx-version-min=14.0",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-Wno-deprecated-declarations",
        SOURCE,
        "-framework",
        "AppKit",
        "-framework",
        "Foundation",
        "-framework",
        "Security",
        "-lz",
        "-o",
        helper,
    )
    fixture_source = work / "fixture.mm"
    fixture_source.write_text(FIXTURE)
    fixture = work / "fixture"
    run(
        "xcrun",
        "clang++",
        "-std=c++17",
        "-fobjc-arc",
        fixture_source,
        "-framework",
        "AppKit",
        "-o",
        fixture,
    )
    signer = load_signer()
    identity = ROOT / ".tools/macos-signing"
    openssl = ROOT / ".tools/openssl/bin/openssl"
    signer.sign([helper], "com.nimbo.desktop.updater", identity, openssl)
    old = work / "old/Nimbo.app"
    new = work / "new/Nimbo.app"
    bundle(old, "0.3.61", fixture, helper)
    bundle(new, "0.3.62", fixture, helper)
    signer.sign([old, new], "com.nimbo.desktop", identity, openssl)
    good = work / "good.zip"
    run("/usr/bin/ditto", "-c", "-k", "--sequesterRsrc", "--keepParent", new, good)
    bad_signature = work / "bad-signature.zip"
    tampered = work / "tampered/Nimbo.app"
    run("/usr/bin/ditto", new, tampered)
    (tampered / "Contents/Resources/assets/fixture.txt").write_text("changed after signing\n")
    run("/usr/bin/ditto", "-c", "-k", "--sequesterRsrc", "--keepParent", tampered, bad_signature)
    traversal = work / "traversal.zip"
    with zipfile.ZipFile(traversal, "w") as archive:
        archive.writestr("Nimbo.app/../../outside", b"must not write")
    escaping = work / "escaping.zip"
    with zipfile.ZipFile(escaping, "w") as archive:
        entry = zipfile.ZipInfo("Nimbo.app/Contents/escape")
        entry.create_system = 3
        entry.external_attr = 0o120777 << 16
        archive.writestr(entry, "../../../outside")
        archive.writestr("Nimbo.app/Contents/Info.plist", b"x")
    launch_failure = work / "launch-failure.zip"
    bad_launch_app = work / "bad-launch/Nimbo.app"
    run("/usr/bin/ditto", new, bad_launch_app)
    (bad_launch_app / "Contents/Resources/fail-launch").write_text("exit before AppKit readiness")
    signer.sign([bad_launch_app], "com.nimbo.desktop", identity, openssl)
    run(
        "/usr/bin/ditto",
        "-c",
        "-k",
        "--sequesterRsrc",
        "--keepParent",
        bad_launch_app,
        launch_failure,
    )
    malformed = work / "malformed.zip"
    malformed.write_bytes(b"not a zip")
    results = []
    cases = [
        ("success", good, None),
        ("digest", good, "archive_digest_mismatch"),
        ("size", good, "archive_size_mismatch"),
        ("signature", bad_signature, "candidate_signature_mismatch"),
        ("traversal", traversal, "unsafe_zip_path"),
        ("symlink", escaping, "escaping_zip_symlink"),
        ("malformed", malformed, "invalid_archive_size"),
        ("missing-parent", good, "parent_unavailable"),
        ("parent-timeout", good, "parent_exit_timeout"),
        ("concurrent-lock", good, "update_locked_or_not_writable"),
        ("swap-failure", good, "atomic_swap_failed_old_relaunch_requested"),
        ("launch-failure", launch_failure, "launch_failed_rolled_back"),
    ]
    for name, archive, failure in cases:
        folder = work / "cases" / name
        installed = folder / "install/Nimbo.app"
        run("/usr/bin/ditto", old, installed)
        transfer = folder / "transfer"
        transfer.mkdir(mode=0o700)
        profile = folder / "synthetic-profile"
        profile.mkdir()
        downloaded = transfer / "client.zip"
        shutil.copy2(archive, downloaded)
        ready, failed, view = (
            transfer / value for value in ("ready", "failed", "restart-view.json")
        )
        copied_helper = transfer / "NimboUpdater"
        shutil.copy2(helper, copied_helper)
        lock_file = installed.parent / ".nimbo-update.lock"
        lock_file.touch(mode=0o600)
        held_lock = lock_file.open("r+")
        if name == "concurrent-lock":
            fcntl.flock(held_lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        args = [
            "--bundle",
            str(installed),
            "--archive",
            str(downloaded),
            "--sha256",
            "0" * 64 if name == "digest" else sha(downloaded),
            "--size",
            str(downloaded.stat().st_size + (1 if name == "size" else 0)),
            "--version",
            "0.3.62",
            "--parent",
            "PARENT_PID",
            "--ready",
            str(ready),
            "--failed",
            str(failed),
            "--profile-dir",
            str(profile),
            "--view-file",
            str(view),
        ]
        if name == "missing-parent":
            args[args.index("PARENT_PID")] = "2147483647"
            run(copied_helper, *args, check=False, timeout=20)
        else:
            config = folder / "parent.json"
            config.write_text(
                json.dumps(
                    {
                        "helper": str(copied_helper),
                        "arguments": args,
                        "ready": str(ready),
                        "failed": str(failed),
                        "view": str(view),
                        "hold": name == "parent-timeout",
                        "blockSwap": name == "swap-failure",
                        "installParent": str(installed.parent),
                    }
                )
            )
            parent = run(
                installed / "Contents/MacOS/Nimbo",
                "--parent",
                config,
                check=False,
                timeout=100,
                env={**os.environ, "NIMBO_UPDATE_VIEW": '{"channel":"stale"}'},
            )
            if name == "success" and parent.returncode:
                raise RuntimeError(
                    f"Success parent failed: {parent.returncode}; marker={failed.read_text() if failed.exists() else 'missing'}"
                )
        held_lock.close()
        if failure:
            deadline = time.monotonic() + 40
            while (
                name in {"launch-failure", "swap-failure"}
                and not failed.exists()
                and time.monotonic() < deadline
            ):
                time.sleep(0.1)
            installed.parent.chmod(0o755)
            actual = failed.read_text().strip() if failed.exists() else "missing failure marker"
            if actual != failure:
                raise RuntimeError(f"{name}: expected {failure}, got {actual}")
            version = plistlib.loads((installed / "Contents/Info.plist").read_bytes())[
                "CFBundleVersion"
            ]
            if version != "0.3.61":
                raise RuntimeError(f"{name}: old application changed")
            if ready.exists():
                raise RuntimeError(f"{name}: stale ready marker after failure")
            if name in {"launch-failure", "swap-failure"}:
                restored_launch = json.loads((profile / "launch.json").read_text())
                if (
                    restored_launch["version"] != "0.3.61"
                    or json.loads(restored_launch["view"])["channel"] != "latest"
                ):
                    raise RuntimeError(f"{name}: old application was not reopened with latest view")
                time.sleep(3)
                run(
                    "/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister",
                    "-u",
                    installed,
                    check=False,
                )
            if name != "missing-parent" and sorted(p.name for p in transfer.iterdir()) != [
                "failed"
            ]:
                raise RuntimeError(f"{name}: heavy transfer files survived failure")
        else:
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline and (
                not (profile / "launch.json").exists() or transfer.exists()
            ):
                time.sleep(0.1)
            if transfer.exists() or not (profile / "launch.json").exists():
                raise RuntimeError(
                    f"{name}: update/relaunch did not finish: {failed.read_text() if failed.exists() else 'no marker'}"
                )
            launch = json.loads((profile / "launch.json").read_text())
            if launch["version"] != "0.3.62" or json.loads(launch["view"])["channel"] != "latest":
                raise RuntimeError("Wrong candidate or stale restart route")
            if sha(installed / "Contents/Helpers/NimboKeychain") != sha(
                old / "Contents/Helpers/NimboKeychain"
            ):
                raise RuntimeError("Immutable Keychain helper changed")
            time.sleep(3)
            register = Path(
                "/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister"
            )
            run(register, "-u", installed, check=False)
        results.append({"case": name, "passed": True})
        print(f"PASS {name}", flush=True)
    probe_source = work / "zip-and-swap-probe.mm"
    probe_source.write_text(
        '#define main updaterProductionMain\n#include "'
        + str(SOURCE)
        + '"\n#undef main\n'
        + r"""int main(int argc,char** argv){@autoreleasepool{
        if(argc!=3)return 2;
        if(!strcmp(argv[1],"zip")){try{validateZip(argv[2]);return 0;}catch(const std::exception& e){puts(e.what());return 1;}}
        std::string base=argv[2];auto file=[](const std::string& p){return str([NSString stringWithContentsOfFile:ns(p+"/marker") encoding:NSUTF8StringEncoding error:nil]);};
        for(int mode=0;mode<4;++mode){
            const auto dir=base+"/"+std::to_string(mode),app=dir+"/Nimbo.app",candidate=dir+"/candidate.app";
            [[NSFileManager defaultManager] createDirectoryAtPath:ns(app) withIntermediateDirectories:YES attributes:nil error:nil];
            [[NSFileManager defaultManager] createDirectoryAtPath:ns(candidate) withIntermediateDirectories:YES attributes:nil error:nil];
            [@"old" writeToFile:ns(app+"/marker") atomically:YES encoding:NSUTF8StringEncoding error:nil];
            [@"new" writeToFile:ns(candidate+"/marker") atomically:YES encoding:NSUTF8StringEncoding error:nil];
            bool keep=false;int calls=0;bool threw=false;
            try{replaceAndLaunch(app,mode==3?dir+"/missing":candidate,keep,[&]{++calls;return mode==0?LaunchOutcome::Success:mode==1?LaunchOutcome::Failure:LaunchOutcome::Pending;});}
            catch(const std::exception&){threw=true;}
            if(mode==0 && (threw||keep||calls!=1||file(app)!="new"||file(candidate)!="old"))return 3;
            if(mode==1 && (!threw||keep||calls!=2||file(app)!="old"||file(candidate)!="new"))return 4;
            if(mode==2 && (!threw||!keep||calls!=1||file(app)!="new"||file(candidate)!="old"))return 5;
            if(mode==3 && (!threw||keep||calls!=1||file(app)!="old"))return 6;
        }return 0;
        }}"""
    )
    probe = work / "zip-and-swap-probe"
    run(
        "xcrun",
        "clang++",
        "-std=c++17",
        "-fobjc-arc",
        "-Wno-deprecated-declarations",
        probe_source,
        "-framework",
        "AppKit",
        "-framework",
        "Foundation",
        "-framework",
        "Security",
        "-lz",
        "-o",
        probe,
    )
    run(probe, "swap", work / "pure-swap")
    results.append({"case": "replacement-core-success-failure-pending-swap-error", "passed": True})
    full_release = ROOT.parent / "dist/releases/macOS-v0.3.61/Nimbo-0.3.61-macOS-arm64.zip"
    if full_release.exists():
        run(probe, "zip", full_release)
        results.append({"case": "full-release-qt-framework-appledouble-zip", "passed": True})
    inflated = work / "payload-size-lie.zip"
    with zipfile.ZipFile(inflated, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("Nimbo.app/Contents/Info.plist", b"x" * (1024 * 1024))
    raw = bytearray(inflated.read_bytes())
    central = raw.index(b"PK\x01\x02")
    struct.pack_into("<I", raw, 22, 1)
    struct.pack_into("<I", raw, central + 24, 1)
    inflated.write_bytes(raw)
    rejection = run(probe, "zip", inflated, check=False)
    if rejection.returncode != 1 or "zip_actual_expansion_limit" not in rejection.stdout:
        raise RuntimeError("Archive with forged expanded length was not rejected before extraction")
    results.append({"case": "forged-expanded-size-rejected", "passed": True})
    alias_escape = work / "alias-escape.zip"
    with zipfile.ZipFile(alias_escape, "w") as archive:
        archive.writestr("Nimbo.app/Contents/Info.plist", b"x")
        for name, target in (("Nimbo.app/deep/link", ".."), ("Nimbo.app/deep/LINK/x", "../../out")):
            entry = zipfile.ZipInfo(name)
            entry.create_system = 3
            entry.external_attr = 0o120777 << 16
            archive.writestr(entry, target)
        archive.writestr("Nimbo.app/x/escape.txt", b"must not extract")
    rejection = run(probe, "zip", alias_escape, check=False)
    if rejection.returncode != 1 or "zip_write_through_symlink" not in rejection.stdout:
        raise RuntimeError("Case-insensitive symlink ancestor was not rejected")
    results.append({"case": "case-insensitive-symlink-ancestor-rejected", "passed": True})
    result = {
        "syntheticOnly": True,
        "installedUserAppTouched": False,
        "tests": results,
        "sourceSHA256": sha(SOURCE),
    }
    (OUTPUT / "results.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps({"passed": len(results), "report": str(OUTPUT / "results.json")}))


if __name__ == "__main__":
    main()
