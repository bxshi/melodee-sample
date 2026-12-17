# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""GET MORE (src/melodee/pages/modules_page.cpp, src/melodee/shell/module_jobs.cpp): Schwung's catalog on the MPC's
own screen, on a real shell with the manager the web page uses (src/melodee/schwung/manager.h), against the stand-in
catalog and release server the manager's and the page's tests have (tests/schwung/catalog_server.py) and their module
archives (tests/test_schwung_manager.py make_archives()), a folder as the card: build/melodee's --melodee-get-more
(src/melodee/get_more_check.cpp). Runs where build/melodee runs: aarch64 Linux (make in melodee-builder)."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
sys.path.insert(0, str(ROOT / "tests/schwung"))
from catalog_server import CatalogServer  # noqa: E402
from test_schwung_manager import make_archives  # noqa: E402


class GetMoreTests(unittest.TestCase):
    @unittest.skipUnless((ROOT / "build/melodee").is_file(), "needs make's build/melodee")
    def test_get_more(self):
        """The Get more row in an empty Schwung folder and without a card; each kind of slot's list; an install's
        progress on its row, the page left and another queued meanwhile; LOAD into the slot asked for; an update;
        REMOVE refused while needed, asked, and of a module loaded in the project; the card pulled during an install;
        offline with the catalog kept and with none; Move-only and not-working modules; no row on the Move."""
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            archives = folder / "archives"
            archives.mkdir()
            make_archives(archives)
            certificates = folder / "certificates"
            certificates.mkdir()
            server = CatalogServer(archives, certificates)
            server.start()
            try:
                result = subprocess.run([str(ROOT / "build/melodee"), "--melodee-get-more", str(folder / "work"), str(archives)],
                                        cwd=folder, capture_output=True, text=True, timeout=900,
                                        env={**os.environ, **server.environment(), "HOME": temp})
            finally:
                server.stop()
            print(result.stdout.splitlines()[-1] if result.stdout else "", flush=True)
            self.assertEqual(result.returncode, 0, result.stdout[-6000:] + result.stderr[-3000:])
            self.assertRegex(result.stdout, r"GET_MORE (\d+) of \1 checks passed")


if __name__ == "__main__":
    unittest.main()
