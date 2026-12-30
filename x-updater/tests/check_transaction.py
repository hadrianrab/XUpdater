#!/usr/bin/env python3
"""Exercise the real installer on disposable cards, including both boot handoffs."""
from pathlib import Path
from tempfile import TemporaryDirectory
import hashlib
import os
import struct
import subprocess
import zipfile

from run_host_checks import (compile_host_tools, create_sd, simulate_helper,
                             EXPECTED_VERSION, OLD_VERSION)


def check(tool: Path, work: Path) -> None:
    helper = b"simulated helper"
    (work / "romfs:").mkdir()
    (work / "romfs:/app_rcm.bin").write_bytes(helper)

    def call(root, mode, expected=0, stop=None):
        env = os.environ.copy()
        env.pop("XU_TEST_INTERRUPT_AFTER", None)
        if stop:
            env["XU_TEST_INTERRUPT_AFTER"] = stop
        p = subprocess.run([str(tool), mode, str(root)], cwd=work, env=env,
                           capture_output=True, text=True)
        assert p.returncode == expected, (root, mode, p.returncode, p.stdout, p.stderr)
        return p.stdout + p.stderr

    def files(root):
        return {p.relative_to(root): p.read_bytes() for p in root.rglob("*") if p.is_file()}

    def fixture(name, unchanged=False):
        root = work / name
        create_sd(root)
        (root / "payload.bin").write_bytes(b"old-payload")
        (root / "atmosphere/stratosphere.romfs").write_bytes(b"old-romfs")
        package = root / "switch/x-updater/IndicaX.zip"
        with zipfile.ZipFile(package, "a") as z:
            z.writestr("payload.bin", b"new-bootloader")
            z.writestr("atmosphere/stratosphere.romfs", b"new-romfs")
        package.with_suffix(".sha256").write_text(hashlib.sha256(package.read_bytes()).hexdigest() + "\n")
        if unchanged:
            (root / "atmosphere/package3").write_bytes(b"new-package3")
            (root / "atmosphere/stratosphere.romfs").write_bytes(b"new-romfs")
        return root

    for unchanged in (False, True):
        root = fixture(f"cancel-{unchanged}", unchanged)
        before = files(root)
        call(root, "install")
        assert (root / "indicax.txt").read_text().strip() == OLD_VERSION
        call(root, "cancel")
        assert files(root) == before

    root = fixture("identical", unchanged=True)
    call(root, "install")
    assert not list(root.rglob("*.aio"))
    call(root, "finish")
    assert (root / "indicax.txt").read_text().strip() == EXPECTED_VERSION
    call(root, "finish")

    for phase in ("staged", "first moved", "between renames", "booted", "payload staged",
                  "payload switched", "payload backup", "helper temporary"):
        root = fixture(phase)
        before = files(root)
        call(root, "install")
        if phase in ("first moved", "between renames"):
            romfs = root / "atmosphere/stratosphere.romfs"
            romfs.rename(str(romfs) + ".xup.bak")
            if phase == "first moved":
                Path(str(romfs) + ".aio").rename(romfs)
        elif phase == "booted":
            simulate_helper(root)
        elif phase.startswith("payload") or phase == "helper temporary":
            payload = root / "payload.bin"
            (root / "payload.bin.aio").write_bytes(b"new-bootloader")
            (root / "payload.bin.xup.tmp").write_bytes(helper)
            if phase != "helper temporary":
                payload.rename(root / "payload.bin.xup.old")
            if phase in ("payload switched", "payload backup"):
                (root / "payload.bin.xup.tmp").rename(payload)
            if phase == "payload backup":
                payload.rename(root / "payload.bin.xup.bak")
        if phase != "booted":
            call(root, "finish", 1)
            assert (root / "indicax.txt").read_text().strip() == OLD_VERSION
        call(root, "recover")
        assert files(root) == before, phase

    for marker in ("switch/x-updater/indicax.inventory", "indicax.txt"):
        root = fixture("resume-" + Path(marker).name)
        call(root, "install")
        simulate_helper(root)
        call(root, "finish", 7, stop=marker)
        assert (root / "switch/x-updater/transaction/awaiting").is_file()
        call(root, "finish")
        assert (root / "indicax.txt").read_text().strip() == EXPECTED_VERSION
        complete = files(root)
        call(root, "finish")
        assert files(root) == complete

    for artifact in ("atmosphere/package3.aio", "atmosphere/package3.xup.bak", "payload.bin.aio",
                     "payload.bin.xup.tmp", "payload.bin.xup.bak", "payload.bin.xup.old"):
        root = fixture("foreign-" + Path(artifact).name)
        (root / artifact).write_bytes(b"preexisting")
        before = files(root)
        for op in ("install", "finish", "recover", "cancel"):
            call(root, op, 1)
        assert files(root) == before

    root = fixture("unreadable journal")
    call(root, "install")
    journal = root / "switch/x-updater/transaction/awaiting"
    journal.write_bytes(journal.read_bytes()[:-6])
    damaged = files(root)
    for op in ("finish", "recover", "cancel"):
        call(root, op, 1)
    assert files(root) == damaged

    root = fixture("mismatch")
    rescued = Path("switch/x-updater/recovery/0/atmosphere/package3")
    (root / rescued).parent.mkdir(parents=True)
    (root / rescued).write_bytes(b"existing rescue")
    original = files(root)
    call(root, "install")
    simulate_helper(root)
    (root / "atmosphere/package3").write_bytes(b"wrong active version")
    before = files(root)
    call(root, "finish", 1)
    assert files(root) == before

    call(root, "recover")
    original[Path("switch/x-updater/recovery/1/atmosphere/package3")] = b"wrong active version"
    assert files(root) == original

    root = fixture("partials")
    folder = root / "switch/x-updater/downloads/indicax/v1"
    folder.mkdir(parents=True)
    own = folder / "archive.zip.part"
    personal = folder / "personal.zip.part"
    recent = folder / "recent.zip.part"
    for path in (own, personal, recent):
        path.write_bytes(b"data")
        if path != recent:
            os.utime(path, (1600000000, 1600000000))
    def note(path):
        subprocess.run([str(tool), "partials", str(root)], cwd=work,
                       env=dict(os.environ, XU_TEST_PARTIAL=str(path)), check=True)
    note(recent)
    note(own)
    assert not own.exists() and not Path(str(own) + ".xu").exists()
    assert personal.read_bytes() == recent.read_bytes() == b"data"
    os.utime(recent, (1600000000, 1600000000))
    call(root, "partials")
    assert recent.read_bytes() == b"data"

    root = fixture("legacy")
    tx = root / "switch/x-updater/transaction"
    tx.mkdir()
    (tx / "pending").write_bytes(struct.pack("<I256sIB3x", 1, b"atmosphere/package3", 0, 1))
    (root / "atmosphere/package3.aio").write_bytes(b"new-package3")
    call(root, "finish", 1)
    call(root, "recover")
    assert (root / "atmosphere/package3").read_bytes() == b"old-package3"
    assert not (root / "atmosphere/package3.aio").exists()
    print("OK: rollback, partial boot, Mariko handoff, marker recovery, legacy and foreign files")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="xu-transaction-") as temp:
        work = Path(temp)
        _, tool = compile_host_tools(work)
        check(tool, work)
