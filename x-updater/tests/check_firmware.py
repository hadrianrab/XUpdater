#!/usr/bin/env python3
"""Test the real cache, extraction and post-Daybreak cleanup using synthetic files."""
from pathlib import Path
import hashlib
import os
import shlex
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
VERSION = "23.6.0"
A = "0" * 32 + ".nca"
B = "1" * 32 + ".cnmt.nca"


def check_firmware(work):
    tool = work / "check-firmware"
    subprocess.run([
        *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-O1", "-Wall", "-Wextra",
        "-D__SWITCH__", "-Itests/firmware", "-Isource", "-Ivendor/miniz", "-Ivendor/sha256",
        "-Ivendor/cjson", "tests/firmware/probe.c", "source/update.c", "vendor/sha256/sha256.c",
        "vendor/cjson/cJSON.c", "vendor/miniz/miniz.c", "vendor/miniz/miniz_tdef.c",
        "vendor/miniz/miniz_tinfl.c", "vendor/miniz/miniz_zip.c", "-lm", "-o", str(tool)
    ], cwd=ROOT, check=True)
    sd = work / "test-fw-card"
    data = sd / "switch/x-updater"
    fw = sd / "firmware"
    cache = data / "firmware-cache"
    pending = data / "firmware-pending"
    archive = work / "fw.zip"

    def make_zip(files):
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
            for key, value in files.items():
                z.writestr(key, value)
        return hashlib.sha256(archive.read_bytes()).hexdigest()

    sha = make_zip({"fw/" + A: b"payload" * 20000, "fw/" + B: b"metadata"})

    def run(mode, expected=0, version=VERSION, digest=sha, hos="17050000", **env):
        process = subprocess.run(
            [str(tool), str(sd), mode, version, digest, str(archive)],
            check=False, cwd=work, text=True, capture_output=True,
            env=dict(os.environ, TEST_HOS=hos, **env))
        if process.returncode != expected or process.stderr:
            raise AssertionError((mode, process.returncode, process.stderr, process.stdout))
        return process.stdout.strip()

    def put(path, value):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(value)
        return path

    foreign = put(fw / VERSION / A, b"x")
    old = put(fw / "23.5.0/notes.txt", b"personal")
    partial = put(data / "downloads/firmware/23.5.0/work.zip.part", b"partial")
    # Unknown folders are never reused, moved, or deleted.
    assert run("cached", 1) == ""
    run("prepare", 1, TEST_NO_SPACE="1")
    assert foreign.read_bytes() == b"x"
    assert run("prepare") == "/firmware/23.6.0-xu1"
    first = fw / "23.6.0-xu1"
    timestamps = [(p, p.stat().st_mtime_ns) for p in list(first.iterdir()) + list(cache.iterdir())]
    assert run("prepare") == run("cached") == "/firmware/23.6.0-xu1"
    assert all(p.stat().st_mtime_ns == stamp for p, stamp in timestamps)
    assert run("cached", 1, digest="b" * 64) == ""
    assert run("cached", 1, version="23.6.0\n")
    (first / B).write_bytes(b"modified")
    assert run("cached", 1) == ""
    (first / B).unlink()
    assert run("cached", 1) == ""
    assert run("prepare") == "/firmware/23.6.0-xu2"
    second = fw / "23.6.0-xu2"
    receipt = cache / "23.6.0-xu2.idx"
    original = receipt.read_bytes()
    receipt.write_bytes(original[:-1])
    run("cached", 1)
    receipt.write_bytes(original)
    assert run("mark") == "/firmware/23.6.0-xu2"
    run("clean")  # Same HOS, user exited Daybreak.
    assert pending.exists() and receipt.exists() and (second / B).exists()
    run("cancel")
    run("clean", hos="17060000")
    assert (second / B).exists()
    pending.write_text("23.5.0 23.6.0\n")
    run("clean", hos="17060000")
    assert (second / B).exists()
    run("mark")
    run("clean", hos="17070000")  # A different update completed.
    assert (second / B).exists()
    note = put(second / "custom/note.txt", b"custom")
    extra = put(second / ("a" * 32 + ".nca"), b"unknown")
    (second / B).write_bytes(b"modified")
    run("clean", hos="17060000")
    assert not pending.exists() and not receipt.exists() and not (second / A).exists()
    assert (second / B).read_bytes() == b"modified" and extra.read_bytes() == b"unknown"
    assert note.read_bytes() == b"custom" and foreign.read_bytes() == b"x"
    assert partial.read_bytes() == b"partial" and old.read_bytes() == b"personal"
    assert (first / A).exists()
    run("clean", hos="17060000")
    assert extra.exists() and note.exists()
    assert run("prepare", version="23.7.0") == "/firmware/23.7.0"
    run("mark", version="23.7.0")
    run("clean", hos="17070000")
    assert not (fw / "23.7.0").exists()
    duplicate = make_zip({"a/" + A: b"first", "b/" + A: b"other"})
    run("prepare", 1, version="23.8.0", digest=duplicate)
    assert not (fw / "23.8.0").exists() and not (cache / "23.8.0.idx").exists()
    print("Firmware OK: cache integrity, repair, Daybreak cancellation, scoped cleanup and personal data")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="xupdater-firmware-") as directory:
        check_firmware(Path(directory))
