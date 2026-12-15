#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Build the note program Melodee runs beside itself for Record to notes (src/melodee/shell/note_program.h):

  melodee-notes         tools/notes/notes_engine.cpp and core's engine/note_sections.cpp, Melodee's own
  libonnxruntime.so.1   Microsoft's ONNX Runtime (MIT), its ready-made library. This version has no telemetry in it;
                        later ones have, switched on
  guitar.onnx           the networks, as tools/notes/convert_model.py writes them
  piano.onnx
  licenses/             their licence texts and where their sources are (the release zip carries them)

Run by the Makefile (`make notes`) inside Melodee's build image:
    python3 tools/notes/build.py build/notes
The runtime comes from build/deps/onnxruntime and the models from build/deps/notes-model, which
src/melodee/dependencies.py checks. All are files of their own in the release (autorun/melodee/notes/).
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = ROOT / "build/deps/onnxruntime"
MODELS = [ROOT / f"build/deps/notes-model/{name}.onnx" for name in ("guitar", "piano")]
CORE = ROOT / "core/src"
SOURCES = [ROOT / "tools/notes/notes_engine.cpp", CORE / "melodee/engine/note_sections.cpp"]

MODEL_LICENCE = """MIT License

The networks are guitar-fl.pth (guitar.onnx) and the piano checkpoint (piano.onnx) that Xavier Riley publishes under
the MIT licence at
  https://huggingface.co/xavriley/midi-transcription-models
Both have the form of piano_transcription by Qiuqiang Kong and others (MIT), whose piano network the second is
(https://arxiv.org/abs/2010.01815). They are changed here to 8-bit numbers and to the part that finds where notes begin.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
"""


def library(runtime):
    """The shared library itself, past the links to it."""
    found = sorted(path for path in (runtime / "lib").glob("libonnxruntime*") if path.is_file() and not path.is_symlink() and path.suffix != ".a"
                   and "providers" not in path.name)
    if not found:
        raise SystemExit(f"no ONNX Runtime in {runtime}: run python3 tools/dependencies.py")
    return found[0]


def program(out, runtime=RUNTIME):
    """The program with its library beside it, where it looks for it."""
    lib = library(runtime)
    linux = sys.platform == "linux"
    shutil.copyfile(lib, out / ("libonnxruntime.so.1" if linux else lib.name))
    binary = out / "melodee-notes"
    flags = ["-O2", "-std=c++17", "-Wall", "-Wextra", f"-I{CORE}", "-isystem", str(runtime / "include")]
    if linux:
        flags += ["-mcpu=cortex-a55", "-Wl,-rpath,$ORIGIN"]
    else:
        flags += ["-Wl,-rpath,@executable_path"]
    subprocess.run([os.environ.get("CXX", "c++"), *flags, *map(str, SOURCES), str(lib), "-pthread", "-o", str(binary)], check=True)
    if linux:
        subprocess.run(["strip", str(binary)], check=True)
    return binary


def licenses(out):
    folder = out / "licenses"
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    shutil.copyfile(RUNTIME / "LICENSE", folder / "ONNX-Runtime-LICENSE.txt")
    shutil.copyfile(RUNTIME / "ThirdPartyNotices.txt", folder / "ONNX-Runtime-ThirdPartyNotices.txt")
    (folder / "Models-MIT.txt").write_text(MODEL_LICENCE)
    (folder / "README.txt").write_text(
        "Record to notes on GUITAR and PIANO runs a program of its own, melodee-notes, with the models guitar.onnx and\n"
        "piano.onnx. It runs on the sampler itself and opens no connection.\n\n"
        "The program is tools/notes/notes_engine.cpp and core/src/melodee/engine/note_sections.cpp, Melodee's own\n"
        "(AGPL 3.0 and MIT). ONNX Runtime, by Microsoft, under the MIT licence, runs the networks:\n"
        f"  https://github.com/microsoft/onnxruntime/releases/tag/v{(RUNTIME / 'VERSION_NUMBER').read_text().strip()}\n"
        "The networks' source and licence are in Models-MIT.txt.\n")


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else "build/notes").resolve()
    out.mkdir(parents=True, exist_ok=True)
    for model in MODELS:
        if not model.is_file():
            raise SystemExit(f"no {model.relative_to(ROOT)}: run python3 tools/dependencies.py")
    binary = program(out)
    for model in MODELS:
        shutil.copyfile(model, out / model.name)
    licenses(out)
    print(f"{binary}: {binary.stat().st_size // 1024} KiB")


if __name__ == "__main__":
    main()
