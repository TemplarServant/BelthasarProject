#!/usr/bin/env python3
"""Fetch the pinned Khronos Vulkan headers (Apache-2.0 / MIT) on any platform.

Belthasar's Vulkan backend (src/platform/present_vk.c) needs only `include/`: no SDK, nothing linked -- the functions are
loaded at run time from the driver through SDL. Without the headers Belthasar builds without that backend. They go
to third_party/vulkan (git-ignored), as tools/get_vulkan_headers.ps1 puts them on Windows.

The tag's archive is fetched first; where it cannot be (a cloud session's proxy refuses github.com's archive links),
a shallow `git clone` of the same tag gives the same files.
"""
import io
from pathlib import Path
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request
import zipfile

VERSION = "1.3.296"  # Keep aligned with get_vulkan_headers.ps1.
ROOT = Path(__file__).resolve().parent.parent
REPO = "https://github.com/KhronosGroup/Vulkan-Headers"


def keep(relative):
    return relative.parts[0] == "include" or relative.name == "LICENSE.md"


def from_zip():
    """(relative path, bytes) of every file in the tag's archive."""
    url = f"{REPO}/archive/refs/tags/v{VERSION}.zip"
    print(f"Fetching the Vulkan headers {VERSION}: {url}", flush=True)
    with urllib.request.urlopen(url, timeout=60) as response:
        archive = zipfile.ZipFile(io.BytesIO(response.read()))
    prefix = f"Vulkan-Headers-{VERSION}/"
    return [(Path(n[len(prefix):]), archive.read(n)) for n in archive.namelist()
            if n.startswith(prefix) and not n.endswith("/")]


def from_git():
    """(relative path, bytes) of every file in a shallow clone of the tag."""
    print(f"Fetching the Vulkan headers {VERSION} with git: {REPO}.git", flush=True)
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run(["git", "clone", "-q", "--depth", "1", "-c", "advice.detachedHead=false",
                        "--branch", f"v{VERSION}", f"{REPO}.git", tmp], check=True)
        base = Path(tmp)
        return [(p.relative_to(base), p.read_bytes()) for p in base.rglob("*")
                if p.is_file() and ".git" not in p.relative_to(base).parts]


def main():
    dest = ROOT / "third_party" / "vulkan"
    if (dest / "include" / "vulkan" / "vulkan.h").exists():
        print(f"Vulkan headers already present at {dest}")
        return 0
    try:
        files = from_zip()
    except (urllib.error.URLError, OSError, zipfile.BadZipFile) as e:
        print(f"The archive could not be fetched ({e}); trying git", flush=True)
        files = from_git()
    kept = [(r, d) for r, d in files if keep(r)]
    if not any(r.as_posix() == "include/vulkan/vulkan.h" for r, _ in kept):
        print("unexpected layout: include/vulkan/vulkan.h is not in what was fetched", file=sys.stderr)
        return 1
    for relative, data in kept:
        output = dest / relative
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_bytes(data)
    print(f"Vulkan headers {VERSION} installed in {dest}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
