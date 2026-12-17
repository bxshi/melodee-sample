# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""A stand-in for Schwung's catalog and GitHub, for the manager's tests (tests/test_schwung_manager.py runs
tests/schwung/manager_tests.cpp against it). Three servers on 127.0.0.1, one set of pages:

    plain   http, the address the tests give the manager through the environment (catalog, metadata, raw, github),
            the only one plain http is taken from (MELODEE_NET_PLAIN)
    secure  https, its certificate signed by a CA of the test's own (MELODEE_NET_CA): where releases redirect to
    wrong   https, a self-signed certificate no one trusts

and a fourth that takes a connection and closes it as the TLS handshake begins (a network that drops it).

Pages:

    /catalog/module-catalog.json, /catalog/release-metadata.json   a catalog of six modules made for the tests
    /raw/<owner>/<repo>/<branch>/release.json                       a repository's release.json, or 404 where it has none
    /github/<owner>/<repo>/releases/latest/download/<asset>         a redirect to the asset's archive on `secure`
    /github/astral-sh/python-build-standalone/releases/download/<tag>/<file>
                                                                    the Python release (python.h): a redirect to the
                                                                    archives' file of that name, else their python.tar.gz,
                                                                    on `secure` (the control's python=: good, other,
                                                                    cut, slow)
    /files/<archive>                                                an archive the test made, whole
    /cut/<archive>                                                  its length said, half of it sent, the connection cut
    /slow/<archive>                                                 sent 16 KB at a time, 20 times a second
    /unsized/<archive>                                              the same, its length not said
    /pause/<archive>                                                its length said, half of it sent, then nothing
    /stall                                                          nothing ever sent
    /big                                                            says 20 MB, sends zeros
    /status/<code>                                                  that status, no body
    /redirect?to=<url>                                              a redirect there

and the test's own: /count?path=<path> (how often it was asked), /log (each page asked, in order, as "<server>
<path>"), /agents (each User-Agent seen), /headers (each header's name seen), /control?<module>=<release> (what
release.json says of a module: good, cut, slow, unsized, pause, http; webstream=: its version, 1 or 2), /clear (the log emptied). Nothing here reaches the internet.

