# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify build-all.sh output before uploading it. Run from the repository root."""
from hashlib import sha256
import os
from pathlib import Path
import re
from zipfile import ZipFile


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(stream):
    result = sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        result.update(block)
    return result.hexdigest()


def checksum(path):
    with path.open("rb") as stream:
        return digest(stream)


def verify():
    cmake = Path("app/CMakeLists.txt").read_text(encoding="utf-8")
    version = re.search(r"project\(KagamiCast VERSION ([0-9.]+) ", cmake)[1]
    if os.getenv("GITHUB_REF_TYPE") == "tag":
        tag = os.environ["GITHUB_REF_NAME"]
        require(tag == f"v{version}" or tag.startswith(f"v{version}-"),
                f"{tag} does not match app version {version}")

    release = Path("build/release")
    stem = f"KagamiCast-{version}"
    portable = f"{stem}-portable.zip"
    files = {portable, f"{stem}-setup.exe"}
    deps = Path("build-deps.sh").read_text(encoding="utf-8")
    for component, key in [("ffmpeg", "FFMPEG_VER"), ("gst-libav", "GSTLIBAV_VER")]:
        number = re.search(rf"^{key}=([0-9.]+)", deps, re.MULTILINE)[1]
        files.add(f"{component}-{number}.tar.xz")
    actual = {p.name for p in release.iterdir()}
    expected = files | {"SHA256SUMS.txt"}
    require(actual == expected, f"Missing or unexpected release files: {actual ^ expected}")
    sums = (release / "SHA256SUMS.txt").read_text(encoding="ascii").splitlines()
    require(len(sums) == len(files), "Incorrect SHA256SUMS.txt entry count")
    for name in files:
        path = release / name
        require(path.stat().st_size > 0, f"Empty {name}")
        sha = checksum(path)
        require(f"{sha}  {name}" in sums or f"{sha} *{name}" in sums, f"Checksum mismatch: {name}")

    dist = Path("dist")
    for name in ("KagamiCast.exe", "uxplay.exe", "dnssd.dll",
                 "obs-plugin/kagami-cast-obs/bin/64bit/kagami-cast-obs.dll"):
        require((dist / name).stat().st_size > 0, f"Empty {name}")
    for tag in ("en-US", "th-TH", "zh-CN"):
        catalog = Path("translations") / f"KagamiCast_{tag}.qm"
        source = Path("build/app") / catalog
        require(source.stat().st_size and checksum(source) == checksum(dist / catalog),
                f"Missing, empty or stale catalog: {catalog}")

    # Compare decompressed bytes, including catalogs, against the complete dist tree.
    pending = {f"{stem}/{p.relative_to(dist).as_posix()}": p
               for p in dist.rglob("*") if p.is_file()}
    with ZipFile(release / portable) as archive:
        for entry in archive.infolist():
            name = entry.filename.replace("\\", "/")
            if name.endswith("/"):
                continue
            require(name in pending, f"Unexpected or duplicate ZIP entry: {name}")
            path = pending.pop(name)
            with archive.open(entry) as stream:
                require(digest(stream) == checksum(path), f"ZIP content differs: {name}")
    require(not pending, f"Missing ZIP entries: {list(pending)}")
    print(f"{stem}: release checksums, catalogs and all portable files verified")


if __name__ == "__main__":
    verify()
