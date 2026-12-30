#!/usr/bin/env python3
"""Build and run host-side regression checks for X Updater's C logic."""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile
import zipfile
import zlib


PROJECT = Path(__file__).resolve().parents[1]
EXPECTED_VERSION = "1.2.3.4-5"
OLD_VERSION = "1.2.3.4-4"
PAYLOAD_FILES = 22


def run(command: list[str], *, cwd: Path = PROJECT, expected: int = 0) -> str:
    result = subprocess.run(command, cwd=cwd, text=True, capture_output=True)
    if result.returncode != expected:
        raise AssertionError(
            f"command returned {result.returncode}, expected {expected}: {command}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result.stdout + result.stderr


def compile_host_tools(output: Path) -> tuple[Path, Path]:
    compiler = shlex.split(os.environ.get("CC", "cc"))
    if not compiler:
        raise RuntimeError("CC must name a host C compiler")
    common = [
        *compiler,
        "-std=c11",
        "-O2",
        "-Wall",
        "-Wextra",
        "-ffunction-sections",
        "-fdata-sections",
        "-Ivendor/miniz",
        "-Ivendor/sha256",
        "-Ivendor/cjson",
    ]
    if sys.platform == "darwin":
        dead_sections = ["-Wl,-dead_strip"]
    elif sys.platform.startswith("linux"):
        dead_sections = ["-Wl,--gc-sections"]
    else:
        raise RuntimeError("Host checks currently support Linux and macOS")

    catalog_tool = output / "check_catalog_host"
    run(
        [
            *common,
            "source/check_catalog_host.c",
            "source/catalog.c",
            "vendor/cjson/cJSON.c",
            *dead_sections,
            "-lm",
            "-o",
            str(catalog_tool),
        ]
    )

    update_tool = output / "verify_host"
    run(
        [
            *common,
            "source/verify_host.c",
            "source/update.c",
            "vendor/cjson/cJSON.c",
            "vendor/sha256/sha256.c",
            "vendor/miniz/miniz.c",
            "vendor/miniz/miniz_tdef.c",
            "vendor/miniz/miniz_tinfl.c",
            "vendor/miniz/miniz_zip.c",
            "-lm",
            "-o",
            str(update_tool),
        ]
    )
    return catalog_tool, update_tool


def check_embedded_catalog() -> None:
    source = json.loads((PROJECT / "catalogo.json").read_text(encoding="utf-8"))
    include = (PROJECT / "source/catalog_data.inc").read_text(encoding="utf-8")
    size_match = re.search(r"BUILT_IN_CATALOG_SIZE (\d+)U", include)
    if not size_match:
        raise AssertionError("catalog_data.inc has no generated size declaration")
    compressed = bytes(int(value, 16) for value in re.findall(r"0x([0-9a-fA-F]{2})", include))
    embedded_bytes = zlib.decompress(compressed)
    if len(embedded_bytes) != int(size_match.group(1)):
        raise AssertionError("embedded catalog size does not match its declaration")
    if json.loads(embedded_bytes) != source:
        raise AssertionError("catalog_data.inc is out of sync with catalogo.json")


def check_catalog_parser(catalog_tool: Path) -> None:
    catalog = json.loads((PROJECT / "catalogo.json").read_text(encoding="utf-8"))
    for key, channel in (("modificacoes", 2), ("traducoes", 3)):
        expected_count = len(catalog[key])
        expected_direct = sum(bool(item.get("download")) for item in catalog[key])
        output = run(
            [str(catalog_tool), "curated", str(PROJECT / "catalogo.json"), str(channel)]
        )
        match = re.search(r"ok=(\d+) entries=(\d+) direct=(\d+)", output)
        if not match:
            raise AssertionError(f"catalog parser returned unexpected output: {output}")
        actual = tuple(map(int, match.groups()))
        expected = (1, expected_count, expected_direct)
        if actual != expected:
            raise AssertionError(f"{key}: parsed {actual}, expected {expected}")


def archive_entries() -> list[tuple[str, bytes]]:
    entries = [
        ("indicax.txt", f"{EXPECTED_VERSION}\n".encode()),
        ("atmosphere/package3", b"new-package3"),
        ("bootloader/update.bin", b"new-bootloader"),
    ]
    entries.extend(
        (f"switch/xu-tests/item-{index:02d}.bin", f"new-{index:02d}".encode())
        for index in range(PAYLOAD_FILES)
    )
    return entries


def create_sd(root: Path, *, invalid_path: bool = False) -> None:
    data = root / "switch/x-updater"
    data.mkdir(parents=True)
    entries = archive_entries()
    if invalid_path:
        entries.append(("atmosphere/../../outside.bin", b"must-not-escape"))
    package = data / "IndicaX.zip"
    with zipfile.ZipFile(package, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for name, contents in entries:
            archive.writestr(name, contents)
    (data / "IndicaX.sha256").write_text(
        hashlib.sha256(package.read_bytes()).hexdigest() + "\n", encoding="ascii"
    )

    (root / "indicax.txt").write_text(f"{OLD_VERSION}\n", encoding="ascii")
    (root / "atmosphere").mkdir(parents=True)
    (root / "atmosphere/package3").write_bytes(b"old-package3")
    (root / "bootloader").mkdir(parents=True)
    (root / "bootloader/update.bin").write_bytes(b"old-bootloader")
    existing = root / "switch/xu-tests/item-00.bin"
    existing.parent.mkdir(parents=True)
    existing.write_bytes(b"old-00")


def simulate_helper(root: Path) -> None:
    """Apply the staged files in the same order as third_party/aiosu-rcm."""
    for name in ("atmosphere/fusee-secondary.bin", "sept/payload.bin",
                 "atmosphere/stratosphere.romfs", "atmosphere/package3", "payload.bin"):
        pending = root / (name + ".aio")
        if pending.is_file():
            pending.replace(root / name)


def finish_install(tool: Path, root: Path) -> None:
    simulate_helper(root)
    run([str(tool), "finish", str(root)])


def check_install_and_recovery(update_tool: Path, temporary: Path) -> None:
    successful_sd = temporary / "successful-sd"
    create_sd(successful_sd)
    inspected = run([str(update_tool), "inspect", str(successful_sd)])
    expected_files = PAYLOAD_FILES + 3
    if f"version={EXPECTED_VERSION} files={expected_files}" not in inspected:
        raise AssertionError(f"valid IndicaX archive was not inspected correctly: {inspected}")

    run([str(update_tool), "install", str(successful_sd)])
    if (successful_sd / "indicax.txt").read_text(encoding="ascii").strip() != OLD_VERSION:
        raise AssertionError("published the new version before checking the boot")
    data = successful_sd / "switch/x-updater"
    if not (data / "transaction/awaiting").is_file() or not (data / "IndicaX.zip").is_file():
        raise AssertionError("discarded the journal or archive before boot")
    if (successful_sd / "bootloader/update.bin").read_bytes() != b"new-bootloader":
        raise AssertionError("successful install did not update bootloader/update.bin")
    if (successful_sd / "atmosphere/package3").read_bytes() != b"old-package3":
        raise AssertionError("deferred Atmosphere file was replaced before reboot")
    if (successful_sd / "atmosphere/package3.aio").read_bytes() != b"new-package3":
        raise AssertionError("deferred Atmosphere file was not staged")
    if (successful_sd / "switch/xu-tests/item-21.bin").read_bytes() != b"new-21":
        raise AssertionError("successful install omitted a managed file")
    finish_install(update_tool, successful_sd)
    run([str(update_tool), "finish", str(successful_sd)])  # Reopening must be harmless.
    if (successful_sd / "indicax.txt").read_text(encoding="ascii").strip() != EXPECTED_VERSION:
        raise AssertionError("boot verification did not publish the version")
    if (data / "IndicaX.zip").exists() or (data / "transaction/backup").exists():
        raise AssertionError("successful boot retained the archive or transaction backups")
    if any((data / "transaction" / name).exists() for name in ("pending", "awaiting")):
        raise AssertionError("successful install left a transaction marker")

    interrupted_sd = temporary / "interrupted-sd"
    create_sd(interrupted_sd)
    run([str(update_tool), "interrupt", str(interrupted_sd)], expected=7)
    if not (interrupted_sd / "switch/x-updater/transaction/pending").is_file():
        raise AssertionError("interrupted install did not leave its recovery journal")
    run([str(update_tool), "recover", str(interrupted_sd)])
    if (interrupted_sd / "indicax.txt").read_text(encoding="ascii").strip() != OLD_VERSION:
        raise AssertionError("recovery did not preserve the previous package version")
    if (interrupted_sd / "bootloader/update.bin").read_bytes() != b"old-bootloader":
        raise AssertionError("recovery did not restore the previous bootloader")
    if (interrupted_sd / "switch/xu-tests/item-00.bin").read_bytes() != b"old-00":
        raise AssertionError("recovery did not restore an existing file")
    if (interrupted_sd / "switch/xu-tests/item-21.bin").exists():
        raise AssertionError("recovery left a newly installed file behind")
    if (interrupted_sd / "atmosphere/package3.aio").exists():
        raise AssertionError("recovery left a deferred payload behind")
    if (interrupted_sd / "switch/x-updater/transaction/pending").exists():
        raise AssertionError("recovery did not remove its transaction marker")


def check_tinfoil_profile(update_tool: Path, temporary: Path) -> None:
    root = temporary / "custom-sd"
    create_sd(root)
    package = root / "switch/x-updater/IndicaX.zip"
    profile = {
        "tinfoil/tinfoil.nro": b"custom build",
        "tinfoil/locations.conf": b"local shop",
        "tinfoil/options.json": b'{"streamInstall":1}',
        "tinfoil/socket.json": b"custom socket",
        "tinfoil/db/titles.json": b"local database",
        "tinfoil/options.json.indicax-v1.bak": b"backup",
        "Tinfoil-Applet/Tinfoil-Applet.nro": b"alternate build",
    }
    with zipfile.ZipFile(package, "a") as archive:
        for name, data in profile.items():
            path = root / "switch" / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            archive.writestr("switch/" + name, b"legacy package")
        archive.writestr("switch/TINFOIL/extra.db", b"unwanted import")
        archive.writestr("switch/tinfoil/db/titles.US.en.json", b"invalid or old database")
        archive.writestr("switch/tinfoil/LEIA-ME.txt", b"new instructions")
    package.with_suffix(".sha256").write_text(hashlib.sha256(package.read_bytes()).hexdigest() + "\n")
    if "tinfoil=preserve" not in run([str(update_tool), "inspect", str(root)]):
        raise AssertionError("missing Tinfoil preservation notice")
    run([str(update_tool), "install", str(root)])
    finish_install(update_tool, root)
    for name, data in profile.items():
        if (root / "switch" / name).read_bytes() != data:
            raise AssertionError(f"changed user file: {name}")
    if (root / "switch/tinfoil/db/titles.US.en.json").exists():
        raise AssertionError("imported an unrecognized database seed")
    if (root / "switch/TINFOIL/extra.db").exists():
        raise AssertionError("imported a legacy Tinfoil database")
    if (root / "switch/tinfoil/LEIA-ME.txt").read_bytes() != b"new instructions":
        raise AssertionError("missing updated Tinfoil instructions")


def check_cleanup(tool: Path, temporary: Path) -> None:
    root = temporary / "cleanup-sd"
    create_sd(root)
    data = root / "switch/x-updater"
    package = data / "IndicaX.zip"
    module = "atmosphere/contents/0123456789ABCDEF/"
    other = "atmosphere/contents/0123456789ABCD01/"
    custom = "atmosphere/contents/0123456789ABCD02/"
    added = "atmosphere/contents/0123456789ABCD03/"
    orphan = "switch/obsolete/obsolete.nro"
    overlay = "switch/.overlays/edited.ovl"
    tf = "switch/tinfoil/icons.db"
    temp = "switch/tinfoil/db/titles.US.en.json.tmp"
    xf = "switch/xfoil/catalog-cache-1.json"
    xf4 = "switch/xfoil/catalog-cache-4.json"
    keep = {
        "config/local.ini": b"local",
        "switch/EdiZon/profile.zip": b"personal profile",
        "switch/DBI/.DBI.nro.star": b"favorite",
        "switch/tinfoil/locations.conf": b"shop",
        "switch/tinfoil/db/titles.US.en.json": b"title database",
        "switch/tinfoil/db/cheats.json": b"cheats",
        "switch/xfoil/catalog-cache-5.json": b"unknown",
        "switch/xfoil/sources.json": b"accounts",
        "switch/xfoil/downloads/save.dat": b"partial",
        "switch/other/user.nro": b"manual",
        "switch/.DS_Store": b"untouched",
        "switch/._test": b"untouched",
        "Nintendo/file": b"saves",
        "emuMMC/file": b"emulated",
        custom + "exefs.nsp": b"custom module",
        custom + "custom.ini": b"my settings",
    }

    def put(name, value):
        dest = root / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(value)

    def feed(extra):
        with zipfile.ZipFile(package, "w") as z:
            for name, value in archive_entries() + list(extra.items()):
                z.writestr(name, value)
        package.with_suffix(".sha256").write_text(hashlib.sha256(package.read_bytes()).hexdigest() + "\n")

    def invoke(mode, choices=None, stop=None):
        env = os.environ.copy()
        env.pop("XU_TEST_CLEANUP", None)
        if choices is not None:
            env["XU_TEST_CLEANUP"] = choices
        if stop:
            env["XU_TEST_INTERRUPT_AFTER"] = stop
        result = subprocess.run([str(tool), mode, str(root)], env=env, capture_output=True, text=True)
        if result.returncode != (7 if stop else 0):
            raise AssertionError(f"{mode}: {result.stderr} {result.stdout}")
        if mode == "install":
            finish_install(tool, root)
        return result.stdout

    def snapshot():
        return {p.relative_to(root): p.read_bytes() for p in root.rglob("*") if p.is_file()}

    def check_keep():
        for name, value in keep.items():
            assert (root / name).read_bytes() == value, name
        assert not (root / custom / "flags/boot2.flag").exists()

    for name, value in keep.items():
        put(name, value)
    feed({orphan: b"original", overlay: b"overlay",
          module+"exefs.nsp": b"package", module+"flags/boot2.flag": b"",
          module+"toolbox.json": b"{}", other+"exefs.nsp": b"default",
          custom+"exefs.nsp": b"collision", custom+"flags/boot2.flag": b"",
          added+"exefs.nsp": b"package", "config/local.ini": b"defaults",
          "switch/DBI/.DBI.nro.star": b"default", "switch/EdiZon/profile.zip": b"default"})
    invoke("install")
    check_keep()
    keep.update({overlay: b"edited", other+"exefs.nsp": b"user replacement",
                 added+"exefs.nsp": b"package", added+"extra.cfg": b"personal"})
    for name, value in keep.items():
        put(name, value)
    for name in (tf, temp, xf, xf4):
        put(name, b"cache")
    feed({})
    put("atmosphere/package3", b"other distribution")
    assert "cleanup[1]=1 files=0 " in invoke("inspect")
    put("atmosphere/package3", b"new-package3")
    before = snapshot()
    preview = invoke("inspect")
    for index, count in enumerate([1, 3, 2, 2]):
        assert f"cleanup[{index}]={int(index < 2)} files={count} " in preview, preview
    assert snapshot() == before
    stale = subprocess.run([str(tool), "install", str(root)], capture_output=True,
                           env=dict(os.environ, XU_TEST_STALE_REVIEW="1"), text=True)
    assert stale.returncode == 1 and "Revise o pacote" in stale.stderr and snapshot() == before
    for stop in (module+"exefs.nsp", tf):
        invoke("interrupt", "1111", stop)
        invoke("recover")
        assert snapshot() == before, stop
    # The inventory is committed after the helper has applied the staged files.
    env = dict(os.environ, XU_TEST_CLEANUP="1111")
    subprocess.run([str(tool), "install", str(root)], env=env, check=True)
    simulate_helper(root)
    invoke("finish", stop="switch/x-updater/indicax.inventory")
    invoke("recover")
    assert snapshot() == before, "inventory"
    inv = data / "indicax.inventory"
    original = inv.read_bytes()
    inv.write_bytes(original[:-1])
    assert "cleanup[0]=1 files=0 " in invoke("inspect")
    assert "cleanup[1]=1 files=0 " in invoke("inspect")
    inv.write_bytes(original)
    invoke("install", "0000")
    for name in [tf, temp, xf, xf4, orphan, module+"exefs.nsp"]:
        assert (root / name).is_file(), name
    feed({})
    # The direct A path must apply the two defaults without any test override.
    invoke("install")
    assert not (root / module).exists()
    for name in [orphan, module+"exefs.nsp", module+"flags/boot2.flag", module+"toolbox.json"]:
        assert not (root / name).exists(), name
    for name in [tf, temp, xf, xf4]:
        assert (root / name).is_file(), name
    check_keep()
    feed({})
    invoke("install", "1110")
    assert not (root / tf).exists() and not (root / temp).exists()
    assert (root / xf).is_file() and (root / xf4).is_file()
    put(tf, b"second cache")
    feed({})
    invoke("install", "1101")
    assert not (root / xf).exists() and not (root / xf4).exists()
    assert (root / tf).read_bytes() == b"second cache"
    feed({module+"exefs.nsp": b"return", module+"flags/boot2.flag": b""})
    invoke("install")
    assert (root / module / "exefs.nsp").read_bytes() == b"return"
    (root / module / "flags/boot2.flag").unlink()
    feed({module+"exefs.nsp": b"upgrade", module+"flags/boot2.flag": b""})
    invoke("install")
    assert (root / module / "exefs.nsp").read_bytes() == b"upgrade"
    assert not (root / module / "flags/boot2.flag").exists()
    check_keep()

    # Binary companions follow their app. Leave customized pairs untouched.
    dbi = ["switch/DBI/DBI.nro", "switch/DBI/translation.bin"]
    menu = ["hbmenu.nro", "switch/sphaira/sphaira.nro", "config/sphaira/plugins/video.plugin"]
    settings = "config/sphaira/config.ini"
    put(settings, b"private")
    for v in (b"initial", b"updated"):
        feed({path: v for path in dbi + menu + [settings]})
        invoke("install")
        assert all((root / path).read_bytes() == v for path in dbi + menu)
        assert (root / settings).read_bytes() == b"private"
    put(dbi[0], b"custom app")
    put(menu[-1], b"custom plugin")
    feed({path: b"next" for path in dbi + menu})
    invoke("install")
    assert (root / dbi[0]).read_bytes() == b"custom app"
    assert (root / dbi[1]).read_bytes() == b"updated"
    assert (root / menu[-1]).read_bytes() == b"custom plugin"
    assert all((root / path).read_bytes() == b"updated" for path in menu[:-1])


def check_zip_traversal_rejected(update_tool: Path, temporary: Path) -> None:
    unsafe_sd = temporary / "unsafe-sd"
    create_sd(unsafe_sd, invalid_path=True)
    output = run([str(update_tool), "inspect", str(unsafe_sd)], expected=1)
    if "Caminho invalido no ZIP" not in output:
        raise AssertionError(f"unsafe ZIP path was rejected for the wrong reason: {output}")
    if (temporary / "outside.bin").exists():
        raise AssertionError("unsafe archive wrote a file outside the SD root")


def check_indicax(catalog_tool: Path, update_tool: Path, temporary: Path) -> None:
    status = temporary / "indicax_status"
    compiler = shlex.split(os.environ.get("CC", "cc"))
    run([*compiler, "-std=c11", "-O2", "-Wall", "-Wextra", "-Isource",
         "tests/indicax_status.c", "source/ui.c", "-o", str(status)])
    run([str(status)])

    # GitHub can return releases out of order. Ignore drafts and pre-releases.
    repo = "example/IndicaX"
    releases = []
    for version in ("1.23.5.0-9", "1.23.6.0-2", "1.23.6.0-1", "1.23.5.0-10", "1.23.5.0-2"):
        name = f"IndicaX-{version}.zip"
        releases.append({
            "tag_name": f"v{version}",
            "draft": version == "1.23.6.0-2",
            "prerelease": version == "1.23.6.0-1",
            "assets": [{"name": name, "size": 1024, "digest": "sha256:" + "a" * 64,
                        "browser_download_url": f"https://github.com/{repo}/releases/download/v{version}/{name}"}],
        })
    response = temporary / "releases.json"
    response.write_text(json.dumps(releases), encoding="utf-8")
    output = run([str(catalog_tool), "0", str(response), repo])
    if "entries=1 direct=1 first=1.23.5.0-10 " not in output:
        raise AssertionError(f"unexpected package selection: {output}")

    sd = temporary / "versions"
    create_sd(sd)
    marker = sd / "indicax.txt"
    marker.write_text("1.2.3.4-10", encoding="ascii")
    output = run([str(update_tool), "inspect", str(sd)], expected=1)
    if "mais antigo" not in output:
        raise AssertionError(f"older package was not rejected correctly: {output}")
    marker.write_bytes((EXPECTED_VERSION + "\r\n").encode("ascii"))
    (sd / "bootloader/update.bin").write_bytes(b"new-bootloader")
    output = run([str(update_tool), "inspect", str(sd)])
    total = sum(len(data) for _, data in archive_entries())
    if f"bytes={total}\n" not in output:
        raise AssertionError(f"reinstall should include unchanged files: {output}")
    for value in (b"", b"invalid", b"1.2.3.4-10\x00tail", b"1.2.3.4-10\ninvalid"):
        marker.write_bytes(value)
        run([str(update_tool), "inspect", str(sd)])


def main() -> None:
    check_embedded_catalog()
    with tempfile.TemporaryDirectory(prefix="xupdater-host-checks-") as directory:
        temporary = Path(directory)
        catalog_tool, update_tool = compile_host_tools(temporary)
        from check_firmware import check_firmware
        from check_transaction import check as check_transaction
        check_firmware(temporary)
        check_transaction(update_tool, temporary)
        check_catalog_parser(catalog_tool)
        check_indicax(catalog_tool, update_tool, temporary)
        check_install_and_recovery(update_tool, temporary)
        check_tinfoil_profile(update_tool, temporary)
        check_cleanup(update_tool, temporary)
        check_zip_traversal_rejected(update_tool, temporary)
    print("Host checks passed: catalog sync/parsing, IndicaX versions/UI, install, Tinfoil profile, smart cleanup, rollback recovery, ZIP traversal")


if __name__ == "__main__":
    try:
        main()
    except (AssertionError, OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"Host checks failed: {error}", file=sys.stderr)
        sys.exit(1)
