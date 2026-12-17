# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""The web page's HTTP server (src/melodee/web/web_server.cpp), built for the host (Linux); the Get more
tab (src/melodee/web/schwung_routes.h) on it with a manager fed by the stand-in catalog and with a store fed by lists
signed here (tests/web_modules.cpp, linked with the objects make built, as tests/test_schwung_manager.py links its own);
and the page's bundle as tools/web_bundle.py makes it: the tab in every menu, its page's script its own file, nothing
fetched from the internet; and that script's decisions, run on its own HTML in QuickJS (the engine make builds for
Schwung's pages) by tests/page_script.cpp with a stand-in for the browser (tests/page_document.js, tests/modules_page.js
for Schwung's side, tests/plugin_list_page.js for Ellic Studio's); and the page itself (WebApp, by
tests/web_peer.cpp) answering only whom its rule lets ask."""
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
from test_store import ListHandler, find_openssl, make_key, store_lists  # noqa: E402

WEB_OBJECTS = OBJECTS + ["melodee/store/store.o", "melodee/store/list.o", "melodee/store/plugin_installer.o",
                         "melodee/web/schwung_routes.o", "melodee/web/web_server.o", "melodee/web/web_bundle.o",
                         "melodee/ui/font_data.o"]
QUICKJS = [f"quickjs/{n}.o" for n in ("quickjs", "dtoa", "libregexp", "libunicode", "cutils")]
PEER_OBJECTS = WEB_OBJECTS + ["melodee/web/web_app.o", "melodee/web/card_files.o", "melodee/web/mdns.o",
                              "melodee/net/page_access.o", "melodee/plugin/plugin_files.o"]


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
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.binary = Path(temp.name) / "web_modules"
        subprocess.run([os.environ.get("CXX", "g++"), *FLAGS, "-I" + str(ROOT / "core/src"), str(ROOT / "tests/web_modules.cpp"),
                        *[str(OBJ / o) for o in WEB_OBJECTS], "-ldl", "-pthread", "-o", str(cls.binary)], check=True)

    def passed(self, result):
        print(result.stdout.splitlines()[-1] if result.stdout else "", flush=True)
        self.assertEqual(result.returncode, 0, result.stdout[-2000:] + result.stderr[-6000:])
        self.assertRegex(result.stdout, r"web-modules: (\d+) of \1 checks passed")
        self.assertNotIn("not checked", result.stdout)

    def test_the_stores_routes(self):
        openssl = find_openssl()
        if not openssl:
            self.skipTest("no openssl with -rawin (OpenSSL 3): set MELODEE_OPENSSL")
        with tempfile.TemporaryDirectory() as temp:
            temp = Path(temp)
            archives, certificates, work, lists = temp / "archives", temp / "certificates", temp / "work", temp / "lists"
            for folder in (archives, certificates, work, lists):
                folder.mkdir()
            store_lists(openssl, make_key(openssl, certificates, "key"), lists, archives)
            server = CatalogServer(archives, certificates)
            for each in server.servers:
                each.RequestHandlerClass = ListHandler
            server.start()
            try:
                result = subprocess.run([str(self.binary), "--store", str(archives), str(work), str(lists), str(certificates / "key.pem")],
                                        capture_output=True, text=True, timeout=600,
                                        env={**os.environ, **server.environment(), "MELODEE_OPENSSL": openssl,
                                             "MELODEE_STORE_LIST": f"{server.secure}/files/plugins.json",
                                             "MELODEE_STORE_GITHUB": f"{server.secure}/zips"})
            finally:
                server.stop()
            self.passed(result)

    def test_routes(self):
        with tempfile.TemporaryDirectory() as temp:
            temp = Path(temp)
            archives, certificates, work = temp / "archives", temp / "certificates", temp / "work"
            for folder in (archives, certificates, work):
                folder.mkdir()
            make_archives(archives)
            server = CatalogServer(archives, certificates, page=True)
            server.start()
            try:
                result = subprocess.run([str(self.binary), str(archives), str(work)], capture_output=True, text=True, timeout=600,
                                        env={**os.environ, **server.environment()})
            finally:
                server.stop()
            self.passed(result)


@unittest.skipUnless(platform.system() == "Linux" and all((OBJ / o).is_file() for o in QUICKJS),
                     "needs make's QuickJS objects (Linux): no other JavaScript engine is used by the tests")
class ModulesScriptTests(unittest.TestCase):
    """The page's decisions, its script run as a browser would run it on its own HTML, the MPC's answers made up:
    the offline panel kept over a try that fails slowly, a poll redrawing only what changed (a focused link kept), the
    one link made from the catalog, a post made while a poll is out, the card away, the words, a file checked before it
    is sent. And on Ellic Studio's side: which side opens and is remembered, its groups and words, what its buttons post,
    the removal's question, an answer that comes for the side just left."""

    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.binary = Path(temp.name) / "page_script"
        subprocess.run([os.environ.get("CXX", "g++"), "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-isystem", str(ROOT / "build/deps/quickjs"), str(ROOT / "tests/page_script.cpp"),
                        *[str(OBJ / o) for o in QUICKJS], "-lm", "-o", str(cls.binary)], check=True)

    def decides(self, test, name, *before):
        result = subprocess.run([str(self.binary), "tests/page_document.js", *before, "src/melodee/web/static/modules.js", test],
                                cwd=ROOT, capture_output=True, text=True, timeout=120)
        print(result.stdout.splitlines()[-1] if result.stdout else "", flush=True)
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        self.assertRegex(result.stdout, name + r": \d+ checks, 0 failed", result.stdout[-4000:])
        self.assertNotIn("FAIL", result.stdout)

    def test_the_page_decides_as_it_should(self):
        self.decides("tests/modules_page.js", "modules page")

    def test_the_page_decides_as_it_should_for_the_plugin_list(self):
        self.decides("tests/plugin_list_page.js", "plug-in list page", "tests/page_keeps_nothing.js")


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
            self.assertEqual([n for _, n in names], ["Device", "Files", "Get more", "Quickstart", "Manual"], path)
            current = re.findall(r'<a href="([^"]+)" aria-current="page">', nav)
            self.assertEqual(current == ["/modules"], path == "/modules", path)
            self.assertEqual(nav.count('<a href="/modules">Get more</a>'), 0 if path == "/modules" else 1, path)

    def test_ellic_studio_comes_first(self):
        page = self.text("/modules")
        self.assertEqual(re.findall(r'data-source="([^"]+)" aria-pressed="([^"]+)">([^<]+)<', page),
                         [("ellic", "true", "Ellic Studio"), ("schwung", "false", "Schwung")])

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

    def test_only_the_jobs_words_are_read_out(self):
        # Not the bytes counted each second: the job's words alone, as they change.
        page = self.text("/modules")
        job = re.search(r'<section class="job".*?</section>', page, re.S).group(0)
        self.assertEqual(re.findall(r"<[^>]*\baria-live=[^>]*>", job), ['<span class="job-words" id="job-words" aria-live="polite">'])
        self.assertNotIn("aria-live", re.search(r'<section class="job"[^>]*>', job).group(0))

    def test_reasons_wrap_and_quiet_words_can_be_read(self):
        css = self.text("/app.css")

        def rule(selector):
            found = re.findall(r"(?:^|[}\n])\s*" + re.escape(selector) + r"\s*\{([^}]*)\}", css)
            self.assertEqual(len(found), 1, selector)
            return found[0]

        # The Files page's lanes keep their reason on one line; a module's (why it can't be installed or removed) is
        # said whole, wrapping, by a rule that outranks that one.
        self.assertIn("white-space: nowrap", rule(".lanes .why"))
        self.assertIn("white-space: normal", rule(".lanes .mod .why"))
        # Words in --dim are about 2.4:1 on the page's grounds: these are read, so 4.5:1 at least on the lightest one.
        tokens = dict(re.findall(r"--([\w-]+):\s*(#[0-9A-Fa-f]{6})", css))

        def luminance(colour):
            channel = [int(colour[i:i + 2], 16) / 255 for i in (1, 3, 5)]
            linear = [c / 12.92 if c <= 0.03928 else ((c + 0.055) / 1.055) ** 2.4 for c in channel]
            return 0.2126 * linear[0] + 0.7152 * linear[1] + 0.0722 * linear[2]

        for selector in (".mod-more dt", ".group-count", ".search input::placeholder"):
            colour = re.search(r"(?<![-\w])color:\s*var\(--([\w-]+)\)", rule(selector)).group(1)
            ratio = (luminance(tokens[colour]) + 0.05) / (luminance(tokens["raised"]) + 0.05)
            self.assertGreaterEqual(ratio, 4.5, f"{selector}: --{colour}")

    def test_the_app_wires_the_tab_only_where_modules_live_on_the_card(self):
        app = (ROOT / "src/melodee/web/web_app.cpp").read_text()
        handle = app[app.index("Reply WebApp::handle("):]
        handle = handle[:handle.index("\n}\n")]
        self.assertLess(handle.index("modules_request("), handle.index('request.path == "/status"'))
        # The plug-in list's requests beside Schwung's, behind the same refusals: who asks, then the PIN, then these.
        for guard in ("const Asker asker = rule", "ask_pin(request, body, reply)"):
            self.assertLess(handle.index(guard), handle.index("modules_request("))
        self.assertLess(handle.index("modules_request("), handle.index("store_request("))
        self.assertLess(handle.index("store_request("), handle.index('request.path == "/status"'))
        self.assertIn("bundled_reply(file, manager.load() != nullptr)", handle)
        melodee = (ROOT / "src/melodee/melodee_app.cpp").read_text()
        service = melodee[melodee.index("void MelodeeApp::modules_service("):]
        service = service[:service.index("\n}\n")]
        started = service[service.index("schwung::device().on_card"):service.index("modules.start()")]
        self.assertIn("web.use_manager(&modules)", started)
        self.assertIn("web.use_store(&plugin_store)", started)
        self.assertEqual(melodee.count("use_manager("), 1)


