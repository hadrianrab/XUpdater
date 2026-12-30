#!/usr/bin/env python3
"""Run with the directory containing the original IndicaX release ZIPs.

python3 -B tests/check_reinstall.py ../../IndicaX/releases
No physical SD card, network access or user profile is required.
"""

import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

from run_host_checks import compile_host_tools, finish_install, run


TF = "switch/tinfoil/tinfoil.nro"
XU = "switch/x-updater/x-updater.nro"
DBI = ("switch/DBI/DBI.nro", "switch/DBI/translation.bin")
MENU = ("hbmenu.nro", "switch/sphaira/sphaira.nro", "config/sphaira/plugins/video.plugin")
OLD = "720becfe536bac788a72ea3e1538107ff0e94f90a394ee337d48ad937df9bd6c"
NEW = "7e7d2b2c5fae9ec7e678c37a11819871d3509a3ab31d0b5bf869c0778c950f1a"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def archive(folder, version):
    path = folder / f"IndicaX-{version}.zip"
    assert sha(path.read_bytes()) == Path(str(path) + ".sha256").read_text().split()[0]
    return zipfile.ZipFile(path)


def modified(data):
    return data[:-1] + bytes([data[-1] ^ 1])


def test(folder, root, tool):
    def write(name, data):
        file = root / name
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(data)

    def feed(source):
        for ext in ("zip", "sha256"):
            shutil.copyfile(source.filename + ("" if ext == "zip" else ".sha256"),
                            root / "switch/x-updater" / ("IndicaX." + ext))

    def snapshot():
        return {p: sha(p.read_bytes()) for p in root.rglob("*") if p.is_file()}

    def execute(mode):
        return run([str(tool), mode, str(root)])

    def install(action):
        assert f"tinfoil={action}\n" in execute("inspect")
        execute("install")
        finish_install(tool, root)
        for name, data in personal.items():
            assert (root / name).read_bytes() == data, name

    with (archive(folder, "1.23.5.0-17") as first, archive(folder, "1.23.6.0-2") as old,
          archive(folder, "1.23.6.0-5") as previous, archive(folder, "1.23.6.0-6") as current):
        legacy = first.read(TF)
        assert sha(legacy) == OLD and sha(current.read(TF)) == NEW
        previous.extractall(root)
        personal = {
            XU: b"active updater",
            "switch/tinfoil/options.json": b'{"streamInstall":1}',
            "switch/tinfoil/locations.conf": b"local profile",
            "switch/tinfoil/db/titles.US.en.json": b"local database",
            "switch/tinfoil/icons.db": b"local icons",
            "switch/personal/custom.nro": b"user app",
            "config/sphaira/config.ini": b"private",
            "atmosphere/contents/0100EE0000000080/exefs.nsp": b"custom",
            "emuMMC/keep.txt": b"user",
        }
        for name, data in personal.items():
            write(name, data)
        apps = [p for p in current.namelist() if p.lower().endswith(".nro") and p != XU]
        stale = [p for p in apps if p in old.namelist() and current.read(p) != old.read(p)]
        assert len(stale) == 8
        for p in stale + [DBI[1], MENU[2]]:
            write(p, old.read(p))
        write(TF, legacy)
        feed(current)
        before = snapshot()
        assert "tinfoil=replace-installer" in execute("inspect")
        assert snapshot() == before
        result = subprocess.run([str(tool), "interrupt", str(root)],
                                env=dict(os.environ, XU_TEST_INTERRUPT_AFTER=TF))
        assert result.returncode == 7 and sha((root / TF).read_bytes()) == NEW
        execute("recover")
        assert snapshot() == before
        install("replace-installer")
        for p in apps + [DBI[1], MENU[2]]:
            assert (root / p).read_bytes() == current.read(p), p
        print("Upgrade and rollback OK.", len(apps), "NRO files verified.", flush=True)

        # Customize binaries without changing their lengths. The inventory must
        # omit the protected bundles, and no member can be partly upgraded.
        for p in DBI + MENU:
            personal[p] = old.read(p)
        for p in (DBI[1], MENU[2]):
            personal[p] = modified(personal[p])
        personal[TF] = modified(legacy)
        personal["switch/xfoil/xfoil.nro"] = modified(old.read("switch/xfoil/xfoil.nro"))
        for p, data in personal.items():
            write(p, data)
        feed(current)
        install("preserve")
        print("Customized app, installer and companion files preserved.", flush=True)

        # The next receipt no longer lists the skipped programs. Put known
        # builds back in place and repair the same release without a downgrade.
        for p in [*DBI, *MENU, "switch/xfoil/xfoil.nro", TF]:
            del personal[p]
            write(p, legacy if p == TF else old.read(p))
        feed(current)
        install("replace-installer")
        for p in apps + [DBI[1], MENU[2]]:
            assert (root / p).read_bytes() == current.read(p), p
        feed(current)
        install("current")
        assert sha((root / TF).read_bytes()) == NEW
        write(TF, old.read(TF))
        feed(current)
        install("replace-applet")
        assert sha((root / TF).read_bytes()) == NEW
        print("Repair, repeat installation and Applet migration OK.", flush=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="xu-reinstall-") as folder:
        tmp = Path(folder)
        _, tool = compile_host_tools(tmp)
        test(Path(sys.argv[1]).resolve(), tmp / "sd", tool)