With `page` (the web page's tests, tests/test_web_server.py), the catalog also holds Schwung's own cut to eleven
(tests/schwung/catalog/, its taxonomy and release dates too, none installable here) and modules whose text is HTML, as
a hostile catalog could send."""
import http.server
import json
import socket
import ssl
import subprocess
import threading
import time
from pathlib import Path
from urllib.parse import parse_qs, unquote, urlsplit

# Archives the asset names lead to (the test's make_archives()).
ASSETS = {"fake-module.tar.gz": "good-2.tar.gz", "pair-module.tar.gz": "two.tar.gz", "flat-module.tar.gz": "flat.tar.gz"}
OWN_PAGES = ("/count", "/agents", "/headers", "/control", "/clear", "/log")


ROOT = Path(__file__).resolve().parent


def catalog(page=False):
    def module(id, kind, repo, asset, **more):
        entry = {"id": id, "name": id.title(), "description": f"The {id} stand-in", "author": "tests",
                 "component_type": kind, "subcategory": "test", "github_repo": repo, "default_branch": "main",
                 "asset_name": asset, "min_host_version": "0.3.0", "tags": ["test"]}
        entry.update(more)
        return entry
    out = {
        "catalog_version": 2,
        "taxonomy": {"categories": [{"id": "test", "label": "Test"}]},
        "modules": [
            module("fake", "sound_generator", "test/fake", "fake-module.tar.gz"),
            module("one", "audio_fx", "test/pair", "pair-module.tar.gz"),
            module("two", "midi_fx", "test/pair", "pair-module.tar.gz", requires_modules=["one"]),
            module("flat", "audio_fx", "test/flat", "flat-module.tar.gz"),
            module("samplerobot", "tool", "test/robot", "robot-module.tar.gz"),
            module("future", "audio_fx", "test/future", "future-module.tar.gz", min_host_version="9.0.0"),
            module("webstream", "sound_generator", "test/webstream", "webstream-module.tar.gz"),  # comes with Python
        ],
    }
    if page:
        schwung = json.loads((ROOT / "catalog/module-catalog.json").read_text())
        out["taxonomy"] = schwung["taxonomy"]
        own = {m["id"] for m in out["modules"]}
        out["modules"] += [m for m in schwung["modules"] if m["id"] not in own]
        out["modules"].append(module("hostile", "audio_fx", "test/hostile", "hostile-module.tar.gz",
                                     name=HOSTILE_NAME, description=HOSTILE_TEXT, author=HOSTILE_TEXT,
                                     subcategory=HOSTILE_WORD, tags=[HOSTILE_WORD], requires=HOSTILE_TEXT))
    return out


# A module's name and other text as HTML that runs where a page puts it in as HTML (tests/web_modules.cpp).
HOSTILE_NAME = "<img src=x onerror=alert(1)>"
HOSTILE_TEXT = '<script>alert("text")</script><b onmouseover=alert(2)>bold</b>'
HOSTILE_WORD = "<svg onload=alert(3)>"  # a subcategory or a tag: 64 bytes at the most


def metadata(page=False):
    def dated(*releases):
        return {"version": "v" + releases[-1][0],
                "releases": [{"tag": "v" + v, "published_at": at, "prerelease": False} for v, at in releases]}
    out = {"fake": dated(("1.0.0", "2026-01-10T10:00:00Z"), ("2.0.0", "2026-06-01T10:00:00Z")),
           "one": dated(("1.0.0", "2026-02-01T10:00:00Z")), "two": dated(("2.0.0", "2026-02-01T10:00:00Z"))}
    if page:
        schwung = json.loads((ROOT / "catalog/release-metadata.json").read_text())
        out.update({k: v for k, v in schwung.items() if k not in out})
    return out


class Handler(http.server.BaseHTTPRequestHandler):
    server_version = "stand-in"
    sys_version = ""

    def log_message(self, *args):
        pass

    def setup(self):
        if isinstance(self.request, ssl.SSLSocket):  # the handshake here, on the request's own thread
            self.request.do_handshake()
        super().setup()

    def do_GET(self):
        site = self.server.site
        parts = urlsplit(self.path)
        path, query = parts.path, parse_qs(parts.query)
        if not path.startswith(OWN_PAGES):
            with site.lock:
                site.log.append({"path": path, "server": self.server.name,
                                 "headers": {k.lower(): v for k, v in self.headers.items()}})
        try:
            self.answer(site, path, query)
        except (BrokenPipeError, ConnectionResetError, ssl.SSLError, OSError):
            pass  # the client let go: what a cut or a stop does

    def send(self, code, body=b"", kind="application/octet-stream", length=None):
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body) if length is None else length))
        self.end_headers()
        self.wfile.write(body)

    def answer(self, site, path, query):
        if path == "/count":
            with site.lock:
                n = sum(1 for r in site.log if r["path"] == query.get("path", [""])[0])
            return self.send(200, str(n).encode(), "text/plain")
        if path in ("/agents", "/headers"):
            with site.lock:
                seen = sorted({r["headers"].get("user-agent", "") for r in site.log} if path == "/agents"
                              else {h for r in site.log for h in r["headers"]})
            return self.send(200, "\n".join(seen).encode(), "text/plain")
        if path == "/log":
            with site.lock:
                return self.send(200, json.dumps([r["server"] + " " + r["path"] for r in site.log]).encode(), "application/json")
        if path == "/control":
            with site.lock:
                site.control.update({k: v[0] for k, v in query.items()})
            return self.send(200, b"ok", "text/plain")
        if path == "/clear":
            with site.lock:
                site.log.clear()
            return self.send(200, b"ok", "text/plain")
        if path == "/catalog/module-catalog.json":
            return self.send(200, json.dumps(site.catalog()).encode(), "application/json")
        if path == "/catalog/release-metadata.json":
            return self.send(200, json.dumps(site.metadata()).encode(), "application/json")
        if path.startswith("/raw/") and path.endswith("/release.json"):
            release = site.release(path[len("/raw/"):-len("/release.json")])
            return self.send(200, json.dumps(release).encode(), "application/json") if release else self.send(404)
        if path.startswith("/github/") and "/releases/latest/download/" in path:
            archive = site.asset(path[len("/github/"):].split("/releases/", 1)[0], path.rsplit("/", 1)[1])
            if not archive:
                return self.send(404)
            self.send_response(302)
            self.send_header("Location", f"{site.secure}/files/{archive}")
            self.send_header("Content-Length", "0")
            return self.end_headers()
        if path.startswith("/github/astral-sh/python-build-standalone/releases/download/"):
            file = site.python(unquote(path.rsplit("/", 1)[1]))
            if not file:
                return self.send(404)
            self.send_response(302)
            self.send_header("Location", file if file.startswith("http") else f"{site.secure}/{file}")
            self.send_header("Content-Length", "0")
            return self.end_headers()
        if path == "/redirect":
            self.send_response(302)
            self.send_header("Location", query.get("to", [""])[0])
            self.send_header("Content-Length", "0")
            return self.end_headers()
        if path.startswith("/status/"):
            return self.send(int(path.rsplit("/", 1)[1]))
        if path == "/stall":
            site.stopping.wait(60)
            return
        if path == "/big":
            self.send(200, b"", length=20 << 20)
            for _ in range(20 << 4):
                self.wfile.write(bytes(64 << 10))
            return
        for kind in ("/files/", "/cut/", "/slow/", "/unsized/", "/pause/"):
            if path.startswith(kind):
                file = site.archives / path[len(kind):]
                if "/" in path[len(kind):] or not file.is_file():
                    return self.send(404)
                data = file.read_bytes()
                if kind == "/files/":
                    return self.send(200, data)
                if kind == "/unsized/":  # HTTP/1.0: the end of the connection ends it
                    self.send_response(200)
                    self.send_header("Content-Type", "application/octet-stream")
                    self.end_headers()
                else:
                    self.send(200, b"", length=len(data))
                if kind in ("/cut/", "/pause/"):
                    self.wfile.write(data[:len(data) // 2])
                    self.wfile.flush()
                    if kind == "/pause/":
                        site.stopping.wait(60)
                        return
                    self.connection.shutdown(socket.SHUT_RDWR)
                    return
                for at in range(0, len(data), 16 << 10):
                    if site.stopping.is_set():
                        return
                    self.wfile.write(data[at:at + (16 << 10)])
                    self.wfile.flush()
                    time.sleep(0.05)
                return
        self.send(404)


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, site, name, context=None):
        super().__init__(("127.0.0.1", 0), Handler)
        self.site, self.name, self.context = site, name, context

    def get_request(self):
        connection, address = super().get_request()
        if self.context:  # the handshake on the request's own thread, so one that fails stops no other
            connection = self.context.wrap_socket(connection, server_side=True, do_handshake_on_connect=False)
        return connection, address

    def handle_error(self, request, address):
        pass  # a handshake refused (the wrong certificate's test), a client that let go

    def base(self):
        return f"{'https' if self.context else 'http'}://127.0.0.1:{self.server_address[1]}"


class Dropper(threading.Thread):
    """Takes each connection, reads what comes first (a TLS client hello), and closes it."""

    def __init__(self):
        super().__init__(daemon=True)
        self.socket = socket.create_server(("127.0.0.1", 0))
        self.socket.settimeout(0.2)
        self.stopping = threading.Event()

    def base(self):
        return f"https://127.0.0.1:{self.socket.getsockname()[1]}"

    def run(self):
        while not self.stopping.is_set():
            try:
                connection, _ = self.socket.accept()
            except (socket.timeout, OSError):
                continue
            with connection:
                try:
                    connection.settimeout(2)
                    connection.recv(4096)
                except OSError:
                    pass

    def stop(self):
        self.stopping.set()
        self.join()
        self.socket.close()


def certificates(folder):
    """A CA, a certificate for 127.0.0.1 it signed, and a self-signed one; (ca, signed, self) as (cert, key) paths."""
    def run(*args):
        subprocess.run(["openssl", *args], check=True, capture_output=True)
    f = lambda name: str(folder / name)
    run("req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", f("ca.key"), "-out", f("ca.pem"), "-days", "2",
        "-subj", "/CN=Melodee test CA")
    run("req", "-newkey", "rsa:2048", "-nodes", "-keyout", f("server.key"), "-out", f("server.csr"),
        "-subj", "/CN=127.0.0.1")
    (folder / "server.ext").write_text("subjectAltName=IP:127.0.0.1,DNS:localhost\nbasicConstraints=CA:FALSE\n")
    run("x509", "-req", "-in", f("server.csr"), "-CA", f("ca.pem"), "-CAkey", f("ca.key"), "-CAcreateserial",
        "-out", f("server.pem"), "-days", "2", "-extfile", f("server.ext"))
    run("req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", f("self.key"), "-out", f("self.pem"), "-days", "2",
        "-subj", "/CN=127.0.0.1", "-addext", "subjectAltName=IP:127.0.0.1")
    return folder / "ca.pem", (folder / "server.pem", folder / "server.key"), (folder / "self.pem", folder / "self.key")


class CatalogServer:
    """The three servers over `archives` (the test's archives), certificates made in `folder`; with `page`, the web
    page's catalog."""

    def __init__(self, archives, folder, page=False):
        self.archives = Path(archives)
        self.page = page
        self.lock = threading.Lock()
        self.log = []
        self.control = {}
        self.stopping = threading.Event()
        self.ca, signed, own = certificates(Path(folder))
        contexts = []
        for cert, key in (signed, own):
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(str(cert), str(key))
            contexts.append(context)
        self.servers = [Server(self, "plain"), Server(self, "secure", contexts[0]), Server(self, "wrong", contexts[1])]
        self.plain, self.secure, self.wrong = (s.base() for s in self.servers)
        self.threads = [threading.Thread(target=s.serve_forever, daemon=True) for s in self.servers]
        self.dropper = Dropper()
        self.dead = "http://127.0.0.1:9"  # nothing answers there

    # What the pages serve; tools/schwung_check.py serves Schwung's real catalog and modules in their place.
    def catalog(self):
        return catalog(self.page)

    def metadata(self):
        return metadata(self.page)

    def asset(self, repository, name):
        """The archive a repository's (owner/repo) latest release asset `name` leads to; None: none."""
        return ASSETS.get(name)

    def release(self, repository):
        """release.json of `repository` (owner/repo/branch) as the control says; None: there is none."""
        with self.lock:
            fake = self.control.get("fake", "good")
        if repository == "test/fake/main":
            url = {"good": f"{self.plain}/files/good-2.tar.gz", "cut": f"{self.plain}/cut/good-2.tar.gz",
                   "slow": f"{self.plain}/slow/slow.tar.gz", "unsized": f"{self.plain}/unsized/slow.tar.gz",
                   "pause": f"{self.plain}/pause/good-2.tar.gz",
                   "http": f"http://localhost:{self.servers[0].server_address[1]}/files/good-2.tar.gz"}[fake]
            return {"version": "3.0.0" if fake in ("slow", "unsized") else "2.0.0", "download_url": url}
        if repository == "test/webstream/main":
            with self.lock:
                version = self.control.get("webstream", "1")
            return {"version": {"1": "0.5.1", "2": "0.6.0"}[version],
                    "download_url": f"{self.plain}/files/webstream-{version}.tar.gz"}
        if repository == "test/pair/main":  # the multi-module shape: one repository, two catalog entries
            return {"modules": {"one": {"version": "1.0.0", "download_url": f"{self.plain}/files/one.tar.gz"},
                                "two": {"version": "2.0.0", "download_url": f"{self.plain}/files/two-only.tar.gz"}}}
        return None

    def python(self, name):
        """Where the Python release `name` leads (a path on `secure`, or an address), as the control says; None: none."""
        if not name.startswith("cpython-3.13.18+20261215-aarch64"):
            return None
        with self.lock:
            kind = self.control.get("python", "good")
        if kind == "good" and (self.archives / name).is_file():  # the release itself (tools/schwung_check.py)
            return f"files/{name}"
        return {"good": "files/python.tar.gz", "other": "files/python-other.tar.gz", "cut": "cut/python.tar.gz",
                "slow": "slow/python.tar.gz"}[kind]

    def environment(self):
        """What the manager's tests are given: Schwung's addresses here, the CA, plain http from here and from the
        address nothing answers at, the servers."""
        return {"MELODEE_SCHWUNG_CATALOG": f"{self.plain}/catalog/module-catalog.json",
                "MELODEE_SCHWUNG_METADATA": f"{self.plain}/catalog/release-metadata.json",
                "MELODEE_SCHWUNG_RAW": f"{self.plain}/raw", "MELODEE_SCHWUNG_GITHUB": f"{self.plain}/github",
                "MELODEE_NET_CA": str(self.ca), "MELODEE_NET_PLAIN": f"{self.plain},{self.dead}",
                "MELODEE_TEST_PLAIN": self.plain, "MELODEE_TEST_SECURE": self.secure, "MELODEE_TEST_WRONG": self.wrong,
                "MELODEE_TEST_DEAD": self.dead, "MELODEE_TEST_HANDSHAKE": self.dropper.base()}

    def start(self):
        for t in self.threads:
            t.start()
        self.dropper.start()

    def stop(self):
        self.stopping.set()
        self.dropper.stop()
        for s in self.servers:
            s.shutdown()
            s.server_close()
