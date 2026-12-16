# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""The web page's HTTP server (src/melodee/web/web_server.cpp), built for the host (Linux); the Modules tab
(src/melodee/web/schwung_routes.h) on it with a manager fed by the stand-in catalog (tests/web_modules.cpp, linked with
the objects make built, as tests/test_schwung_manager.py links its own); and the page's bundle as tools/web_bundle.py
makes it: the tab in every menu, the Modules page's script its own file, nothing fetched from the internet."""
import os
from pathlib import Path
import platform
import re
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
sys.path.insert(0, str(ROOT / "tests/schwung"))
from sources import source  # noqa: E402
from catalog_server import CatalogServer  # noqa: E402
from test_schwung_manager import FLAGS, OBJ, OBJECTS, make_archives  # noqa: E402

WEB_OBJECTS = OBJECTS + ["melodee/web/schwung_routes.o", "melodee/web/web_server.o", "melodee/web/web_bundle.o",
                         "melodee/ui/font_data.o"]


@unittest.skipUnless(sys.platform.startswith("linux"), "the server uses Linux socket calls")
class WebServerTests(unittest.TestCase):
    def test_refusals_and_bodies(self):
        with tempfile.TemporaryDirectory() as temp:
            binary = Path(temp) / "web_server"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread",
                            "-I" + str(ROOT / "src"), "-I" + str(ROOT / "core/src"), str(ROOT / "tests/web_server.cpp"),
                            source("src/melodee/web/web_server.cpp"), source("src/melodee/web/mdns.cpp"), source("src/melodee/web/card_files.cpp"),
                            "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("web server ok", result.stdout)


def runnable():
    return platform.system() == "Linux" and platform.machine() == "aarch64" and all((OBJ / o).is_file() for o in WEB_OBJECTS)


@unittest.skipUnless(runnable(), "needs make's aarch64 objects")
class ModulesTabTests(unittest.TestCase):
    def test_routes(self):
        with tempfile.TemporaryDirectory() as temp:
            temp = Path(temp)
            binary = temp / "web_modules"
            subprocess.run([os.environ.get("CXX", "g++"), *FLAGS, "-I" + str(ROOT / "core/src"), str(ROOT / "tests/web_modules.cpp"),
                            *[str(OBJ / o) for o in WEB_OBJECTS], "-ldl", "-pthread", "-o", str(binary)], check=True)
            archives, certificates, work = temp / "archives", temp / "certificates", temp / "work"
            for folder in (archives, certificates, work):
                folder.mkdir()
            make_archives(archives)
            server = CatalogServer(archives, certificates, page=True)
            server.start()
            try:
                result = subprocess.run([str(binary), str(archives), str(work)], capture_output=True, text=True, timeout=600,
                                        env={**os.environ, **server.environment()})
            finally:
                server.stop()
            print(result.stdout.splitlines()[-1] if result.stdout else "", flush=True)
            self.assertEqual(result.returncode, 0, result.stdout[-2000:] + result.stderr[-6000:])
            self.assertRegex(result.stdout, r"web-modules: (\d+) of \1 checks passed")
            self.assertNotIn("not checked", result.stdout)


def bundle():
    """The page's files as tools/web_bundle.py makes them: {path: (type, bytes)}."""
    with tempfile.TemporaryDirectory() as temp:
        out = Path(temp) / "bundle.bin"
        subprocess.run([sys.executable, str(ROOT / "tools/web_bundle.py"), str(out)], check=True, capture_output=True)
        data = out.read_bytes()
    assert data[:4] == b"MLWB"
    files, at = {}, 4
    while at < len(data):
        parts = []
        for _ in range(3):
            size = struct.unpack_from("<I", data, at)[0]
            parts.append(data[at + 4:at + 4 + size])
            at += 4 + size
        files[parts[0].decode()] = (parts[1].decode(), parts[2])
    return files


class ModulesPageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.files = bundle()

    def text(self, path):
        return self.files[path][1].decode()

    def test_every_menu_has_the_tab(self):
        # The server takes it out where there is no manager (melodee-move: web_modules.cpp checks it); here it is in
        # every page's menu, after Files, as the one link to the page.
        pages = [p for p, (kind, _) in self.files.items() if kind.startswith("text/html")]
        self.assertIn("/modules", pages)
        for path in pages:
            nav = re.search(r'<nav class="tabs".*?</nav>', self.text(path), re.S).group(0)
            names = re.findall(r'<a href="([^"]+)"[^>]*>([^<]+)</a>', nav)
            self.assertEqual([n for _, n in names], ["Device", "Files", "Modules", "Quickstart", "Manual"], path)
            current = re.findall(r'<a href="([^"]+)" aria-current="page">', nav)
            self.assertEqual(current == ["/modules"], path == "/modules", path)
            self.assertEqual(nav.count('<a href="/modules">Modules</a>'), 0 if path == "/modules" else 1, path)

    def test_the_page_runs_no_inline_script_and_fetches_nothing_outside(self):
        page = self.text("/modules")
        # Its own policy (the server sends none): scripts and everything else from the MPC alone.
        policy = re.search(r'<meta http-equiv="Content-Security-Policy" content="([^"]+)">', page)
        self.assertIsNotNone(policy)
        rules = dict((r.split()[0], r.split()[1:]) for r in policy.group(1).split(";") if r.strip())
        self.assertEqual(rules["default-src"], ["'self'"])
        self.assertEqual(rules["script-src"], ["'self'"])
        self.assertIn(page.index(policy.group(0)), range(page.index("<head>"), page.index("</head>")))
        for tag in re.findall(r"<script\b[^>]*>", page):
            self.assertRegex(tag, r'src="/[^"]+"')
        self.assertEqual(re.findall(r"<script\b[^>]*>([^<]+)</script>", page), [])
        self.assertIn('<script src="/modules.js" defer></script>', page)
        self.assertIsNone(re.search(r"\son[a-z]+\s*=", page))
        # Offline: no font, script, style or image from anywhere but the MPC (the scripts' own addresses below); the one
        # address written in the page is the MPC's own, for after internet sharing is turned on.
        for attribute, address in re.findall(r"""\b(src|href|action)\s*=\s*["']?((?:https?:)?//[^"'\s>]*)""", page):
            self.assertEqual((attribute, address), ("href", "http://melodee.local/modules"))
        css = self.text("/app.css")
        self.assertIsNone(re.search(r"url\(\s*['\"]?(https?:)?//", css))
        self.assertNotIn("@import", css)
        self.assertIsNone(re.search(r"https?://", self.text("/app.js")))

    def test_the_script_puts_catalog_text_in_as_text(self):
        script = self.text("/modules.js")
        for unsafe in ("innerHTML", "outerHTML", "insertAdjacentHTML", "document.write", "eval(", "new Function", "setAttribute(\"on",
                       "srcdoc"):
            self.assertNotIn(unsafe, script)
        # The only address it names: a module's repository on GitHub, opened apart from the page.
        self.assertEqual(set(re.findall(r"https?://[^\s\"'`]*", script)), {"https://github.com/"})
        self.assertIn('"noopener noreferrer"', script)
        self.assertIn('"_blank"', script)

    def test_the_app_wires_the_tab_only_where_modules_live_on_the_card(self):
        app = (ROOT / "src/melodee/web/web_app.cpp").read_text()
        handle = app[app.index("Reply WebApp::handle("):]
        handle = handle[:handle.index("\n}\n")]
        self.assertLess(handle.index("modules_request("), handle.index('request.path == "/status"'))
        self.assertIn("bundled_reply(file, manager.load() != nullptr)", handle)
        melodee = (ROOT / "src/melodee/melodee_app.cpp").read_text()
        service = melodee[melodee.index("void MelodeeApp::modules_service("):]
        service = service[:service.index("\n}\n")]
        started = service[service.index("schwung::device().on_card"):service.index("modules.start()")]
        self.assertIn("web.use_manager(&modules)", started)
        self.assertEqual(melodee.count("use_manager("), 1)


class PeerTests(unittest.TestCase):
    """With the computer's shared internet (net/usb_lease.h) the MPC has an address in a network others share too: the
    page answers the computer joined by the cable alone. What may ask is the lease's (UsbLease::may_ask(), whose
    answers tests/test_usb_lease.py checks as the lease changes); here, that the page refuses the rest before anything
    else and that the app gives it the rule before the lease can add an address."""

    def test_the_page_answers_the_joined_computer_alone(self):
        app = (ROOT / "src/melodee/web/web_app.cpp").read_text()
        handle = app[app.index("Reply WebApp::handle("):]
        handle = handle[:handle.index("\n}\n")]
        first = handle.index("request.peer")
        self.assertLess(first, handle.index("modules_request("))  # before any route, page or upload body
        self.assertIn("403", handle[:handle.index("modules_request(")])
        melodee = (ROOT / "src/melodee/melodee_app.cpp").read_text()
        service = melodee[melodee.index("void MelodeeApp::modules_service("):]
        service = service[:service.index("\n}\n")]
        shared = service[service.index("schwung::device().shared_internet"):]
        self.assertLess(shared.index("web.only_from("), shared.index("lease->start()"))
        self.assertIn("may_ask(", shared[shared.index("web.only_from("):shared.index("lease->start()")])
        self.assertEqual(melodee.count("only_from("), 1)


if __name__ == "__main__":
    unittest.main()
