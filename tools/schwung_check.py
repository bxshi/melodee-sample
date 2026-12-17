#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Schwung's real modules from the catalog, each installed, opened, played and removed in the build image as Melodee
does it on the MPC, with a table of what came of it.

    python3 tools/schwung_check.py (--ids a,b | --test-set | --all) [--archives DIR] [--catalog FILE] [--out DIR]
                                   [--work DIR] [--limit SECONDS]

Modules come from a folder of archives named <id>-<version>.tar.gz (--archives; build/schwung-survey/archives, the
survey's, by default; Webstream's Python release file beside them, python.h, which the manager fetches with it), served by the stand-in catalog (tests/schwung/catalog_server.py) as Schwung's catalog
(--catalog: Schwung's module-catalog.json, the survey's copy by default), each module's release.json naming its archive
there. Each module runs in a container of its own (melodee-builder, --rm), which models the MPC as far as modules go:
/data a mount of its own holding UserData, the card a mount under /media (noexec, nosymfollow where the kernel has it),
/run, /tmp and /var/tmp in RAM. In it tools/schwung_check.cpp, built from make's objects, installs the module through
Melodee's manager, opens it as Melodee does (the MPC's device, /data/UserData shown to it alone, the plug-in kind's
open), plays it in real time (a synth a chord, an effect a tone, a MIDI effect notes with the transport), walks its
pages (with the encoder, then by the MPC's controls alone: Plus over the knob sets and pages, the push and B1 back up,
none for a module that uses the internet), closes it, and removes it through the manager; the container's shell lists what it started and left running,
and the names it made outside its own folder. A time limit (--limit) ends a module that hangs; one module's fault
never ends the run.

Modules are untrusted native code: the repository and the archives are mounted read only, nothing else of this
machine; the container has no network, but for the modules that use the internet (NETWORK below), whose container
reaches the internet but no private or link-local address (the routes there refused) and nothing on this machine's
own network. The helper gives up mounting and the network's settings before a module runs.

