#!/usr/bin/env python3
"""Fetch the pinned SDK and apply the BOX-3 source profile."""
from pathlib import Path
import hashlib
import json
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SDK = ROOT / ".sdk"
UPSTREAM = json.loads((ROOT / "upstream.json").read_text())


def run(*args, cwd=None, capture=False):
    return subprocess.run(args, cwd=cwd, check=True, text=True,
                          stdout=subprocess.PIPE if capture else None)


def prepare():
    overlay = ROOT / "overlay"
    patch = ROOT / "patches/sdk-integration.patch"
    files = sorted(p for p in overlay.rglob("*")
                   if p.is_file() and "__pycache__" not in p.parts
                   and p.suffix not in {".pyc", ".pyo"})
    digest = hashlib.sha256((ROOT / "upstream.json").read_bytes() + patch.read_bytes())
    for path in files:
        digest.update(path.relative_to(overlay).as_posix().encode())
        digest.update(path.read_bytes())
    fingerprint = digest.hexdigest()
    marker = SDK / ".box3-profile.sha256"

    if not SDK.exists():
        SDK.mkdir(mode=0o700)
        run("git", "init", "--quiet", str(SDK))
        run("git", "remote", "add", "origin", UPSTREAM["repository"], cwd=SDK)
    if not (SDK / ".git").is_dir():
        raise SystemExit(".sdk exists but is not an SDK checkout; move it aside first.")

    head = subprocess.run(["git", "rev-parse", "HEAD"], cwd=SDK,
                          capture_output=True, text=True)
    if head.returncode:
        run("git", "fetch", "--depth", "1", "origin", UPSTREAM["commit"], cwd=SDK)
        run("git", "checkout", "--quiet", "--detach", UPSTREAM["commit"], cwd=SDK)
    elif head.stdout.strip() != UPSTREAM["commit"]:
        raise SystemExit(".sdk is at another revision; preserve local changes and move it aside first.")

    if marker.exists():
        if marker.read_text().strip() == fingerprint:
            return SDK
        raise SystemExit("The BOX-3 profile changed. Preserve changes in .sdk and move it aside before preparing again.")

    check = subprocess.run(["git", "apply", "--check", str(patch)], cwd=SDK,
                           capture_output=True, text=True)
    if check.returncode == 0:
        run("git", "apply", str(patch), cwd=SDK)
    else:
        reverse = subprocess.run(["git", "apply", "--reverse", "--check", str(patch)],
                                 cwd=SDK, capture_output=True, text=True)
        if reverse.returncode:
            raise SystemExit("The SDK cannot accept the integration patch:\n" + check.stderr)
    for path in files:
        target = SDK / path.relative_to(overlay)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, target)
    marker.write_text(fingerprint + "\n")
    return SDK


if __name__ == "__main__":
    print("Prepared SDK:", prepare())
