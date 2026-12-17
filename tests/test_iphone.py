# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""An iPhone's internet: the blocks it sends, its state, and its two programs started and ended (tests/iphone.cpp), built
for the host, the blocks with the address sanitizer too; and where device.py puts the programs."""
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class IphoneTests(unittest.TestCase):
    def test_blocks_states_and_programs(self):
        with tempfile.TemporaryDirectory() as temp:
            binary, checked = Path(temp) / "iphone", Path(temp) / "checked"
            build = [os.environ.get("CXX", "c++"), "-std=c++17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-pthread",
                     "-I" + str(ROOT / "src"), str(ROOT / "tests/iphone.cpp"),
                     str(ROOT / "src/melodee/net/iphone_tether.cpp"), str(ROOT / "src/melodee/net/child.cpp"), "-o"]
            subprocess.run([*build, str(checked), "-fsanitize=address"], check=True)
            result = subprocess.run([str(checked), "blocks"], capture_output=True, text=True, timeout=120)
            self.assertEqual(result.returncode, 0, result.stderr)
            subprocess.run([*build, str(binary)], check=True)
            result = subprocess.run([str(binary), temp], capture_output=True, text=True, timeout=120)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("iphone ok", result.stdout)
            self.assertNotIn("UDID", result.stdout + result.stderr)  # what usbmuxd says goes nowhere


class DeviceTests(unittest.TestCase):
    """device.py start and install-sd with the MPC's side written down instead."""

    def device(self, programs):
        spec = importlib.util.spec_from_file_location("melodee_device", ROOT / "device.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        module.IPHONE = programs
        base = module.base_device()
        device = base.Device(port=22)
        self.ran, self.copied = [], []
        device.run = lambda command, **_: self.ran.append(command) or subprocess.CompletedProcess(command, 0, "", "")
        device.copy = lambda source, target: self.copied.append((Path(source).name, target))
        return module, device

    def test_the_programs_go_with_the_app(self):
        with tempfile.TemporaryDirectory() as temp:
            for name in ("usbmuxd", "iphone-link"):
                (Path(temp) / name).write_bytes(b"\x7fELF " + name.encode())
            module, device = self.device(Path(temp))
            device.copy_iphone("/run/sample-base-release-0123456789ab")
            self.assertEqual(self.copied, [(name, f"/run/sample-base-release-0123456789ab/iphone/{name}") for name in ("usbmuxd", "iphone-link")])
            self.assertTrue(any("sha256sum -c" in command for command in self.ran))

    def test_start_and_install_use_it(self):
        with tempfile.TemporaryDirectory() as temp:
            for name in ("usbmuxd", "iphone-link"):
                (Path(temp) / name).write_bytes(b"\x7fELF")
            module, device = self.device(Path(temp))
            parent = type(device).__mro__[1]
            before = parent.stage, parent.install_sd, parent.card
            try:
                parent.stage = lambda self: "/run/sample-base-release-0123456789ab"
                parent.install_sd = lambda self, app, remove_plugins=False: None
                parent.card = lambda self: "/media/CARD"
                self.assertEqual(device.stage(), "/run/sample-base-release-0123456789ab")
                device.install_sd("melodee")
            finally:
                parent.stage, parent.install_sd, parent.card = before
            self.assertEqual([target for _, target in self.copied],
                             ["/run/sample-base-release-0123456789ab/iphone/usbmuxd", "/run/sample-base-release-0123456789ab/iphone/iphone-link",
                              "/media/CARD/autorun/sample-base/iphone/usbmuxd", "/media/CARD/autorun/sample-base/iphone/iphone-link"])

    def test_without_them_nothing_is_copied(self):
        _, device = self.device(Path("/nonexistent"))
        device.copy_iphone("/run/x")
        self.assertEqual((self.ran, self.copied), ([], []))


if __name__ == "__main__":
    unittest.main()