Results go to --out (build/schwung-check): results.json (each module's, merged with earlier runs) and table.md; the
helper and each module's whole output to --work (build/schwung-check/work), which may be deleted afterwards.
Needs make's aarch64 objects (make -j8 in melodee-builder) and Docker with melodee-builder.

For a module that hangs or times out, two settings help look: SCHWUNG_SAMPLE=<program name> logs where each of the
module's programs of that name waits, every 3 seconds (its command, input and output counts, stack, open files), and
SCHWUNG_CPUS=<cpus> (Docker's --cpuset-cpus) runs the container on fewer cores, nearer the MPC's."""
import argparse
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
SURVEY = ROOT / "build/schwung-survey"
IMAGE = "melodee-builder"
FOLDERS = {"sound_generator": "sound_generators", "audio_fx": "audio_fx", "midi_fx": "midi_fx"}
# Modules that use the internet or the network (the survey: programs that stream, addresses they reach): their
# container reaches the internet, nothing private. Helm's and Vial's libraries hold JUCE's socket code but no address:
# run without. On the MPC each needs the computer's internet shared over the cable (melodee/net/usb_lease.h).
NETWORK = {"airplay", "radiogarden", "streamrtsp", "webstream"}
# What one of them needs that the check gives none of: it is not driven there.
INTERNET = {
    "airplay": "waits for an AirPlay sender: none sent",
    "streamrtsp": "waits for a phone's RTSP stream on the MPC's own network: none sent, nothing scanned",
    "webstream": "its own Python, installed with it (the Python release file among the archives, else not installed); "
                 "Crate Dig needs the user's Discogs token: none given; a search an earlier one (seeded), none typed",
}
# Modules that play the user's samples or the MPC's input, which the catalog's "requires" does not name: silent here,
# none being given (and none looked for).
OWN = {
    "belt-in": "the MPC's input (mic or line): a synth is given none here",
    "vocoder": "the MPC's input (mic or line) as its voice, over the sound through it: none given here",
    "work-in": "the MPC's input (mic or line): a synth is given none here",
    "smack-in": "the MPC's input (mic or line): a synth is given none here",
    "concat": "the user's samples (UserLibrary)",
    "dr32": "the user's kits or samples (UserLibrary; Move's own kits are not on the MPC)",
    "flukedrums": "the user's samples (UserLibrary)",
    "granny": "a sample file the user picks (UserLibrary)",
    "mrdrums": "a sample the user picks for each pad (UserLibrary)",
}
# Modules driven through their pages after the walk, as a person would (the helper's drive()): Radio Garden's [Random]
# station; Webstream's first earlier search (archive.org's: no text to type, no account), then its first result.
# What a person would have on the card before (Schwung's folder there): Webstream's earlier searches, so that a
# search is reached without typing.
SEEDS = {
    "webstream": ("config/webstream_search_history.json",
                  '[{"provider": "archive", "query": "amen break"}, {"provider": "youtube", "query": "amen break"}]'),
}
DRIVES = {
    "radiogarden": "push,push,push,wait:25000",
    "webstream": "push,push,wheel:2,push,push,wait:15000,wheel:4,push,wait:40000",
}
FIRST = ["braids", "303", "cloudseed", "dexed"]


# ---------------------------------------------------------------- in the container

def build(out):
    """The helper, linked with make's objects as tests/test_schwung_host.py links its tests, and the manager's."""
    sys.path.insert(0, str(ROOT / "tests"))
    import test_schwung_host as host
    manager = [f"melodee/schwung/{n}.o" for n in ("catalog", "archive", "installer", "manager", "python")] \
        + ["melodee/net/https.o", "melodee/shell/update.o", "schwung_pack.o"]
    objects = [str(host.OBJ / o) for o in host.OBJECTS + manager + host.GRAPHICS]
    missing = [o for o in objects if not Path(o).is_file()]
    if missing:
        sys.exit(f"no {missing[0]}: run make -j8 in {IMAGE} first")
    libraries = subprocess.run(["pkg-config", "--libs", "freetype2", "fontconfig"], capture_output=True, text=True,
                               check=True).stdout.split()
    subprocess.run([os.environ.get("CXX", "g++"), *host.FLAGS, "-I" + str(ROOT / "sdk/sample-plugin-sdk/include"),
                    str(ROOT / "tools/schwung_check.cpp"), *objects, *libraries,
                    "-Wl,--export-dynamic-symbol=schwung_move_info", "-ldl", "-pthread", "-lrt", "-lm",
                    "-o", str(Path(out) / "schwung_check")], check=True)


def serve(archives, catalog_file, survey_file, env_file):
    """The stand-in catalog over `archives`: Schwung's catalog as given, a release.json for each module naming its
    archive (none where the real one has none: Schwung Manager then takes the repository's latest release asset), the
    metadata made from the archives' versions. Writes what the manager is to be given to `env_file`, then serves."""
    sys.path.insert(0, str(ROOT / "tests/schwung"))
    import catalog_server
    import tempfile
    catalog = json.loads(Path(catalog_file).read_text())
    survey = json.loads(Path(survey_file).read_text())["modules"] if survey_file and Path(survey_file).is_file() else {}
    files = {}
    for f in sorted(Path(archives).glob("*.tar.gz")):
        for m in catalog["modules"]:
            prefix = m["id"] + "-"
            if f.name.startswith(prefix) and re.fullmatch(r"\d[\w.+-]*", f.name[len(prefix):-len(".tar.gz")]):
                files[m["id"]] = (f.name, f.name[len(prefix):-len(".tar.gz")])
    by_repo = {}
    for m in catalog["modules"]:
        by_repo.setdefault(m.get("github_repo", ""), []).append(m)

    class Real(catalog_server.CatalogServer):
        def catalog(self):
            return catalog

        def metadata(self):
            return {i: {"version": "v" + v, "releases": [{"tag": "v" + v, "published_at": "2026-12-01T00:00:00Z",
                                                          "prerelease": False}]} for i, (_, v) in files.items()}

        def asset(self, repository, name):
            for m in by_repo.get(repository, []):
                if m.get("asset_name") == name and m["id"] in files:
                    return files[m["id"]][0]
            return None

        def release(self, repository):
            repo, _, branch = repository.rpartition("/")
            entries = [m for m in by_repo.get(repo, []) if m.get("default_branch", "main") == branch and m["id"] in files
                       and str(survey.get(m["id"], {}).get("fetch", {}).get("release_http", "200")) == "200"]
            if not entries:
                return None
            one = {m["id"]: {"version": files[m["id"]][1], "download_url": f"{self.plain}/files/{files[m['id']][0]}"}
                   for m in entries}
            return next(iter(one.values())) if len(by_repo[repo]) == 1 else {"modules": one}

    site = Real(archives, tempfile.mkdtemp())
    site.start()
    env = site.environment()
    Path(env_file + ".part").write_text("".join(f"export {k}='{v}'\n" for k, v in env.items()))
    os.rename(env_file + ".part", env_file)
    while True:
        time.sleep(3600)


def fence():
    """Routes to private, shared and link-local addresses refused, the container's own range too but its gateway:
    a module reaches the internet and nothing on the network this machine is on. Needs CAP_NET_ADMIN (dropped by the
    helper before a module runs)."""
    import fcntl
    import ipaddress
    import socket
    import struct
    routes = Path("/proc/net/route").read_text().splitlines()[1:]
    gateway, device = None, None
    for line in routes:
        f = line.split()
        if f[1] == "00000000":
            gateway, device = socket.inet_ntoa(struct.pack("<I", int(f[2], 16))), f[0]
    servers = re.findall(r"^nameserver\s+(\S+)", Path("/etc/resolv.conf").read_text(), re.M)

    import ctypes
    dev_name = ctypes.create_string_buffer((device or "eth0").encode())

    def route(target, mask, flags, via=None, request=0x890B, on_device=False):
        # struct rtentry (linux/route.h, 64-bit): pad1, dst, gateway, genmask (sockaddr each), flags, pad2, pad3,
        # pad4, metric, dev (a pointer to its name), mtu, window, irtt: 120 bytes.
        def sockaddr(address):
            return struct.pack("<HH4s8x", socket.AF_INET, 0, socket.inet_aton(address))
        entry = struct.pack("<Q16s16s16sHh4xQQh6xQ", 0, sockaddr(target), sockaddr(via or "0.0.0.0"), sockaddr(mask),
                            flags, 0, 0, 0, 0, ctypes.addressof(dev_name) if on_device else 0) + bytes(24)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            fcntl.ioctl(s.fileno(), request, entry)  # SIOCADDRT, SIOCDELRT

    RTF_UP, RTF_GATEWAY, RTF_HOST, RTF_REJECT = 0x1, 0x2, 0x4, 0x200
    done = []
    # The gateway and the name servers first, as hosts through the gateway (more specific than the refusals).
    for host in [s for s in servers if ":" not in s]:
        if gateway and ipaddress.ip_address(host).is_private and host != gateway:
            route(host, "255.255.255.255", RTF_UP | RTF_HOST | RTF_GATEWAY, gateway)
            done.append(f"{host} through {gateway}")
    if gateway:
        route(gateway, "255.255.255.255", RTF_UP | RTF_HOST, on_device=True)
    for net in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "169.254.0.0/16", "100.64.0.0/10", "224.0.0.0/4"):
        n = ipaddress.ip_network(net)
        route(str(n.network_address), str(n.netmask), RTF_UP | RTF_REJECT)
        done.append("refused " + net)
    # The container's own range (a route more specific than the refusals) taken away: only its gateway is reached.
    for line in routes:
        f = line.split()
        if f[1] != "00000000" and f[2] == "00000000":
            net = socket.inet_ntoa(struct.pack("<I", int(f[1], 16)))
            mask = socket.inet_ntoa(struct.pack("<I", int(f[7], 16)))
            try:
                route(net, mask, RTF_UP, request=0x890C, on_device=True)  # SIOCDELRT
                done.append(f"own range {net}/{mask} taken away")
            except OSError as e:
                done.append(f"own range {net}/{mask} kept: {e}")
    print("SCHWUNG_SH fence " + "; ".join(done) + f"; internet through {gateway} on {device}", flush=True)


def wget(argv):
    """The few of wget's options Radio Garden's page uses (-U agent, -q, -T seconds, -O file or -), for the builder
    image, which has no wget: a stand-in for the MPC's own, which part B checks is there."""
    import urllib.request
    agent, seconds, out, url = "Wget", 10.0, None, None
    i = 0
    while i < len(argv):
        a = argv[i]
        if a in ("-U", "-T", "-O") and i + 1 < len(argv):
            value = argv[i + 1]
            agent = value if a == "-U" else agent
            seconds = float(value) if a == "-T" else seconds
            out = value if a == "-O" else out
            i += 2
            continue
        if not a.startswith("-"):
            url = a
        i += 1
    if not url:
        return 1
    try:
        with urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": agent}), timeout=seconds) as r:
            body = r.read(8 << 20)
    except Exception as e:
        print(f"wget: {e}", file=sys.stderr)
        return 4
    if out in (None, "-"):
        sys.stdout.buffer.write(body)
    else:
        Path(out).write_bytes(body)
    return 0


# The MPC as far as modules go, then the module's turn. $ID, $KIND, $NET, $LIMIT given.
SCRIPT = r"""
say() { echo "SCHWUNG_SH $*"; }
mount --make-rshared / || say "mounts not shared"
mkdir -p /data /media /checkwork
mount -t tmpfs -o size=64m tmpfs /checkwork
mount -t tmpfs -o size=64m,mode=755 /dev/model-data /data
mkdir -p /data/UserData /data/TempProjects /data/UserContent /data/Settings
mount -t tmpfs -o mode=755 media /media
mkdir /media/card
if mount -t tmpfs -o size=3g,mode=755,noexec,nosuid,nodev,nosymfollow card /media/card 2>/dev/null; then
    say "card noexec,nosymfollow"
else
    mount -t tmpfs -o size=3g,mode=755,noexec,nosuid,nodev card /media/card && say "card noexec (no nosymfollow)"
fi
mkdir -p /media/card/Melodee
mount -t tmpfs -o size=2g,mode=755 run /run
mount -t tmpfs -o size=1g,mode=1777 tmp /tmp
mount -t tmpfs -o size=256m,mode=1777 vartmp /var/tmp
export HOME=/root SCHWUNG_CARD=/media/card
python3 -I /work/tools/schwung_check.py --serve /archives /catalog.json /survey.json /checkwork/env 2>/checkwork/serve.err &
n=0; until [ -f /checkwork/env ]; do n=$((n + 1)); [ $n -lt 300 ] || { say "no catalog"; cat /checkwork/serve.err; exit 1; }; sleep 0.1; done
. /checkwork/env
[ "$NET" = 1 ] && python3 -I /work/tools/schwung_check.py --fence
[ "$NET" = 1 ] && export SCHWUNG_NAME_SERVERS="$(awk '/^nameserver/ {print $2}' /etc/resolv.conf | paste -sd, -)"
if [ "$NET" = 1 ] && ! command -v wget >/dev/null; then
    mkdir -p /checkwork/bin
    printf '#!/bin/sh\nexec python3 -I /work/tools/schwung_check.py --wget "$@"\n' > /checkwork/bin/wget
    chmod 755 /checkwork/bin/wget
    export PATH="/checkwork/bin:$PATH"
    say "wget: the tool's stand-in (python), the builder image having none"
fi
DIR="/media/card/Melodee/Schwung/modules/$KIND/$ID"
snap() {
    find /data /media /media/card /run /tmp /var /var/tmp /dev/shm /root /home /etc /opt /srv /mnt -xdev \( -path /run/melodee-schwung/stage \
        -o -path /run/melodee-schwung/root -o -path "$DIR" -o -path /media/card/Melodee/Schwung/manager-cache \) -prune \
        -o -printf '%p %y\n' 2>/dev/null | sort
}
/check/schwung_check install "$ID" 2>/checkwork/install.err; say "install_exit $?"
tail -n 20 /checkwork/install.err | sed 's/^/SCHWUNG_ERR install: /'
[ -d "$DIR" ] || { say "not installed"; exit 0; }
/check/schwung_check view >/dev/null 2>&1
if [ -n "$SEED_PATH" ]; then # before the first look, so the seed is not taken for a name the module made
    mkdir -p "$(dirname "/media/card/Melodee/Schwung/$SEED_PATH")"
    printf '%s' "$SEED_TEXT" > "/media/card/Melodee/Schwung/$SEED_PATH" && say "seeded $SEED_PATH"
fi
snap > /checkwork/s1
ls /proc | grep -E '^[0-9]+$' | sort > /checkwork/p1
if [ -n "$SAMPLE" ]; then # where the module's programs wait, every 3 s (for a look at one that hangs)
    ( while sleep 3; do for p in $(grep -lx "$SAMPLE" /proc/[0-9]*/comm 2>/dev/null | cut -d/ -f3); do
        say "ps $p $(tr '\0' ' ' < /proc/$p/cmdline | cut -c1-80) :: $(tr '\n' ' ' < /proc/$p/io 2>/dev/null | cut -c1-120) :: $(tr '\n' ' ' < /proc/$p/stack 2>/dev/null | cut -c1-200) :: fds $(ls -l /proc/$p/fd 2>/dev/null | awk '{print $NF}' | tr '\n' ' ' | cut -c1-200)"
    done
    for p in $(grep -lx schwung_check /proc/[0-9]*/comm 2>/dev/null | cut -d/ -f3); do
        for task in /proc/$p/task/*; do
            say "task $p $(cat $task/comm) :: $(head -2 $task/stack 2>/dev/null | tr '\n' ' ' | cut -c1-120) :: $(cat $task/wchan 2>/dev/null)"
        done
        say "fds $p $(ls -l /proc/$p/fd 2>/dev/null | awk '{print $(NF-2) $NF}' | grep pipe | tr '\n' ' ' | cut -c1-300)"
    done; done ) &
fi
timeout -s KILL "$LIMIT" /check/schwung_check open "$ID" "$KIND" 2>/checkwork/open.err; say "open_exit $?"
sleep 1
ls /proc | grep -E '^[0-9]+$' | sort > /checkwork/p2
for pid in $(comm -13 /checkwork/p1 /checkwork/p2); do
    [ -r /proc/$pid/cmdline ] || continue
    cmd=$(tr '\0' ' ' < /proc/$pid/cmdline 2>/dev/null | cut -c1-200)
    [ -n "$cmd" ] || cmd="[$(cat /proc/$pid/comm 2>/dev/null)]"
    case "$cmd" in "ls /proc"*|"sort"*|"grep -E"*|"comm -13"*|"tr "*|"cut "*) continue ;; esac
    echo "SCHWUNG_LEFT $pid $(readlink /proc/$pid/exe 2>/dev/null) :: $cmd"
    kill -9 "$pid" 2>/dev/null
done
snap > /checkwork/s2
comm -13 /checkwork/s1 /checkwork/s2 | sed 's/^/SCHWUNG_MADE /'
comm -23 /checkwork/s1 /checkwork/s2 | sed 's/^/SCHWUNG_GONE /'
grep -v '^$' /checkwork/open.err | grep -iE 'melodee|schwung|error|fail|abort|segm|cannot|denied|not found|no such' | tail -n 40 | cut -c1-300 | sed 's/^/SCHWUNG_ERR open: /'
tail -n 15 /checkwork/open.err | cut -c1-300 | sed 's/^/SCHWUNG_TAIL /'
/check/schwung_check remove "$ID" 2>/checkwork/remove.err; say "remove_exit $?"
[ -d "$DIR" ] && say "folder left" || say "folder gone"
"""


# ---------------------------------------------------------------- on this machine

def docker(args, **kw):
    return subprocess.run(["docker", *args], **kw)


def run_module(module, args, work):
    id, kind = module["id"], FOLDERS[module["component_type"]]
    net = id in NETWORK
    name = f"schwung-check-{re.sub(r'[^a-zA-Z0-9_.-]', '-', id)}-{os.getpid()}"
    mounts = ["-v", f"{ROOT}:/work:ro", "-v", f"{Path(args.archives).resolve()}:/archives:ro",
              "-v", f"{Path(args.catalog).resolve()}:/catalog.json:ro", "-v", f"{work / 'bin'}:/check:ro"]
    if (SURVEY / "survey.json").is_file():
        mounts += ["-v", f"{SURVEY / 'survey.json'}:/survey.json:ro"]
    caps = ["--cap-add", "SYS_ADMIN", "--cap-add", "SYS_NICE", "--cap-add", "IPC_LOCK"] \
        + (["--cap-add", "NET_ADMIN"] if net else ["--network", "none"])
    command = ["run", "--rm", "--name", name, "--platform", "linux/arm64", *caps,
               *(["--cpuset-cpus", os.environ["SCHWUNG_CPUS"]] if os.environ.get("SCHWUNG_CPUS") else []),
               "--security-opt", "apparmor=unconfined", "--memory", "8g", "--pids-limit", "1024", "--shm-size", "256m",
               *mounts, "-e", f"ID={id}", "-e", f"KIND={kind}", "-e", f"NET={int(net)}", "-e", f"LIMIT={args.limit}",
               "-e", f"SCHWUNG_DRIVE={DRIVES.get(id, '')}", "-e", f"SEED_PATH={SEEDS.get(id, ('', ''))[0]}",
               "-e", f"SEED_TEXT={SEEDS.get(id, ('', ''))[1]}", "-e", f"SAMPLE={os.environ.get('SCHWUNG_SAMPLE', '')}",
               IMAGE, "unshare", "-m", "sh", "-c", SCRIPT]
    began = time.time()
    try:
        done = docker(command, capture_output=True, text=True, errors="replace", timeout=args.limit + 1200)
        out, code = done.stdout + done.stderr, done.returncode
    except subprocess.TimeoutExpired as e:
        docker(["kill", name], capture_output=True)
        out, code = (e.stdout or b"").decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or ""), -1
    (work / "logs").mkdir(exist_ok=True)
    (work / "logs" / f"{id}.txt").write_text(out)
    return parse(module, kind, net, out, code, time.time() - began)


SIGNALS = {4: "SIGILL", 6: "SIGABRT", 7: "SIGBUS", 8: "SIGFPE", 9: "SIGKILL", 11: "SIGSEGV", 13: "SIGPIPE", 15: "SIGTERM",
           31: "SIGSYS"}


def parse(module, kind, net, out, code, seconds):
    r = {"id": module["id"], "kind": kind, "name": module.get("name", module["id"]), "network": net,
         "requires": module.get("requires", ""), "container_exit": code, "seconds": round(seconds, 1),
         "made": [], "gone": [], "left": [], "errors": [], "tail": [], "sh": [], "steps": [], "crash": []}
    phase = "install"
    for line in out.splitlines():
        m = re.match(r"SCHWUNG_([A-Z]+) (.*)$", line)
        if not m:
            continue
        what, rest = m.groups()
        if what in ("INSTALL", "OPEN", "PLAY", "PAGES", "MPC", "DRIVE", "CLOSE", "REMOVE"):
            try:
                r[what.lower()] = json.loads(rest)
            except ValueError:
                r[what.lower()] = {"unread": rest[:200]}
        elif what == "STEP":
            try:
                if phase == "open":
                    r["steps"].append(json.loads(rest)["step"])
            except ValueError:
                pass
        elif what in ("CRASH", "FRAME"):
            r["crash"].append(rest)
        elif what == "SH":
            r["sh"].append(rest)
            e = re.match(r"(install|open|remove)_exit (\d+)", rest)
            if e:
                r[e.group(1) + "_exit"] = int(e.group(2))
                phase = {"install": "open", "open": "remove"}.get(e.group(1), "done")
        elif what == "MADE":
            r["made"].append(rest)
        elif what == "GONE":
            r["gone"].append(rest)
        elif what == "LEFT":
            r["left"].append(rest)
        elif what == "ERR":
            r["errors"].append(rest)
        elif what == "TAIL":
            r["tail"].append(rest)
    return r


def db(peak):
    return "silent" if not peak or peak < 1e-5 else f"{20 * math.log10(peak):.0f} dBFS"


def melodee_card_folders():
    """What Melodee itself makes in Schwung's folder on the card as the first module loads, for any module
    (private_view.cpp make_card_folders(): its wanted[] folders, beside_folder and its beside[] folders): not listed
    among the names a module made."""
    code = (ROOT / "src/melodee/schwung/private_view.cpp").read_text()
    def names(array):
        return re.findall(r'"([^"]+)"', re.search(r"\b" + array + r"\[\] = \{(.*?)\};", code, re.S).group(1))
    top, beside = "/media/card/Melodee/Schwung/", re.search(r'beside_folder = "([^"]+)"', code).group(1)
    return {top + n for n in names("wanted")} | {top + beside} | {f"{top}{beside}/{n}" for n in names("beside")}


def where(path):
    p = path.rsplit(" ", 1)[0]
    if p.startswith("/run/melodee-schwung/view"):
        return "view (RAM): /data/UserData" + p[len("/run/melodee-schwung/view"):]
    if p.startswith("/media/card/"):
        return "card: " + p[len("/media/card/"):]
    if p.startswith("/data"):
        return "INTERNAL STORAGE: " + p
    return "RAM/system: " + p


def cells(r):
    """The table's cells for one module."""
    install = r.get("install", {})
    opened = r.get("open", {})
    play, pages, close, drove = r.get("play"), r.get("pages"), r.get("close", {}), r.get("drive")
    installed = "yes " + str(install.get("version", "")) if install.get("ok") else \
        "no: " + str(install.get("why") or ("exit %s" % r.get("install_exit", "?")))
    if install.get("links") or install.get("dotted"):
        installed += f" ({install.get('links')} links, {install.get('dotted')} ._ files)"
    if install.get("kind_folder"):
        installed += " (beside it: " + ", ".join(install["kind_folder"])[:60] + ")"
    if not install.get("ok"):
        loaded = "-"
    elif opened.get("opened"):
        loaded = f"yes ({opened.get('ms')} ms)"
    elif opened:
        loaded = "no: " + (opened.get("open_why") or opened.get("why") or "not described")
    else:
        loaded = "no"
    if play is None:
        sound = "-"
    elif r["kind"] == "midi_fx":
        sound = f"{play.get('ons')} on / {play.get('offs')} off" + (f", {play['left_on']} left on" if play.get("left_on") else "")
    else:
        sound = db(play.get("peak"))
        if play.get("bad_value"):
            sound += ", NaN/inf"
    if drove and drove.get("audio"):
        sound += f"; driven ({drove.get('script')}): {db(drove['audio'].get('peak'))}"
    if pages is None:
        drawn = "-"
    elif not pages.get("screen"):
        drawn = "no screen"
    else:
        drawn = str(pages.get("pictures"))
        if pages.get("refused"):
            drawn += f" ({pages['refused']} frames refused)"
        if any("page script" in e or "would not start" in e for e in r["errors"]):
            drawn += ", script error"
    mpc = mpc_cell(r)
    blocks = [m for m in (play, (pages or {}).get("audio"), (r.get("mpc") or {}).get("audio"), (drove or {}).get("audio")) if m]
    if blocks:
        late = sum(m.get("late", 0) for m in blocks)
        total = sum(m.get("blocks", 0) for m in blocks)
        slowest = max(m.get("slowest_us", 0) for m in blocks) / 1000
        timing = f"{late}/{total} late, slowest {slowest:.1f} ms"
    else:
        timing = "-"
    exit = r.get("open_exit")
    step = r["steps"][-1] if r["steps"] else "?"
    if exit is None or not install.get("ok"):
        fault = "-" if install.get("ok") is not None else f"install exit {r.get('install_exit', r['container_exit'])}"
    elif exit == 0 or (exit == 1 and opened and not opened.get("opened")):
        fault = "none"
    elif exit == 137:
        fault = f"hang in {step} (time limit)"
    elif exit > 128:
        fault = f"{SIGNALS.get(exit - 128, 'signal %d' % (exit - 128))} in {step}"
    else:
        fault = f"exit {exit} in {step}"
    left = [x.split(" :: ", 1)[1][:60] for x in r["left"]] + \
        [p["command"][:60] for p in close.get("left", [])]
    running = "none" if not left else "; ".join(sorted(set(left)))[:200]
    made = [where(m) for m in r["made"] if m.rsplit(" ", 1)[0] not in CARD_FOLDERS]
    outside = "none" if not made else "; ".join(made[:4]) + (f" (+{len(made) - 4})" if len(made) > 4 else "")
    started = sorted({p["exe"] or p["command"][:40] or p.get("name", "") for p in close.get("started", [])} - {""})
    if not r["network"]:
        internet = "not used"
    elif drove and drove.get("audio"):
        heard = (drove["audio"].get("peak") or 0) >= 1e-3
        why = [e for e in r["errors"] if re.search(r"timeout|error|unauthori[sz]ed|not found|failed", e, re.I)]
        internet = ("works: " if heard else "fails: ") + f"driven ({drove.get('script')}), {db(drove['audio'].get('peak'))}"
        if not heard and why:
            internet += "; " + "; ".join(dict.fromkeys(e[-90:] for e in why[:3]))
    else:
        internet = "on, not driven"
    if r["network"] and r["id"] in INTERNET:
        internet += "; " + INTERNET[r["id"]]
    note = ""
    if r.get("requires"):
        note = "needs the user's own files: " + r["requires"][:80]
    elif r["id"] in OWN:
        note = "plays " + OWN[r["id"]]
    if r["network"]:
        note = (note + "; " if note else "") + "on the MPC needs the computer's internet shared"
    if started:
        # A Python's: the module's own (run from its copy in RAM) or another (the image's, which the MPC has not).
        names = [Path(s).name + ((" (its own)" if "/stage/" in s else " (NOT its own)")
                                 if Path(s).name.startswith("python") and "/" in s else "") for s in started]
        note = (note + "; " if note else "") + "started: " + ", ".join(names)[:160]
    return [r["id"], r["kind"].replace("sound_generators", "synth").replace("audio_fx", "audio fx").replace("midi_fx", "midi fx"),
            installed, loaded, sound, drawn, mpc, timing, fault, running, outside, internet, note]


def mpc_faults(r):
    """What the walk by the MPC's controls (the helper's walk_mpc()) found wrong, or [] for none ("-": not walked)."""
    m = r.get("mpc")
    if m is None or not m.get("screen") or not m.get("sets"):
        return None
    faults = []
    if m.get("missed"):
        faults.append("pages Plus misses: " + ", ".join(m["missed"])[:80])
    if m.get("knobs_held", 0) < m.get("knobs_on", 0):
        faults.append(f"knobs out of reach {m['knobs_on'] - m['knobs_held']} of {m['knobs_on']}: "
                      + ", ".join(m.get("short_of", []))[:80])
    if m.get("pushed_knobs_held", 0) < m.get("pushed_knobs_on", 0):
        faults.append(f"knobs out of reach in views a push opens {m['pushed_knobs_on'] - m['pushed_knobs_held']} of "
                      f"{m['pushed_knobs_on']}: " + ", ".join(m.get("pushed_short", []))[:80])
    if m.get("stuck"):
        faults.append("B1 does not get back: " + "; ".join(m["stuck"])[:120])
    if m.get("left"):
        faults.append("out of its pages")
    if m.get("timed_out"):
        faults.append("walk timed out")
    return faults


def mpc_cell(r):
    """The walk by the MPC's controls, in a cell: its pages, its knobs in hand, its pushes and B1 back."""
    m = r.get("mpc")
    if m is None:
        return "-"
    if not m.get("screen"):
        return "no screen"
    if not m.get("sets"):
        return "not by sets"
    faults = mpc_faults(r)
    pushes = f"{m.get('paths')} pushes, {m.get('below')} below the top (deepest {m.get('most_deep')})" if m.get("pushes") \
        else "no push (internet)"
    said = f"{len(m.get('pages_plus', []))} pages, {m.get('knobs_held')}/{m.get('knobs_on')} knobs, {pushes}"
    if m.get("pushed_views"):
        said += (f", {m.get('pushed_knobs_held')}/{m.get('pushed_knobs_on')} knobs in {m['pushed_views']} views pushes open"
                 f" ({m.get('dives', 0)} cells dived)")
    if m.get("names"):
        said += f", {m['names']} names asked (cancelled)"
    if m.get("asked"):
        said += ", asked the host: " + ", ".join(m["asked"])
    if m.get("lost"):
        said += ", pages not found again: " + ", ".join(m["lost"])[:60]
    return ("FAILS: " + "; ".join(faults) + " -- " if faults else "ok: ") + said


CARD_FOLDERS = melodee_card_folders()
HEAD = ["module", "kind", "installed", "loaded", "sound / notes out", "pages drawn", "by the MPC's controls", "blocks (128 frames)",
        "crash or hang", "left running", "names made outside its folder", "internet", "note"]


def table(results):
    rows = [HEAD, ["---"] * len(HEAD)] + [cells(r) for r in sorted(results.values(), key=lambda r: (r["kind"], r["id"]))]
    return "\n".join("| " + " | ".join(str(c).replace("|", "/").replace("\n", " ") for c in row) + " |" for row in rows) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--ids", help="modules, by id, a,b,c")
    parser.add_argument("--test-set", action="store_true", help="the survey's test set: 8 synths, 8 effects, 14 MIDI effects")
    parser.add_argument("--all", action="store_true", help="every module of the catalog with an archive")
    parser.add_argument("--archives", default=str(SURVEY / "archives"))
    parser.add_argument("--catalog", default=str(SURVEY / "meta/module-catalog.json"))
    parser.add_argument("--out", default=str(ROOT / "build/schwung-check"))
    parser.add_argument("--work", default=None)
    parser.add_argument("--limit", type=int, default=360, help="seconds a module may take to open, play, walk and close")
    parser.add_argument("--serve", nargs=4, help=argparse.SUPPRESS)
    parser.add_argument("--build", help=argparse.SUPPRESS)
    parser.add_argument("--fence", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--wget", nargs=argparse.REMAINDER, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.serve:
        return serve(*args.serve)
    if args.build:
        return build(args.build)
    if args.fence:
        return fence()
    if args.wget is not None:
        return wget(args.wget)

    catalog = {m["id"]: m for m in json.loads(Path(args.catalog).read_text())["modules"]}
    have = {i for i in catalog if any(Path(args.archives).glob(f"{i}-[0-9]*.tar.gz"))}
    if args.all:
        ids = sorted(i for i in have if catalog[i].get("component_type") in FOLDERS)
    elif args.test_set:
        sets = json.loads((SURVEY / "survey.json").read_text())["test_set"]
        ids = sets["synths"] + sets["audio_fx"] + sets["midi_fx"]
    elif args.ids:
        ids = args.ids.split(",")
    else:
        parser.error("name the modules: --ids, --test-set or --all")
    unknown = [i for i in ids if i not in have or catalog[i].get("component_type") not in FOLDERS]
    if unknown:
        parser.error("no archive or not a synth, audio or MIDI effect: " + ", ".join(unknown))

    out = Path(args.out)
    work = Path(args.work) if args.work else out / "work"
    (work / "bin").mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    print("building the helper", flush=True)
    done = docker(["run", "--rm", "--platform", "linux/arm64", "--network", "none", "-v", f"{ROOT}:/work:ro",
                   "-v", f"{work / 'bin'}:/out", IMAGE, "python3", "-I", "/work/tools/schwung_check.py", "--build", "/out"],
                  capture_output=True, text=True)
    if done.returncode:
        sys.exit(done.stdout[-3000:] + done.stderr[-3000:])
    kept = out / "results.json"
    results = json.loads(kept.read_text()) if kept.is_file() else {}
    for n, id in enumerate(ids, 1):
        print(f"[{n}/{len(ids)}] {id}", end=" ", flush=True)
        r = run_module(catalog[id], args, work)
        results[id] = r
        kept.write_text(json.dumps(results, indent=1, sort_keys=True))
        (out / "table.md").write_text(table(results))
        print(" | ".join(cells(r)[2:10]), flush=True)
    print(f"table: {out / 'table.md'}")


if __name__ == "__main__":
    main()
