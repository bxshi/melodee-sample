#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Run Melodee on an MPC Sample over SSH: the base's device.py
(base/device.py) with this repository's build. Same commands: start,
install-sd, uninstall-sd, status, ctl, screenshot (and stock). start and
install-sd take the iPhone's two programs along (make iphone)."""
from pathlib import Path
import hashlib
import importlib.util
import shlex
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
# For an iPhone that shares its internet (src/melodee/net/iphone_tether.h): in a folder `iphone` beside the app, or beside
# its files on the card, as a release has them.
IPHONE = ROOT / "build/iphone"
IPHONE_FILES = ("usbmuxd", "iphone-link")


def base_device():
    path = ROOT / "base/device.py"
    if not path.is_file():
        raise SystemExit("base/ is empty: run git submodule update --init")
    spec = importlib.util.spec_from_file_location("sample_base_device", path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    module.BINARY = ROOT / "build/melodee"
    module.Device = device_with_iphone(module)
    return module


def device_with_iphone(module):
    class Device(module.Device):
        def copy_iphone(self, folder):
            """Both programs into `folder`/iphone, checked; nothing where they are not built."""
            if not all((IPHONE / name).is_file() for name in IPHONE_FILES):
                print("No iPhone programs in build/iphone (make iphone): an iPhone's internet is left out.")
                return
            folder += "/iphone"
            self.run("mkdir -p " + shlex.quote(folder))
            for name in IPHONE_FILES:
                self.copy(IPHONE / name, folder + "/" + name)
            sums = "".join(hashlib.sha256((IPHONE / name).read_bytes()).hexdigest() + "  " + name + "\n" for name in IPHONE_FILES)
            self.run("cd " + shlex.quote(folder) + " && sha256sum -c - && sync", input=sums)

        def stage(self):
            release = super().stage()
            self.copy_iphone(release)
            return release

        def install_sd(self, app, remove_plugins=False):
            super().install_sd(app, remove_plugins)
            self.copy_iphone(self.card() + "/" + module.SD_FOLDER)

        def uninstall_sd(self):
            super().uninstall_sd()
            self.run("rm -rf " + shlex.quote(self.card() + "/" + module.SD_FOLDER + "/iphone"))

    return Device


if __name__ == "__main__":
    base_device().cli(default_app="melodee")