class PeerTests(unittest.TestCase):
    """With the computer's shared internet (net/usb_lease.h) the MPC has an address in a network others share too: the
    page answers the computer joined by the cable alone. What may ask is the lease's (UsbLease::may_ask(), whose
    answers tests/test_usb_lease.py checks as the lease changes); here, the page itself (tests/web_peer.cpp, WebApp
    linked as make built it) given a rule, and that the app gives it the rule before the page opens."""

    @unittest.skipUnless(runnable() and all((OBJ / o).is_file() for o in PEER_OBJECTS), "needs make's aarch64 objects")
    def test_the_page_answers_the_joined_computer_alone(self):
        with tempfile.TemporaryDirectory() as temp:
            temp = Path(temp)
            binary, card = temp / "web_peer", temp / "card"
            card.mkdir()
            subprocess.run([os.environ.get("CXX", "g++"), *FLAGS, "-I" + str(ROOT / "core/src"), str(ROOT / "tests/web_peer.cpp"),
                            *[str(OBJ / o) for o in PEER_OBJECTS], "-ldl", "-pthread", "-o", str(binary)], check=True)
            result = subprocess.run([str(binary), str(card)], capture_output=True, text=True, timeout=120)
            if result.returncode == 77:
                self.skipTest(result.stdout.strip())
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertRegex(result.stdout, r"web-peer: (\d+) of \1 checks passed")

    def test_the_rule_is_given_before_the_page_opens(self):
        # Whatever an earlier run left on the interface (a lease's address, until the lease's first look takes it
        # away) never finds the page open to all.
        melodee = (ROOT / "src/melodee/melodee_app.cpp").read_text()
        def body(head):
            text = melodee[melodee.index(head):]
            return text[:text.index("\n}\n")]
        lease = body("melodee::net::UsbLease* MelodeeApp::usb_lease()")
        self.assertLess(lease.index("web.only_from("), lease.index("lease->start()"))
        self.assertLess(lease.index("may_ask("), lease.index("web.only_from(who)"))
        # A network's devices give the PIN, on the page and on Screen Mirror: both told before the page opens, by the
        # one rule.
        for given in ("web.use_access(&page_access)", "set_mirror_access("):
            self.assertLess(lease.index(given), lease.index("lease->start()"))
        self.assertLess(lease.index("asker_for("), lease.index("web.only_from(who)"))
        self.assertIn("page_access.known(", lease[lease.index("set_mirror_access("):lease.index("lease->start()")])
        self.assertIn("set_mirror_access({})", body("MelodeeApp::~MelodeeApp()"))
        web = body("void MelodeeApp::web_service(")
        self.assertLess(web.index("usb_lease()"), web.index("web.start("))
        self.assertIn("usb_lease()", body("void MelodeeApp::modules_service("))
        self.assertEqual(melodee.count("only_from("), 1)

if __name__ == "__main__":
    unittest.main()
