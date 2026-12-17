# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Fetch Melodee's pinned dependencies into ignored build storage: its typefaces,
Rubik, the faces Settings' Font offers and the built-in MIDI FX's (SIL OFL 1.1), the CLAP plug-in headers (MIT), and the
stem separator's sources: SpleeterRT (GPL-3.0), OpenBLAS (BSD-3-Clause) and Deezer's Spleeter 4-stem model (MIT).

The build embeds build/deps/rubik/Rubik-VF.ttf and build/deps/fonts/*/ in the binary
(src/melodee/ui/font_data.cpp); every weight comes from a face's wght axis.
The CLAP host (src/melodee/plugin/clap_instance.cpp) includes
build/deps/clap/include. tools/stems/build.py builds the stem separator from
build/deps/spleeterrt, build/deps/openblas and build/deps/spleeter-4stems.
The note program's runtime and networks (tools/notes/build.py) are in build/deps/onnxruntime and build/deps/notes-model.
The iPhone tethering programs (tools/iphone/build.py) are built from build/deps/iphone: usbmuxd (GPL-3.0), libimobiledevice,
its helper libraries and libusb (LGPL-2.1-or-later).
Schwung's modules (src/melodee/schwung/): QuickJS (MIT), the release Schwung builds (its libs/quickjs/quickjs-2025-04-26,
identical file for file), so a module's page script runs on the same engine here as under Schwung, built into the
binary from build/deps/quickjs; and Schwung's own screen code (MIT), build/deps/schwung, for the tests and the product
that ships it.
"""
from pathlib import Path
import hashlib
import importlib.util
import json
import shutil
import struct
import subprocess
import tarfile
import urllib.request
import zlib

REVISION = "5bb28733cec313b63fbd415b574b5ae35c8aa8b8"  # google/fonts
BASE = f"https://raw.githubusercontent.com/google/fonts/{REVISION}/ofl/rubik/"
FILES = {
    "Rubik-VF.ttf": ("Rubik%5Bwght%5D.ttf", "1b3a7437ba2af80e465e773ed60c5036d1ba6ace492d89046dbcf18fb31e4e88"),
    "OFL.txt": ("OFL.txt", "472cbe7c25441df63e9c7864b43eb3c0f4b3df950c66a76224e6cfe1eae843fb"),
}

# Settings > SCREEN > Font's other faces, and one more: folder, the google/fonts path, the font's and its OFL.txt's SHA-256.
FACES = {
    "intertight": ("InterTight%5Bwght%5D.ttf", "b81b73dcb64df3c230cabade7df6c5773bf863233f24c9ee51087519f1f88b6f",
                   "50240ab035cf1b6b3307940235481d515c4b6de3ab1fa843dbe59e7892cb9d58"),
    "atkinsonhyperlegiblenext": ("AtkinsonHyperlegibleNext%5Bwght%5D.ttf", "5a455d1cfa099b601ab70751bb9673e8fe1854dc4500c80e1a220d0d75e31745",
                                 "aca6a428580965d2297d1b718042dd427c2a9443ece3b0d02d758e161e0c4030"),
    "spacegrotesk": ("SpaceGrotesk%5Bwght%5D.ttf", "acad6de1fc93436f5c0f1f4137751ef04f1aea3063e7036535970ffcfbd79f72",
                     "564ce565c371c5e5bbf286006565a7c9aa55a9f56e7ca58d56e05d649dd61a72"),
    "ibmplexsans": ("IBMPlexSans%5Bwdth,wght%5D.ttf", "3b031aa4216174205bd8471f88a49b91f093169e9e87bd5262242bc5967fe2e3",
                    "7e6b2818edbd8f6a01ae80641cc8f16a51080d08fb4e532be3a0b6f74adb07da"),
    "manrope": ("Manrope%5Bwght%5D.ttf", "3ae11c49db0455a3cc33e37d380f20fdb8c7f8b41dc07625c177e3d87a9d6ae6",
                "58172e0c0fac2cda8a37b348164bb55e44b0e69051e557e92b1d3f6910141f7b"),
    "vt323": ("VT323-Regular.ttf", "cf4de751ada78ceac033dbe16a687742939995b77bc2a052ae17a4957958594d",
              "27d9af34210253e7ca1251fbace86c6f65b40031d6ce1a75493a1b2093631298"),
    # Not offered there: the built-in MIDI FX's own screens (src/melodee/note_fx_screens/).
    "nationalpark": ("NationalPark%5Bwght%5D.ttf", "17699dc82c52b177b95dec6805c8091ab79a965c866fa0f07ffa8672ddde0b5c",
                     "81c6c71d83b5b45d7344f96df12bb4a2477a5b092a9144757ee1d0f50f855175"),
}


def fetch(url, path, digest, what):
    if path.exists() and hashlib.sha256(path.read_bytes()).hexdigest() == digest:
        return
    with urllib.request.urlopen(url, timeout=60) as response:
        data = response.read()
    if hashlib.sha256(data).hexdigest() != digest:
        raise RuntimeError(what + " checksum mismatch")
    path.write_bytes(data)


CLAP_TAG = "1.2.9"
CLAP_REVISION = "cd94482ba5941ae410809b6fbaed3bc851044270"  # free-audio/clap 1.2.9


def prepare_clap(root):
    path = Path(root) / "build/deps/clap"
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["git", "-c", "advice.detachedHead=false", "clone", "--depth", "1", "--branch", CLAP_TAG,
                        "https://github.com/free-audio/clap.git", str(path)], check=True)
    revision = subprocess.check_output(["git", "-C", str(path), "rev-parse", "HEAD"], text=True).strip()
    if revision != CLAP_REVISION:
        raise RuntimeError("CLAP revision mismatch; remove build/deps/clap and rebuild")


# The stem separator (tools/stems/build.py, src/melodee/shell/stems.h): the network and STFT code of
# james34602/SpleeterRT, OpenMathLib/OpenBLAS for its matrix products, and Deezer's Spleeter 4-stem model, a
# TensorFlow checkpoint in a release of deezer/spleeter (tools/stems/convert_model.py lays its weights out anew).
SPLEETERRT_REVISION = "d818fb9ca826d31cb7dda60409f3f14e6e789597"
OPENBLAS_TAG = "v0.3.28"
OPENBLAS_REVISION = "5ef8b1964658f9cb6a6324a06f6a1a022609b0c5"
SPLEETER_MODEL = "https://github.com/deezer/spleeter/releases/download/v1.4.0/4stems.tar.gz"
SPLEETER_MODEL_SHA256 = "3adb4a50ad4eb18c7c4d65fcf4cf2367a07d48408a5eb7d03cd20067429dfaa8"
SPLEETER_MODEL_FILES = ("model.index", "model.data-00000-of-00001")


# Record to notes' note program (tools/notes/build.py): ONNX Runtime as Microsoft builds it, the last release read that
# has no telemetry in it, and the guitar network as tools/notes/convert_model.py made it.
ONNXRUNTIME = "onnxruntime-linux-aarch64-1.20.1"
ONNXRUNTIME_URL = f"https://github.com/microsoft/onnxruntime/releases/download/v1.20.1/{ONNXRUNTIME}.tgz"
ONNXRUNTIME_SHA256 = "ae4fedbdc8c18d688c01306b4b50c63de3445cdf2dbd720e01a2fa3810b8106a"
NOTES_MODEL_SHA256 = {"guitar": "47cb1aea53b9b56b876b4436c4fa16a32b41f48cd791f5bfc220dccf8494a5ea",
                      "piano": "58cacd2b291cd98a915225cdce8d969ca7813f53b59ddcec5137ddeccf7404f2"}


def file_digest(path):
    digest = hashlib.sha256()
    with open(path, "rb") as file:
        for piece in iter(lambda: file.read(1 << 20), b""):
            digest.update(piece)
    return digest.hexdigest()


def head_of(path):
    return subprocess.check_output(["git", "-C", str(path), "rev-parse", "HEAD"], text=True).strip()


def prepare_stems(root):
    quiet = ["git", "-c", "advice.detachedHead=false"]
    spleeter = Path(root) / "build/deps/spleeterrt"
    if not (spleeter / "MELODEE_REVISION").is_file():
        if not spleeter.exists(): # it has no tags: the commit itself is fetched
            spleeter.mkdir(parents=True)
            subprocess.run(["git", "init", "-q", str(spleeter)], check=True)
            subprocess.run(["git", "-C", str(spleeter), "remote", "add", "origin", "https://github.com/james34602/SpleeterRT.git"], check=True)
            subprocess.run(["git", "-C", str(spleeter), "fetch", "-q", "--depth", "1", "origin", SPLEETERRT_REVISION], check=True)
            subprocess.run([*quiet, "-C", str(spleeter), "checkout", "-q", "FETCH_HEAD"], check=True)
        if head_of(spleeter) != SPLEETERRT_REVISION:
            raise RuntimeError("SpleeterRT revision mismatch; remove build/deps/spleeterrt and rebuild")
        (spleeter / "MELODEE_REVISION").write_text(SPLEETERRT_REVISION + "\n")
    openblas = Path(root) / "build/deps/openblas"
    if not (openblas / "MELODEE_REVISION").is_file():
        if not openblas.exists():
            subprocess.run([*quiet, "clone", "-q", "--depth", "1", "--branch", OPENBLAS_TAG,
                            "https://github.com/OpenMathLib/OpenBLAS.git", str(openblas)], check=True)
        if head_of(openblas) != OPENBLAS_REVISION:
            raise RuntimeError("OpenBLAS revision mismatch; remove build/deps/openblas and rebuild")
        (openblas / "MELODEE_REVISION").write_text(OPENBLAS_REVISION + "\n")
    # The model: the archive checked against its digest, then the checkpoint's two files taken out of it by name.
    model = Path(root) / "build/deps/spleeter-4stems"
    marker = model / "MELODEE_REVISION"
    if not (marker.is_file() and marker.read_text().strip() == SPLEETER_MODEL_SHA256 and all((model / name).is_file() for name in SPLEETER_MODEL_FILES)):
        model.mkdir(parents=True, exist_ok=True)
        archive = model / "4stems.tar.gz"
        if not archive.is_file() or file_digest(archive) != SPLEETER_MODEL_SHA256:
            with urllib.request.urlopen(SPLEETER_MODEL, timeout=120) as response, open(archive, "wb") as file:
                shutil.copyfileobj(response, file)
        if file_digest(archive) != SPLEETER_MODEL_SHA256:
            raise RuntimeError("Spleeter 4stems.tar.gz checksum mismatch")
        with tarfile.open(archive) as tar:
            for name in SPLEETER_MODEL_FILES:
                member = tar.extractfile(tar.getmember(name))
                with open(model / name, "wb") as file:
                    shutil.copyfileobj(member, file)
        marker.write_text(SPLEETER_MODEL_SHA256 + "\n")


def prepare_notes(root):
    runtime = Path(root) / "build/deps/onnxruntime"
    marker = runtime / "MELODEE_REVISION"
    if not (marker.is_file() and marker.read_text().strip() == ONNXRUNTIME_SHA256):
        if runtime.exists():
            shutil.rmtree(runtime)
        runtime.mkdir(parents=True)
        archive = runtime / "onnxruntime.tgz"
        fetch(ONNXRUNTIME_URL, archive, ONNXRUNTIME_SHA256, "ONNX Runtime")
        wanted = ("LICENSE", "ThirdPartyNotices.txt", "VERSION_NUMBER")
        with tarfile.open(archive) as tar: # by name: its headers, its licences and the library itself
            for member in tar.getmembers():
                name = member.name.removeprefix("./").removeprefix(ONNXRUNTIME + "/")
                if not member.isfile() or ".." in name.split("/") or not (name in wanted or name.startswith("include/") or name == "lib/libonnxruntime.so.1.20.1"):
                    continue
                target = runtime / name
                target.parent.mkdir(parents=True, exist_ok=True)
                with open(target, "wb") as file:
                    shutil.copyfileobj(tar.extractfile(member), file)
        archive.unlink()
        marker.write_text(ONNXRUNTIME_SHA256 + "\n")
    for name, digest in NOTES_MODEL_SHA256.items():
        model = Path(root) / f"build/deps/notes-model/{name}.onnx"
        if not model.is_file() or file_digest(model) != digest:
            raise RuntimeError(f"no {name} network at build/deps/notes-model/{name}.onnx: tools/notes/convert_model.py makes it")


# iPhone tethering (tools/iphone/build.py): usbmuxd, which pairs with the phone, and what it is linked with. Each the
# archive of one commit: the repository, the commit, the archive's SHA-256.
IPHONE = {
    "usbmuxd": ("libimobiledevice/usbmuxd", "78a75a31a6c016782a7aeb82cc14b331a7adbc83",
                "4026b417ae50000ea9f885f66ccfb27a959d16ba1c4da3bd9595261afef12a60"),
    "libimobiledevice": ("libimobiledevice/libimobiledevice", "844a88b8acaf531c6b80f8163b7a2f7ebb76b200",
                         "42a69711e91c9f8b70d9983bcd740a0e416130af82c50cafc3c8811ab93f4c8a"),
    "libusbmuxd": ("libimobiledevice/libusbmuxd", "9e277ffea2f43d95e1c39af5a181958547b88592",
                   "b3fb6b4febff45398348fb9e6df7a8a4138607fff56542084386bcdfb0c52c81"),
    "libplist": ("libimobiledevice/libplist", "5f87f0618b7f05508f990c366d6b4bb4ef3349c5",
                 "4d73cd2e4a5097ae778ed3cabdecea0e7ef567d0395b22d8810e0160e7e9a07b"),
    "libimobiledevice-glue": ("libimobiledevice/libimobiledevice-glue", "864943c7ad090ca1d90f49d1cd1321a84e9db617",
                              "f4a7ed316c6bf57e182765f4190a0b9f549ed7c728860d130aa94c4235647fe1"),
    "libusb": ("libusb/libusb", "87a55632db62c9bdc58cd31d3ccfa673f1bb017f", # 1.0.30
               "26733c3eee2475c062e14f80a62ece4b33ee3b33fc0c88b2758964412a42b7e0"),
}


def prepare_iphone(root):
    folder = Path(root) / "build/deps/iphone"
    folder.mkdir(parents=True, exist_ok=True)
    for name, (repository, commit, digest) in IPHONE.items():
        path = folder / name
        marker = path / "MELODEE_REVISION"
        if marker.is_file() and marker.read_text().strip() == digest:
            continue
        archive = folder / f"{name}.tar.gz"
        fetch(f"https://github.com/{repository}/archive/{commit}.tar.gz", archive, digest, name)
        staging = folder / "staging"
        shutil.rmtree(staging, ignore_errors=True)
        shutil.rmtree(path, ignore_errors=True)
        with tarfile.open(archive) as tar:
            tar.extractall(staging, filter="data")
        (staging / f"{repository.split('/')[1]}-{commit}").rename(path)
        staging.rmdir()
        archive.unlink()
        marker.write_text(digest + "\n")


# Schwung's modules: QuickJS, and Schwung's screen code at the release Melodee is tried against (v1.10.0; a module's
# min_host_version is compared with it).
QUICKJS_VERSION = "2025-04-26"
QUICKJS_URL = f"https://bellard.org/quickjs/quickjs-{QUICKJS_VERSION}.tar.xz"
QUICKJS_SHA256 = "2f20074c25166ef6f781f381c50d57b502cb85d470d639abccebbef7954c83bf"
SCHWUNG_VERSION = "1.10.0"
SCHWUNG_REVISION = "753ee1ab6c8b67743eabfe0a6583a5cd707d00aa"  # charlesvestal/schwung v1.10.0
SCHWUNG_URL = f"https://github.com/charlesvestal/schwung/archive/{SCHWUNG_REVISION}.tar.gz"
SCHWUNG_SHA256 = "d619d9e6814dd5baeace159af390f9212e14a3c8400e5889a50b8a3c32b365d6"


def prepare_quickjs(root):
    path = Path(root) / "build/deps/quickjs"
    marker = path / "MELODEE_REVISION"
    if marker.is_file() and marker.read_text().strip() == QUICKJS_SHA256 and (path / "quickjs.c").is_file():
        return
    archive = Path(root) / f"build/deps/quickjs-{QUICKJS_VERSION}.tar.xz"
    archive.parent.mkdir(parents=True, exist_ok=True)
    fetch(QUICKJS_URL, archive, QUICKJS_SHA256, "QuickJS")
    staging = Path(root) / "build/deps/quickjs-staging"
    shutil.rmtree(staging, ignore_errors=True)
    shutil.rmtree(path, ignore_errors=True)
    with tarfile.open(archive) as tar:
        tar.extractall(staging, filter="data")
    (staging / f"quickjs-{QUICKJS_VERSION}").rename(path)
    staging.rmdir()
    archive.unlink()
    marker.write_text(QUICKJS_SHA256 + "\n")


def prepare_schwung(root):
    """Schwung's src/shared and src/shadow in build/deps/schwung, its screen font in host/, as /data/UserData/schwung
    has them where Schwung is installed, and its licence (Melodee adapts some of its code). The font is drawn from
    Schwung's own table of it (tools/param-pages/font5x7.json, made from the Move's font.png), cell for cell."""
    path = Path(root) / "build/deps/schwung"
    marker = path / "MELODEE_REVISION"
    if marker.is_file() and marker.read_text().strip() == SCHWUNG_REVISION:
        return
    archive = Path(root) / f"build/deps/schwung-{SCHWUNG_REVISION[:7]}.tar.gz"
    archive.parent.mkdir(parents=True, exist_ok=True)
    fetch(SCHWUNG_URL, archive, SCHWUNG_SHA256, "Schwung")
    top = f"schwung-{SCHWUNG_REVISION}/"
    parts = {"src/shared/": "shared", "src/shadow/": "shadow"}
    table = top + "tools/param-pages/font5x7.json"
    licence = top + "LICENSE"
    staging = Path(root) / "build/deps/schwung-staging"
    shutil.rmtree(staging, ignore_errors=True)
    shutil.rmtree(path, ignore_errors=True)
    with tarfile.open(archive) as tar:
        members = [m for m in tar.getmembers()
                   if any(m.name.startswith(top + prefix) for prefix in parts) or m.name in (table, licence)]
        tar.extractall(staging, members=members, filter="data")
    path.mkdir(parents=True)
    for prefix, name in parts.items():
        (staging / top / prefix).rename(path / name)
    write_schwung_font(json.loads((staging / table).read_text(encoding="utf-8")), path / "host")
    (staging / licence).rename(path / "LICENSE")
    shutil.rmtree(staging)
    archive.unlink()
    marker.write_text(SCHWUNG_REVISION + "\n")


def write_schwung_font(table, folder):
    """font.png and font.png.dat as Schwung's generator lays them out: the characters in a strip of equal cells, white
    ink on transparency, each glyph from its cell's left edge (Schwung's loader trims every glyph to its ink, so where
    in the cell it starts changes nothing)."""
    folder.mkdir(parents=True, exist_ok=True)
    chars = list(table["glyphs"])
    cell, height = table["cellWidth"], table["height"]
    width = cell * len(chars)
    rows = [bytearray(width * 4) for _ in range(height)]
    for n, char in enumerate(chars):
        glyph = table["glyphs"][char]
        for y, bits in enumerate(glyph["rows"][:height]):
            for x in range(glyph["w"]):
                if bits & (1 << x):
                    at = (n * cell + x) * 4
                    rows[y][at:at + 4] = b"\xff\xff\xff\xff"

    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff))

    raw = b"".join(b"\x00" + bytes(row) for row in rows)
    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
    (folder / "font.png").write_bytes(png)
    (folder / "font.png.dat").write_text("".join(chars) + "\n", encoding="utf-8")


def prepare(root):
    prepare_clap(root)
    prepare_stems(root)
    prepare_notes(root)
    prepare_iphone(root)
    prepare_quickjs(root)
    prepare_schwung(root)
    folder = Path(root) / "build/deps/rubik"
    folder.mkdir(parents=True, exist_ok=True)
    for name, (remote, digest) in FILES.items():
        fetch(BASE + remote, folder / name, digest, "Rubik " + name)
    for face, (remote, digest, licence) in FACES.items():
        folder = Path(root) / "build/deps/fonts" / face
        folder.mkdir(parents=True, exist_ok=True)
        base = f"https://raw.githubusercontent.com/google/fonts/{REVISION}/ofl/{face}/"
        fetch(base + remote, folder / "face.ttf", digest, face)
        fetch(base + "OFL.txt", folder / "OFL.txt", licence, face + " OFL.txt")
    # Melodee Pixel, Melodee's own, drawn from src/melodee/ui/fonts/melodee_pixel.txt.
    spec = importlib.util.spec_from_file_location("gen_pixel_font", Path(root) / "tools/gen_pixel_font.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    module.prepare(root)
