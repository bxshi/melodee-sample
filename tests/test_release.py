# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""The release zip's autorun is signed, its files are checked and its boot
hands the melodee folder to the base's SD boot scripts. Its file list is
signed with the key in src/melodee/shell/update.h."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import make_release  # noqa: E402


@unittest.skipUnless((ROOT / "build/deps/rubik/OFL.txt").is_file(), "dependencies not fetched")
class ReleaseTests(unittest.TestCase):
    def collect(self):
        with tempfile.TemporaryDirectory() as temp:
            binary = Path(temp) / "melodee"
            binary.write_bytes(b"\x7fELF not really")
            stems = Path(temp) / "stems" # as tools/stems/build.py leaves it
            (stems / "licenses").mkdir(parents=True)
            (stems / "melodee-stems").write_bytes(b"\x7fELF nor this")
            (stems / "spleeter-4stems.f16").write_bytes(b"MLST and no weights")
            (stems / "licenses/README.txt").write_text("where its sources are\n")
            notes = Path(temp) / "notes" # as tools/notes/build.py leaves it
            (notes / "licenses").mkdir(parents=True)
            (notes / "melodee-notes").write_bytes(b"\x7fELF of notes")
            (notes / "libonnxruntime.so.1").write_bytes(b"\x7fELF of the runtime")
            (notes / "guitar.onnx").write_bytes(b"no weights here")
            (notes / "piano.onnx").write_bytes(b"nor here")
            (notes / "licenses/README.txt").write_text("where the network is from\n")
            iphone = Path(temp) / "iphone" # as tools/iphone/build.py leaves it
            (iphone / "licenses").mkdir(parents=True)
            (iphone / "usbmuxd").write_bytes(b"\x7fELF of usbmuxd")
            (iphone / "iphone-link").write_bytes(b"\x7fELF of the link")
            (iphone / "licenses/README.txt").write_text("where its sources are\n")
            return make_release.collect(binary, "v0.1.0-alpha.1", "0123456789ab", stems, notes, iphone)

    def test_autorun_is_signed_and_starts_the_melodee_folder(self):
        files = self.collect()
        script, manifest = files["autorun/autorun.sh"].decode(), files["autorun/autorun.json"].decode()
        self.assertEqual(files["autorun/autorun.check"].decode(), make_release.base_device().autorun_check(manifest, script))
        self.assertIn('sd-boot.sh" "$D/melodee"', script)
        self.assertTrue(script.startswith("#!/bin/sh\n"))

    def test_checksums_cover_what_sd_worker_copies(self):
        files = self.collect()
        listed = {}
        for line in files["autorun/melodee/SHA256SUMS"].decode().splitlines():
            digest, name = line.split("  ")
            listed[name] = digest
        self.assertEqual(set(listed), {"sample-base", "restore-stock.sh", "sd-boot.sh", "sd-worker.sh", "sd-update.sh"})
        for name, digest in listed.items():
            self.assertEqual(hashlib.sha256(files["autorun/melodee/" + name]).hexdigest(), digest)
        self.assertEqual(files["autorun/melodee/app"], b"melodee\n")

    def test_nothing_private_ships(self):
        for name, data in self.collect().items():
            make_release.scan(name, data)
        self.assertIn(b"v0.1.0-alpha.1", self.collect()["autorun/melodee/README.txt"])

    def test_zip_is_the_autorun_folder_and_the_top_autorun(self):
        files = self.collect()
        self.assertEqual({name.split("/")[0] for name in files}, {"autorun", "autorun.sh"})
        # Firmware 1.4 runs only an autorun.sh at the card's top: it runs the folder's.
        self.assertEqual(files["autorun.sh"], (ROOT / "base/install/top-autorun.sh").read_bytes())
        self.assertIn("autorun/melodee/licenses/LICENSE-AGPL-3.0.txt", files)
        self.assertIn(b"section 7", files["autorun/melodee/licenses/NOTICE.txt"])
        self.assertIn(b"MIT License", files["autorun/melodee/licenses/ellic-core-LICENSE.txt"])

    def test_schwung_and_quickjs_licences_ship(self):
        # A module's pages run Schwung's screen code, carried in the binary (tools/schwung_pack.py), on QuickJS, linked
        # in: both MIT, each licence as its pinned source has it (THIRD_PARTY.md, "Schwung's modules").
        files = self.collect()
        licenses = "autorun/melodee/licenses/"
        self.assertEqual(files[licenses + "Schwung-LICENSE.txt"], (ROOT / "build/deps/schwung/LICENSE").read_bytes())
        self.assertEqual(files[licenses + "QuickJS-LICENSE.txt"], (ROOT / "build/deps/quickjs/LICENSE").read_bytes())
        self.assertIn(b"Copyright (c) 2025-2026 Charles Vestal", files[licenses + "Schwung-LICENSE.txt"])
        self.assertIn(b"Fabrice Bellard", files[licenses + "QuickJS-LICENSE.txt"])

    def test_the_font_of_schwungs_pages_ships_its_licence(self):
        # Schwung's 5x7 font, carried with its screen code, is adapted from oled-font-5x7 (Schwung's
        # scripts/generate_font.py): MIT, its LICENSE as the npm package 1.0.3 has it, kept in release/licenses/.
        files = self.collect()
        kept = (ROOT / "release/licenses/oled-font-5x7-LICENSE.txt").read_bytes()
        self.assertEqual(hashlib.sha256(kept).hexdigest(), "0fe6de53277ab92801c85a53585187c02a6e0684348ae238e9568ef8916e5947")
        self.assertEqual(files["autorun/melodee/licenses/oled-font-5x7-LICENSE.txt"], kept)
        self.assertIn(b"Copyright (c) 2014 Suz Hinton", kept)

    def test_the_note_program_ships_in_a_folder_of_its_own(self):
        files = self.collect()
        self.assertEqual(files["autorun/melodee/notes/melodee-notes"], b"\x7fELF of notes") # where Melodee looks for it
        self.assertEqual(files["autorun/melodee/notes/libonnxruntime.so.1"], b"\x7fELF of the runtime") # beside it, where it looks
        self.assertEqual(files["autorun/melodee/notes/guitar.onnx"], b"no weights here")
        self.assertEqual(files["autorun/melodee/notes/piano.onnx"], b"nor here")
        self.assertIn("autorun/melodee/licenses/notes/README.txt", files)
        self.assertNotIn("melodee-notes", files["autorun/melodee/SHA256SUMS"].decode())

    def test_the_iphones_programs_ship_in_a_folder_of_their_own(self):
        files = self.collect()
        self.assertEqual(files["autorun/melodee/iphone/usbmuxd"], b"\x7fELF of usbmuxd") # where Melodee looks for them
        self.assertEqual(files["autorun/melodee/iphone/iphone-link"], b"\x7fELF of the link")
        self.assertIn("autorun/melodee/licenses/iphone/README.txt", files)
        self.assertNotIn("usbmuxd", files["autorun/melodee/SHA256SUMS"].decode())

    def test_the_stem_separator_ships_in_a_folder_of_its_own(self):
        files = self.collect()
        self.assertEqual(files["autorun/melodee/stems/melodee-stems"], b"\x7fELF nor this") # where Melodee looks for it
        self.assertEqual(files["autorun/melodee/stems/spleeter-4stems.f16"], b"MLST and no weights") # its model beside it
        self.assertIn("autorun/melodee/licenses/stems/README.txt", files)
        self.assertNotIn("melodee-stems", files["autorun/melodee/SHA256SUMS"].decode()) # not among what sd-worker.sh copies into RAM

    def test_release_list_covers_every_file_and_is_signed(self):
        try:
            tool = make_release.openssl()
        except RuntimeError:
            self.skipTest("no OpenSSL 3")
        files = self.collect()
        with tempfile.TemporaryDirectory() as temp:
            key, public = Path(temp) / "key.pem", Path(temp) / "public.pem"
            subprocess.run([tool, "genpkey", "-algorithm", "ed25519", "-out", str(key)], check=True, capture_output=True)
            subprocess.run([tool, "pkey", "-in", str(key), "-pubout", "-out", str(public)], check=True)
            # A key that does not match update.h is rejected.
            with self.assertRaises(RuntimeError) as raised:
                make_release.sign(dict(files), key)
            self.assertIn("update.h", str(raised.exception))
            with mock.patch.object(make_release, "public_key", return_value=public.read_text()):
                signed = make_release.sign(dict(files), key)
            listing = signed["autorun/melodee/RELEASE.sha256"].decode().splitlines()
            # Every file but the top autorun.sh, which the update installer of earlier releases would refuse.
            self.assertEqual([line.split("  ")[1] for line in listing], sorted(set(files) - {"autorun.sh"}))
            self.assertTrue(all(line.split("  ")[1].startswith("autorun/") for line in listing))
            for line in listing:
                digest, name = line.split("  ")
                self.assertEqual(hashlib.sha256(files[name]).hexdigest(), digest)
            (Path(temp) / "list").write_bytes(signed["autorun/melodee/RELEASE.sha256"])
            (Path(temp) / "list.sig").write_bytes(signed["autorun/melodee/RELEASE.sha256.sig"])
            subprocess.run([tool, "pkeyutl", "-verify", "-pubin", "-inkey", str(public), "-rawin",
                            "-in", str(Path(temp) / "list"), "-sigfile", str(Path(temp) / "list.sig")],
                           check=True, capture_output=True)
        with self.assertRaises(RuntimeError) as raised:
            make_release.sign(dict(files), Path("/nonexistent/key.pem"))
        self.assertIn("openssl genpkey", str(raised.exception))

    def test_public_key_matches_update_h(self):
        key = make_release.public_key()
        self.assertTrue(key.startswith("-----BEGIN PUBLIC KEY-----\n") and key.endswith("-----END PUBLIC KEY-----\n"))
        self.assertEqual(len(key.splitlines()), 3)


if __name__ == "__main__":
    unittest.main()
