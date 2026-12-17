# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""The lease on the MPC's USB-C network (src/melodee/net/usb_lease.h) and melodee.local's answer from it
(src/melodee/web/mdns.h), through tests/usb_lease.cpp, built here from the sources.

The checks of an offer run anywhere Linux has a compiler. The rest joins two network namespaces by a veth pair: "mpc"
as the MPC has usb0 (192.168.155.1/28, rp_filter 2, no default route) and "pc", the computer, with BusyBox's udhcpd as
the one that shares its internet; the lease asks with BusyBox's udhcpc and ip, as the MPC's are. It needs root, the
rights to make namespaces and BusyBox, and is skipped with the reason without them. In the build image:

    docker run --rm --platform linux/arm64 --cap-add NET_ADMIN --cap-add SYS_ADMIN --security-opt seccomp=unconfined \\
        --security-opt apparmor=unconfined -v "$PWD:/work" -w /work melodee-builder sh -c 'apt-get update && \\
        apt-get install -y --no-install-recommends busybox iproute2 iputils-ping && \\
        python3 -m unittest tests.test_usb_lease -v'

The lease looks every 30 s, and at its router every 10 s while one is held; here every 4 s and 3 s, and the waits of
40 s and 90 s are cut to match. $MELODEE_LEASE_REAL=1 runs them at the real intervals. The tests print nothing of their own: what they measure is in what they assert.
A computer that stops sharing as a Mac does (the brief of task 8D) keeps no address on the cable and asks for one again
only when the cable's link goes down and up: a watcher in its namespace (`computer()`) stands in for macOS's
IPConfiguration, and the MPC's own DHCP server (systemd-networkd's) is BusyBox's udhcpd in the MPC's namespace
(`mpc_server()`). The veth pair carries the link as the MPC's gadget does: the MPC's end down, the computer's end
loses its carrier (f_ncm's NETWORK_CONNECTION notification).
systemd-networkd manages the MPC's usb0 with ActivationPolicy=always-up, which raises the link again as soon as it is
taken down: `NETWORKD` stands in for it in the MPC's namespace (reading drop-ins from a folder of the test's own, at a
reload alone), `NETWORKCTL` for its networkctl.
One more namespace, "other", stands for a device the computer bridges to (its Wi-Fi shared too): a macvlan on the
computer's end of the cable, with a hardware address of its own. The driver serves a page that answers as the web
page's gate does (web/web_app.h only_from() with UsbLease::may_ask()), so a request is a real one: the kernel's entries
are what a browser's connection leaves."""
import json
import math
import os
from pathlib import Path
import select
import shutil
import signal
import socket
import stat
import struct
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from sources import source  # noqa: E402

REAL = os.environ.get("MELODEE_LEASE_REAL") == "1"
EVERY = 30.0 if REAL else 4.0  # a look in the MPC's range, and an ask, while no lease is held (LeaseSetup::every_ms)
ROUTER = 10.0 if REAL else 3.0  # a look at the lease's router while one is held (LeaseSetup::router_ms)
# What the lease promises (usb_lease.h): a computer that shares its internet and answers nobody in the MPC's range has a
# lease within a look, the look's one ARP wait (a second) and its DHCP answer, which the ask waits three seconds for
# (BusyBox's udhcpd offers after its own ARP check of the address, about two).
PROMISED = EVERY + 5
SLACK = 1.0
# After a look its router does not answer, the next comes sooner (LeaseSetup::again_ms, 5 s from the start of the one
# before, or the router's own interval where that is shorter); three unanswered in a row end the lease.
AGAIN = min(ROUTER, 5.0)
# Sharing turned off to the lease's end, at the most: the router's next look and two more, three ARP requests a second
# apart each.
ENDED = ROUTER + 2 * AGAIN + 3
DOWN = 5.0  # LeaseSetup::down_ms: the link off, once a lease ended and no one answers in the MPC's range
# systemd-networkd as on the MPC (255): usb0's .network (NETWORK_FILE) says ActivationPolicy=always-up. The lease puts a
# drop-in of its own beside it in networkd's folder in RAM (DROP_IN, under the test's own), reloads networkd and waits
# for its answer to say ActivationPolicy=manual, POLICY at the most (LeaseSetup::policy_ms); the stand-in takes a reload
# TAKES after it is asked (networkd 255 asks the kernel about the link first).
POLICY = 2.0
TAKES = 0.3
NETWORK_FILE = "/usr/lib/systemd/network/50-usb-gadget.network"
DROP_IN = "50-usb-gadget.network.d/melodee-relink.conf"
# What brings the link up should Melodee end while it is off (the guard, a shell of its own): this long after it starts,
# which is before networkd is told (the time it is given, the pause and a second), or with no networkd (GUARD_PLAIN)
# just before the link goes down.
GUARD = math.ceil(POLICY + DOWN) + 1
GUARD_PLAIN = math.ceil(DOWN) + 1
# Sharing turned off to 192.168.155.1 answering a computer left with no address: the lease's end, the look that decides
# (a second of ARP), networkd told (a second, at most), the link off and on, and the computer's DHCP from the MPC's
# server (BusyBox's udhcpd checks the address by ARP before it offers it, about two seconds).
REACHED = ENDED + 1 + 1 + DOWN + 5 + SLACK
RELINKED = "the link goes down"  # what the lease logs, once, as it turns the link off and on
RAISED = "something else turned the link on again"  # what it logs where another raised the link it took down
REFUSED = "would not go down"  # what it logs where `ip link set down` failed
OWN_RANGE = {f"192.168.155.{n}" for n in range(2, 15)}  # every address of the MPC's /28 but its own, .1
PAGE = 8099  # the driver's page (`serve`)
BRIDGE = "02:00:00:00:02:01"  # a bridge's own hardware address, as macOS's bridge100 has one
LEASED = "192.168.2."  # what the stand-in server offers: .100 to .110


def build(folder):
    binary = Path(folder) / "usb_lease"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread",
                    "-I" + str(ROOT / "src"), "-I" + str(ROOT / "core/src"), str(ROOT / "tests/usb_lease.cpp"),
                    source("src/melodee/net/usb_lease.cpp"), source("src/melodee/net/child.cpp"), source("src/melodee/net/https.cpp"),
                    source("src/melodee/shell/update.cpp"), source("src/melodee/web/mdns.cpp"),
                    source("src/melodee/web/web_server.cpp"), "-ldl", "-o", str(binary)],
                   check=True)
    return binary


def alive(pid):
    """Whether process `pid` runs (a zombie has ended: in a container whose first process reaps none, it stays one)."""
    try:
        stat = Path(f"/proc/{pid}/stat").read_text()
    except OSError:
        return False
    return stat[stat.rindex(")") + 2] != "Z"


def missing():
    """Why the namespaces cannot be made here; empty when they can."""
    if not sys.platform.startswith("linux"):
        return "not Linux"
    if os.geteuid() != 0:
        return "not root"
    if not shutil.which("busybox"):
        return "no busybox (apt-get install busybox)"
    applets = subprocess.run(["busybox", "--list"], capture_output=True, text=True).stdout.split()
    for applet in ("udhcpc", "udhcpd", "ip"):
        if applet not in applets:
            return f"busybox has no {applet}"
    if not shutil.which("ip"):
        return "no ip (apt-get install iproute2)"
    name = f"melodee-probe-{os.getpid()}"
    made = subprocess.run(["ip", "netns", "add", name], capture_output=True, text=True)
    if made.returncode != 0:
        return "no rights to make a network namespace: " + made.stderr.strip()
    subprocess.run(["ip", "netns", "del", name], capture_output=True)
    return ""


@unittest.skipUnless(sys.platform.startswith("linux") and shutil.which(os.environ.get("CXX", "c++")), "needs Linux and a compiler")
class OfferTests(unittest.TestCase):
    def test_offers_programs_and_name_servers(self):
        with tempfile.TemporaryDirectory() as temp:
            result = subprocess.run([str(build(temp)), "--checks"], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertRegex(result.stdout, r"usb-lease checks: (\d+) of \1 passed")


# Notes, on an interface of a namespace for SECONDS, what comes in: DHCP (to port 67), ARP requests (with the address
# they ask from and the one they ask for) and mDNS (from port 5353, with its source), each with its time from the start.
# Prints "counting" once it listens, then all of it as JSON.
SNIFF = r"""
import json, socket, struct, sys, time
s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(3))
s.bind((sys.argv[1], 0))
s.settimeout(0.25)
start = time.time()
end, seen = start + float(sys.argv[2]), {"dhcp": [], "arp": [], "mdns": []}
print("counting", flush=True)
while time.time() < end:
    try:
        frame, where = s.recvfrom(65535)
    except socket.timeout:
        continue
    if where[2] == socket.PACKET_OUTGOING:
        continue
    at = round(time.time() - start, 2)
    kind = frame[12:14]
    if kind == b"\x08\x06" and frame[20:22] == b"\x00\x01":
        seen["arp"].append([at, socket.inet_ntoa(frame[28:32]), socket.inet_ntoa(frame[38:42])])
    elif kind == b"\x08\x00" and frame[23] == 17:
        head = 14 + (frame[14] & 15) * 4
        source, dest = struct.unpack("!HH", frame[head:head + 4])
        if dest == 67:
            seen["dhcp"].append(at)
        if source == 5353:
            seen["mdns"].append([at, socket.inet_ntoa(frame[26:30])])
print(json.dumps(seen), flush=True)
"""

# A legacy mDNS question for melodee.local from ADDRESS (a port of its own, so the answer comes back to it alone):
# prints where the answer came from and the address it gives, or "none".
ASK_NAME = r"""
import socket, struct, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind((sys.argv[1], 0))
s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(sys.argv[1]))
q = struct.pack("!HHHHHH", 0x4d45, 0, 1, 0, 0, 0) + b"\x07melodee\x05local\x00" + struct.pack("!HH", 1, 1)
s.sendto(q, ("224.0.0.251", 5353))
s.settimeout(3)
try:
    data, source = s.recvfrom(1500)
except socket.timeout:
    print("none")
    sys.exit()
def skip(at):
    while data[at]:
        if data[at] & 0xC0 == 0xC0:
            return at + 2
        at += 1 + data[at]
    return at + 1
at = skip(12) + 4 if struct.unpack("!H", data[4:6])[0] else 12
at = skip(at)
kind, _, _, size = struct.unpack("!HHIH", data[at:at + 10])
print(source[0], socket.inet_ntoa(data[at + 10:at + 14]) if kind == 1 and size == 4 else "?")
"""

# A request to the driver's page at ADDRESS: prints what it answered ("yes", "no" or "checking"), or "none".
ASK_PAGE = r"""
import socket, sys
try:
    s = socket.create_connection((sys.argv[1], int(sys.argv[2])), 5)
    s.sendall(b"GET / HTTP/1.1\r\nHost: melodee.local\r\n\r\n")
    out = b""
    while True:
        chunk = s.recv(4096)
        if not chunk:
            break
        out += chunk
    print(out.split(b"\r\n\r\n", 1)[-1].decode() or "none")
except OSError:
    print("none")
"""

# Prints a line for each ARP request on DEVICE from SENDER as it comes: its time from the start and the address asked
# for. Prints "watching" once it listens.
ARP_WATCH = r"""
import socket, sys, time
s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(0x0806))
s.bind((sys.argv[1], 0))
start = time.time()
print("watching", flush=True)
while True:
    frame, where = s.recvfrom(65535)
    if where[2] != socket.PACKET_OUTGOING and frame[20:22] == b"\x00\x01" and socket.inet_ntoa(frame[28:32]) == sys.argv[2]:
        print(round(time.time() - start, 2), socket.inet_ntoa(frame[38:42]), flush=True)
"""

# The computer as a Mac that stopped sharing (macOS's IPConfiguration, bootp's dhcp.c: DHCP again on the link going
# inactive and active, as a replug does, and on nothing else): notes in RECORD each change of DEVICE's carrier with its
# time (time.monotonic()), and on each that brings it up, asks for an address with BusyBox's udhcpc and SCRIPT ("-": a
# computer that asks nothing). Prints "watching" once it does.
COMPUTER = r"""
import subprocess, sys, time
device, record, udhcpc, script = sys.argv[1:5]
def carrier():
    try:
        with open(f"/sys/class/net/{device}/carrier") as f:
            return f.read().strip() == "1"
    except OSError:
        return False
was = carrier()
print("watching", flush=True)
while True:
    now = carrier()
    if now != was:
        with open(record, "a") as f:
            f.write(("up" if now else "down") + " %.2f\n" % time.monotonic())
        if now and script != "-":
            subprocess.Popen([udhcpc, "-i", device, "-n", "-q", "-t", "5", "-T", "2", "-s", script],
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        was = now
    time.sleep(0.02)
"""

# systemd-networkd (255) as the MPC has it for DEVICE: NETWORK's ActivationPolicy=always-up in force, so the link taken
# down (IFF_UP off) is raised at once, as link_admin_state_down() does. Drop-ins (*.conf in RUN/<NETWORK's name>.d,
# by name, each's [Link] ActivationPolicy= over the one before) are read only at a reload (SIGHUP here, from
# NETWORKCTL's reload), TAKES s after it is asked, and only where its own user could read them (it runs as
# systemd-network: the folder must be open to others, the file readable by others). Back at always-up, a link that is
# down is raised (link_request_to_activate()). What is in force is in STATE/state, what it says in STATE/journal, its
# pid in STATE/pid. Prints "running" once it watches.
NETWORKD = r"""
import fcntl, json, os, signal, socket, struct, sys, time
device, state, network, run, takes = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], float(sys.argv[5])
folder = os.path.join(run, os.path.basename(network) + ".d")
journal = open(os.path.join(state, "journal"), "a", buffering=1)
control = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
def flags():
    return struct.unpack("16sH22x", fcntl.ioctl(control, 0x8913, struct.pack("16sH22x", device.encode(), 0)))[1]
def raise_link():
    fcntl.ioctl(control, 0x8914, struct.pack("16sH22x", device.encode(), flags() | 1))
def readable(path, bits):
    try:
        return os.stat(path).st_mode & bits == bits
    except OSError:
        return False
def from_files():
    policy, read = "always-up", []
    if not readable(folder, 0o005):
        return policy, read
    for name in sorted(os.listdir(folder)):
        path = os.path.join(folder, name)
        if not name.endswith(".conf") or not readable(path, 0o004):
            continue
        read.append(path)
        section = ""
        for line in open(path).read().splitlines():
            line = line.strip()
            if line.startswith("["):
                section = line
            elif section == "[Link]" and line.startswith("ActivationPolicy="):
                policy = line.split("=", 1)[1].strip()
    return policy, read
now = {"policy": "always-up", "dropins": []}
def publish():
    with open(os.path.join(state, "state.new"), "w") as f:
        json.dump(now, f)
    os.rename(os.path.join(state, "state.new"), os.path.join(state, "state"))
publish()
due = []
signal.signal(signal.SIGHUP, lambda *_: due.append(time.monotonic() + takes))
links = socket.socket(socket.AF_NETLINK, socket.SOCK_RAW, socket.NETLINK_ROUTE)
links.bind((0, 1))  # RTMGRP_LINK
links.settimeout(0.05)
index, was_up = socket.if_nametoindex(device), bool(flags() & 1)
with open(os.path.join(state, "pid"), "w") as f:
    f.write(str(os.getpid()))
print("running", flush=True)
while True:
    if due and time.monotonic() >= due[0]:
        del due[0]
        policy, read = from_files()
        if [policy, read] != [now["policy"], now["dropins"]]:
            journal.write(f"{device}: Reconfiguring with {network}.\n")
            now = {"policy": policy, "dropins": read}
            publish()
            if policy == "always-up" and not flags() & 1:
                raise_link()
    try:
        data = links.recv(65536)
    except (socket.timeout, InterruptedError):
        continue
    at = 0
    while at + 32 <= len(data):
        size, kind = struct.unpack_from("=IH", data, at)
        if size < 16:
            break
        if kind == 16 and size >= 32:  # RTM_NEWLINK, its ifinfomsg after the header
            _, _, _, ifindex, ifflags, _ = struct.unpack_from("=BBHiII", data, at + 16)
            if ifindex == index:
                up = bool(ifflags & 1)
                if was_up and not up and now["policy"] == "always-up":
                    journal.write(f'{device}: Activation policy is "always-up", forcing link up.\n')
                    raise_link()
                was_up = up
        at += (size + 3) & ~3
"""

# networkctl for NETWORKD (STATE and NETWORK set above this): `reload` (refused while STATE/reload-fails is there) and
# `--json=short status IFACE` as systemd 255 answers them, with --no-pager taken; each call noted in STATE/calls. With
# no networkd running, both fail as networkctl does with no bus to reach it.
NETWORKCTL = r"""
import json, os, signal, socket, sys
words = [word for word in sys.argv[1:] if word != "--no-pager"]
with open(os.path.join(STATE, "calls"), "a") as f:
    f.write(" ".join(words) + "\n")
try:
    pid = int(open(os.path.join(STATE, "pid")).read())
    os.kill(pid, 0)
except (OSError, ValueError):
    sys.exit("Failed to connect to bus: No such file or directory")
if words == ["reload"]:
    if os.path.exists(os.path.join(STATE, "reload-fails")):
        sys.exit("Failed to reload network settings: Access denied")
    os.kill(pid, signal.SIGHUP)
elif len(words) == 3 and words[:2] == ["--json=short", "status"]:
    try:
        index = socket.if_nametoindex(words[2])
    except OSError:
        sys.exit(f'Interface "{words[2]}" not found.')
    now = json.load(open(os.path.join(STATE, "state")))
    print(json.dumps({"Index": index, "Name": words[2], "AlternativeNames": [], "Kind": "veth", "Type": "ether",
                      "Flags": 69699, "AdministrativeState": "configured", "OperationalState": "routable",
                      "NetworkFile": NETWORK, "NetworkFileDropins": now["dropins"], "RequiredForOnline": True,
                      "RequiredOperationalStateForOnline": ["degraded", "routable"], "RequiredFamilyForOnline": "any",
                      "ActivationPolicy": now["policy"],
                      "Addresses": [{"Family": 2, "Address": [192, 168, 155, 1], "PrefixLength": 28,
                                     "ConfigSource": "static", "ConfigState": "configured"}],
                      "DHCPServer": {"PoolOffset": 1, "PoolSize": 13,
                                     "Leases": [{"Hostname": 'mac", "ActivationPolicy": "manual'}]}},
                     separators=(",", ":")))
else:
    sys.exit("Unknown command verb")
"""

LISTEN = r"""
import socket
s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("0.0.0.0", 8088))
s.listen(1)
print("listening", flush=True)
c, _ = s.accept()
c.sendall(b"melodee")
c.close()
"""


@unittest.skipIf(missing(), missing() or "")
class LeaseTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.binary = build(cls.temp.name)
        cls.bin = Path(cls.temp.name) / "bin"
        cls.bin.mkdir()
        for applet in ("udhcpc", "udhcpd", "ip"):  # BusyBox's, as on the MPC
            (cls.bin / applet).symlink_to(shutil.which("busybox"))

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def setUp(self):
        n = f"{os.getpid()}{self._testMethodName[-6:]}"
        self.mpc, self.pc = f"mpc{n}", f"pc{n}"
        self.work = Path(tempfile.mkdtemp(dir=self.temp.name))
        self.run_folder = self.work / "melodee-net"
        self.processes = []
        self.driver = None
        self.other = f"ot{n}"
        # systemd-networkd's stand-in (started with the driver) and its folder of drop-ins in RAM.
        self.networkd_state = self.work / "networkd"
        self.networkd_state.mkdir()
        self.drop_ins = self.work / "systemd-network"
        self.drop_ins.mkdir(mode=0o755)
        self.networkctl = self.work / "networkctl"
        self.networkctl.write_text(f"#!{sys.executable}\nSTATE = {str(self.networkd_state)!r}\n"
                                   f"NETWORK = {NETWORK_FILE!r}\n" + NETWORKCTL)
        self.networkctl.chmod(0o755)
        self.networkd = None
        for ns in (self.mpc, self.pc):
            self.sh(["ip", "netns", "add", ns])
            self.addCleanup(subprocess.run, ["ip", "netns", "del", ns], capture_output=True)
        self.sh(["ip", "link", "add", "m0", "netns", self.mpc, "type", "veth", "peer", "name", "c0", "netns", self.pc])
        # The MPC's usb0: its own address, loose reverse path filtering, no default route.
        self.inside(self.mpc, "ip link set lo up && ip link set m0 up && ip addr add 192.168.155.1/28 dev m0"
                              " && mount -o remount,rw /proc/sys && echo 2 > /proc/sys/net/ipv4/conf/m0/rp_filter"
                              " && echo 2 > /proc/sys/net/ipv4/conf/all/rp_filter")
        self.inside(self.pc, "ip link set lo up && ip link set c0 up")
        self.settled()

    def settled(self):
        """IPv6's own addresses settled (duplicate address detection), so a snapshot of the network holds still."""
        self.poll(lambda: not any(self.inside(ns, "ip -6 addr show tentative").strip() for ns in (self.mpc, self.pc)), 10,
                  "IPv6 addresses settled")

    def tearDown(self):
        if self.driver and self.driver.poll() is None:
            try:
                self.say("quit", wait=10)
            except AssertionError:
                pass
            try:
                self.driver.wait(10)
            except subprocess.TimeoutExpired:
                self.driver.kill()
        for p in self.processes + ([self.driver] if self.driver else []):
            if p.poll() is None:
                p.kill()
                p.wait()
            for pipe in (p.stdin, p.stdout):
                if pipe:
                    pipe.close()
        log = self.work / "driver.log"
        if log.exists() and any(e for e in (self._outcome.result.errors + self._outcome.result.failures) if e[0] is self):
            print(log.read_text()[-4000:], file=sys.stderr)

    # ------------------------------------------------------------------ helpers

    def sh(self, command, check=True):
        result = subprocess.run(command, capture_output=True, text=True)
        if check:
            self.assertEqual(result.returncode, 0, f"{command}: {result.stderr}")
        return result.stdout

    def inside(self, ns, script, check=True):
        return self.sh(["ip", "netns", "exec", ns, "sh", "-c", script], check)

    def background(self, ns, *command):
        p = subprocess.Popen(["ip", "netns", "exec", ns, *command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             text=True)
        self.processes.append(p)
        return p

    def poll(self, ready, seconds, what):
        """The seconds until `ready()` is true; fails after `seconds`."""
        start = time.monotonic()
        while True:
            if ready():
                return time.monotonic() - start
            if time.monotonic() - start > seconds:
                self.fail(f"{what}: not within {seconds:g} s")
            time.sleep(0.1)

    def start_driver(self, every=EVERY, router=ROUTER, verify=2000, udhcpc=None, ip=None, raw=True, networkd=True,
                     networkctl=True):
        """`raw` False: the lease's thread without CAP_NET_RAW, so no packet socket of its own opens (udhcpc and ip,
        programs it runs, have it again). `networkd`: its stand-in runs (started once); `networkctl`: the lease is told
        where its networkctl is (else a place with none). Started with umask 077: what it writes for networkd must be
        readable by networkd's own user all the same."""
        if self.driver:
            self.processes.append(self.driver)
        if networkd and not self.networkd:
            self.networkd = self.background(self.mpc, sys.executable, "-c", NETWORKD, "m0", str(self.networkd_state),
                                            NETWORK_FILE, str(self.drop_ins), str(TAKES))
            self.assertEqual(self.networkd.stdout.readline().strip(), "running")
        log = open(self.work / "driver.log", "a")
        self.addCleanup(log.close)
        self.driver = subprocess.Popen(
            ["ip", "netns", "exec", self.mpc, str(self.binary), "m0", str(self.run_folder),
             udhcpc or str(self.bin / "udhcpc"), ip or str(self.bin / "ip"), str(int(every * 1000)), str(verify),
             str(int(router * 1000)), str(self.networkctl if networkctl else self.work / "nowhere" / "networkctl"),
             str(self.drop_ins)],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log, text=True, umask=0o077)
        self.assertEqual(self.say("start" if raw else "start noraw"), "started")

    def restart_driver(self, **given):
        """The driver quit, and started again with `given`."""
        self.assertEqual(self.say("quit", wait=30), "")
        self.driver.wait(10)
        self.processes.append(self.driver)
        self.driver = None
        self.start_driver(**given)

    def looked(self):
        """Once the lease's thread has looked (and taken away what an earlier run left): it says off until then."""
        self.poll(lambda: self.state()[0] != "off", 10, "the lease's first look")

    def say(self, line, wait=60):
        self.driver.stdin.write(line + "\n")
        self.driver.stdin.flush()
        ready, _, _ = select.select([self.driver.stdout], [], [], wait)
        self.assertTrue(ready, f"no answer to {line}")
        return self.driver.stdout.readline().strip()

    def need(self, ms, stop=False):
        """need() as the manager asks it: (held, milliseconds it took)."""
        answer = self.say(f"need {ms}" + (" stop" if stop else ""), wait=ms / 1000 + 30).split()
        self.assertEqual(answer[0], "need", answer)
        return answer[1] == "yes", int(answer[2])

    def state(self):
        return self.say("state").split()[1:]

    def wait_for(self, name, seconds):
        """The seconds until the lease's state is `name`; fails after `seconds`."""
        return self.poll(lambda: self.state()[0] == name, seconds, f"the lease {name} (now {self.state()})")

    def log(self):
        return (self.work / "driver.log").read_text()

    def serve(self, first="192.168.2.100", last="192.168.2.110", mask="255.255.255.0", router="192.168.2.1", device="c0"):
        conf = self.work / "udhcpd.conf"
        conf.write_text(f"start {first}\nend {last}\ninterface {device}\nlease_file {self.work}/leases\npidfile {self.work}/udhcpd.pid\n"
                        f"opt subnet {mask}\nopt router {router}\nopt dns {router}\nopt lease 600\n")
        (self.work / "leases").touch()
        return self.background(self.pc, str(self.bin / "udhcpd"), "-f", str(conf))

    def sharing(self):
        """The computer as one that shares its internet: 192.168.2.1/24 alone, with its DHCP server."""
        self.inside(self.pc, "ip addr flush dev c0 && ip addr add 192.168.2.1/24 dev c0")
        return self.serve()

    def plain_computer(self, talks=True):
        """The computer as one that does not: 192.168.155.3 from the MPC's server, and (`talks`) talking to the MPC,
        which leaves the MPC an ARP entry for it."""
        self.inside(self.pc, "ip addr flush dev c0 && ip addr add 192.168.155.3/28 dev c0"
                    + (" && ping -c 1 -W 2 192.168.155.1" if talks else ""))

    def stops_sharing(self, server):
        """Internet sharing turned off: the server and 192.168.2.1 gone, the computer back in the MPC's range."""
        server.kill()
        server.wait()
        self.plain_computer(talks=False)

    def asleep(self, server):
        """The computer suspended: it answers nothing (no ARP, its DHCP server stopped), and the cable keeps its carrier
        (the MPC's USB gadget does not drop it for a host's suspend)."""
        self.inside(self.pc, "ip link set c0 arp off")
        server.send_signal(signal.SIGSTOP)

    def awake(self, server):
        self.inside(self.pc, "ip link set c0 arp on")
        server.send_signal(signal.SIGCONT)

    def other_device(self, address):
        """A device the computer bridges to, at `address` in the MPC's range (from the MPC's own server), which talks to
        the MPC: its own namespace, its own hardware address."""
        self.sh(["ip", "netns", "add", self.other])
        self.addCleanup(subprocess.run, ["ip", "netns", "del", self.other], capture_output=True)
        self.inside(self.pc, f"ip link add o0 link c0 type macvlan mode bridge && ip link set o0 netns {self.other}")
        self.inside(self.other, f"ip link set lo up && ip link set o0 up && ip addr add {address}/28 dev o0"
                                " && ping -c 1 -W 2 192.168.155.1")

    def hardware(self, ns, device):
        return self.inside(ns, f"cat /sys/class/net/{device}/address").strip()

    def neighbour(self, address):
        """The MPC's kernel's entry for `address`: its hardware address and state."""
        words = self.inside(self.mpc, f"ip neigh show {address} dev m0").split()
        return (words[words.index("lladdr") + 1] if "lladdr" in words else "", words[-1] if words else "")

    def mpc_network(self):
        """What the MPC's namespace has: its addresses and routes (every table), and its resolver's file."""
        return (self.inside(self.mpc, "ip -4 addr show; ip -6 addr show; ip -4 route show table all; ip -6 route show table all")
                + Path("/etc/resolv.conf").read_text())

    def ours(self):
        """The lease's address and route as the MPC's namespace has them."""
        address = self.inside(self.mpc, "ip -4 -o addr show dev m0 label m0:melodee")
        route = self.inside(self.mpc, "ip -4 route show default proto 77 metric 2048")
        return address.strip(), route.strip()

    def sniff(self, seconds, ns=None, device="c0"):
        p = self.background(ns or self.pc, sys.executable, "-c", SNIFF, device, str(seconds))
        self.assertEqual(p.stdout.readline().strip(), "counting")
        return p

    def heard(self, sniffer, seconds):
        out, _ = sniffer.communicate(timeout=seconds + 30)
        return json.loads(out.strip().splitlines()[-1])

    def ask_page(self, ns, address):
        """What the driver's page answers a request from namespace `ns` to `address`."""
        return self.sh(["ip", "netns", "exec", ns, sys.executable, "-c", ASK_PAGE, address, str(PAGE)]).strip()

    def ask_name(self, from_address):
        return self.sh(["ip", "netns", "exec", self.pc, sys.executable, "-c", ASK_NAME, from_address]).split()

    def udhcpc_running(self):
        for entry in Path("/proc").iterdir():
            try:
                words = (entry / "cmdline").read_bytes().split(b"\0")
            except OSError:
                continue
            if words and words[0].endswith(b"udhcpc") and str(self.run_folder).encode() in b" ".join(words) and alive(entry.name):
                return int(entry.name)
        return 0

    def held(self):
        self.assertEqual(self.need(20000)[0], True, self.log()[-2000:])
        return self.state()[1]

    def mpc_server(self):
        """The MPC's own DHCP server (systemd-networkd's) in its range, 192.168.155.2 to .14, in its namespace."""
        conf = self.work / "mpc-udhcpd.conf"
        conf.write_text(f"start 192.168.155.2\nend 192.168.155.14\ninterface m0\nlease_file {self.work}/mpc-leases\n"
                        f"pidfile {self.work}/mpc-udhcpd.pid\nopt subnet 255.255.255.240\nopt lease 3600\n")
        (self.work / "mpc-leases").touch()
        return self.background(self.mpc, str(self.bin / "udhcpd"), "-f", str(conf))

    def computer(self, asks=True):
        """The computer as a Mac after it stops sharing (COMPUTER): it keeps no address on the cable, and asks the MPC's
        server for one only when the cable's link goes down and up (`asks`; False, it asks nothing). Each change of the
        link it sees is in changes()."""
        self.record = self.work / "link-changes"
        script = self.work / "computer.sh"
        script.write_text('#!/bin/sh\ncase "$1" in bound|renew)\n'
                          '    ip addr flush dev "$interface" && ip addr add "$ip/$mask" dev "$interface" ;;\nesac\n')
        script.chmod(0o755)
        p = self.background(self.pc, sys.executable, "-c", COMPUTER, "c0", str(self.record), str(self.bin / "udhcpc"),
                            str(script) if asks else "-")
        self.assertEqual(p.stdout.readline().strip(), "watching")

    def changes(self):
        """The changes of the cable's link the computer saw: ("down" or "up", its time.monotonic()), in turn."""
        if not self.record.exists():
            return []
        return [(kind, float(at)) for kind, at in (line.split() for line in self.record.read_text().splitlines())]

    def reached(self):
        """Whether the computer reaches 192.168.155.1: one ping."""
        return self.inside(self.pc, "ping -c 1 -W 1 192.168.155.1 >/dev/null 2>&1 && echo up", check=False).strip() == "up"

    def computer_address(self):
        words = self.inside(self.pc, "ip -4 -o addr show dev c0").split()
        return words[words.index("inet") + 1].split("/")[0] if "inet" in words else ""

    def mpc_link_up(self):
        """Whether the MPC's end of the cable is up (IFF_UP)."""
        shown = self.inside(self.mpc, "ip -o link show m0")
        return "UP" in shown.split("<", 1)[1].split(">", 1)[0].split(",")

    def guard(self):
        """The shell the lease starts just before it turns the link off, which brings the link up should Melodee end
        meanwhile (its command line names it melodee-relink): its pid, else 0."""
        for entry in Path("/proc").iterdir():
            try:
                words = (entry / "cmdline").read_bytes().split(b"\0")
            except OSError:
                continue
            if b"melodee-relink" in words and alive(entry.name):
                return int(entry.name)
        return 0

    def session(self, leader):
        """The processes of session `leader` still running (the guard's own: it starts one): their pids."""
        out = []
        for entry in Path("/proc").iterdir() if leader else []:
            try:
                stat = (entry / "stat").read_text()
            except OSError:
                continue
            fields = stat[stat.rindex(")") + 2:].split()
            if int(fields[3]) == leader and fields[0] != "Z":
                out.append(int(entry.name))
        return out

    def files_of(self, pids):
        """What each of `pids` holds open: {pid: {fd: target}}."""
        out = {}
        for pid in pids:
            try:
                out[pid] = {int(fd.name): os.readlink(fd) for fd in Path(f"/proc/{pid}/fd").iterdir()}
            except OSError:
                pass
        return out

    def link_off_after_sharing(self):
        """A lease held, then sharing turned off leaving the computer no address: the link off, once the lease has
        ended (as test_sharing_turned_off_leaving_the_computer_no_address has it)."""
        server = self.sharing()
        self.start_driver()
        self.held()
        server.kill()
        server.wait()
        self.inside(self.pc, "ip addr flush dev c0")
        self.poll(lambda: not self.mpc_link_up(), ENDED + 2 + POLICY + SLACK, "the link turned off")
        return time.monotonic()

    def ended_by_need(self, server):
        """A lease held (by need(), the driver started with no looks of its own), then sharing turned off leaving the
        computer no address, and need() asked: its look unanswered ends the lease, and the look that decides follows
        its ask at once."""
        self.held()
        server.kill()
        server.wait()
        self.inside(self.pc, "ip addr flush dev c0")
        self.assertFalse(self.need(20000)[0])

    def in_force(self):
        """What networkd's stand-in has in force: {"policy": ActivationPolicy, "dropins": [the drop-ins it read]}."""
        return json.loads((self.networkd_state / "state").read_text())

    def networkd_said(self):
        journal = self.networkd_state / "journal"
        return journal.read_text() if journal.exists() else ""

    def calls(self):
        """networkctl as the lease ran it, each call's words."""
        calls = self.networkd_state / "calls"
        return calls.read_text().splitlines() if calls.exists() else []

    def networkd_as_it_was(self, folder_stays=False, within=2 * TAKES + SLACK):
        """networkd's own setting in force again (always-up, the lease's drop-in not read) `within` seconds, the drop-in
        gone, and its folder with it unless it was there before (`folder_stays`)."""
        ours = self.drop_ins / DROP_IN
        self.poll(lambda: self.in_force()["policy"] == "always-up" and str(ours) not in self.in_force()["dropins"],
                  within, f"networkd's own setting in force again (now {self.in_force()})")
        self.assertFalse(ours.exists())
        self.assertEqual(ours.parent.exists(), folder_stays)

    def watch_arp(self, sender):
        """ARP_WATCH on the computer's end: requests from `sender`, read with arp_requests()."""
        p = subprocess.Popen(["ip", "netns", "exec", self.pc, sys.executable, "-c", ARP_WATCH, "c0", sender],
                             stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        self.processes.append(p)
        self.arp_text = b""
        self.assertEqual(self.arp_requests(p, 1, 10), [["watching"]])
        return p

    def arp_requests(self, p, count, seconds):
        """The next `count` lines `p` prints, each as its words, read as they come; fails after `seconds`."""
        lines, until = [], time.monotonic() + seconds
        while len(lines) < count:
            while b"\n" in self.arp_text and len(lines) < count:
                line, self.arp_text = self.arp_text.split(b"\n", 1)
                lines.append(line.decode().split())
            if len(lines) == count:
                break
            left = until - time.monotonic()
            self.assertGreater(left, 0, f"{count} ARP requests not within {seconds:g} s: {lines}")
            ready, _, _ = select.select([p.stdout], [], [], left)
            if ready:
                chunk = os.read(p.stdout.fileno(), 4096)
                self.assertTrue(chunk, "the watcher ended")
                self.arp_text += chunk
        return lines

    # ------------------------------------------------------------------ the lease

    def test_lease_held_beside_the_own_address(self):
        self.sharing()
        nowhere = str(self.work / "nowhere")  # where the MPC has none: the next place is looked at (/sbin, /bin)
        self.start_driver(every=600, router=600, udhcpc=f"{nowhere}/udhcpc,{self.bin}/udhcpc", ip=f"{nowhere}/ip,{self.bin}/ip")
        address = self.held()
        name, address, dns = self.state()
        self.assertEqual(name, "held")
        self.assertTrue(address.startswith(LEASED), address)
        self.assertEqual(dns, "192.168.2.1")
        self.assertEqual(self.say("names"), "names 192.168.2.1")  # libcurl asks the lease's server
        shown = self.inside(self.mpc, "ip -4 -o addr show dev m0")
        self.assertIn("inet 192.168.155.1/28", shown)  # the MPC's own address stays, and its route
        self.assertIn(f"inet {address}/24", shown)
        self.assertIn("192.168.155.0/28 dev m0 proto kernel", self.inside(self.mpc, "ip -4 route"))
        self.assertEqual(self.ours()[0].split()[3], f"{address}/24")
        self.assertIn("default via 192.168.2.1 dev m0", self.ours()[1])  # as ours() asks: protocol 77, metric 2048
        held, took = self.need(5000)  # held, its router answering: at once
        self.assertTrue(held)
        self.assertLess(took, 1500)
        self.assertEqual(self.inside(self.pc, f"ping -c 1 -W 2 {address} >/dev/null && echo up").strip(), "up")

    def test_who_may_ask_while_the_lease_changes(self):
        # The web page answers the computer joined by the cable alone (WebApp::only_from(), from UsbLease::may_ask()).
        always = {"127.0.0.1": "yes", "192.168.155.17": "no", "192.168.2.50": "no", "10.0.0.1": "no", "0.0.0.0": "no"}
        own = {"192.168.155.3": "yes", "192.168.155.14": "yes"}  # no lease: one cable, one computer
        server = self.sharing()
        self.start_driver(every=EVERY)
        for peer, answer in {**always, **own, "192.168.2.1": "no"}.items():  # no lease yet: no router
            self.assertEqual(self.say(f"peer {peer}"), f"peer {answer}", peer)
        self.held()
        # The lease's router: the computer itself. In the MPC's range, no one the MPC has no hardware address for (each
        # refused for now: the lease looks at its router, which answers).
        for peer, answer in {**always, "192.168.155.3": "checking", "192.168.155.14": "checking", "192.168.2.1": "yes"}.items():
            self.assertEqual(self.say(f"peer {peer}"), f"peer {answer}", peer)
        self.stops_sharing(server)
        self.poll(lambda: self.state()[0] != "held", ENDED + SLACK, "the lease ended")
        for peer, answer in {**always, **own, "192.168.2.1": "no"}.items():
            self.assertEqual(self.say(f"peer {peer}"), f"peer {answer}", peer)

    def test_in_the_own_range_only_the_computer_passes_while_a_lease_is_held(self):
        # The computer shares its internet and keeps an address in the MPC's range too; another device it bridges to
        # took one from the MPC's own server. With a lease held, only the computer passes there, by its hardware
        # address: the router's.
        self.sharing()
        self.inside(self.pc, "ip addr add 192.168.155.3/28 dev c0 && ping -c 1 -W 2 192.168.155.1")
        self.other_device("192.168.155.9")
        self.assertNotEqual(self.hardware(self.other, "o0"), self.hardware(self.pc, "c0"))
        self.start_driver(every=EVERY)
        for peer in ("192.168.155.3", "192.168.155.9", "192.168.155.14"):  # no lease: the whole range
            self.assertEqual(self.say(f"peer {peer}"), "peer yes", peer)
        self.held()  # asked by need(): someone answers in the range, so no look asks
        # Just after the lease began: the router's hardware address is known before its address is added.
        self.assertEqual(self.say("peer 192.168.155.3"), "peer yes")
        self.assertEqual(self.say("peer 192.168.155.9"), "peer checking")  # a hardware address of its own
        self.assertEqual(self.say("peer 192.168.155.14"), "peer checking")  # none known
        self.assertEqual(self.say("peer 192.168.2.1"), "peer yes")
        # The computer's entry gone stale (its hardware address kept, the kernel's to check again): it still passes.
        mac = self.hardware(self.pc, "c0")
        self.inside(self.mpc, f"ip neigh change 192.168.155.3 dev m0 lladdr {mac} nud stale")
        self.assertEqual(self.neighbour("192.168.155.3"), (mac, "STALE"))
        self.assertEqual(self.say("peer 192.168.155.3"), "peer yes")
        # The router's hardware address is the lease's own (its ARP answers), not the kernel's: the kernel's entry for
        # it changed to another's lets no one else in.
        other = self.hardware(self.other, "o0")
        self.inside(self.mpc, f"ip neigh replace 192.168.2.1 dev m0 lladdr {other} nud stale")
        self.assertEqual(self.say("peer 192.168.155.9"), "peer checking")
        self.assertEqual(self.say("peer 192.168.155.3"), "peer yes")
        self.assertEqual(self.state()[0], "held")  # its router answered each look the refusals asked for
        # The lease gone with the cable: the whole range again.
        self.inside(self.pc, "ip link set c0 down")
        self.wait_for("no_cable", 5)
        for peer in ("192.168.155.3", "192.168.155.9", "192.168.155.14"):
            self.assertEqual(self.say(f"peer {peer}"), "peer yes", peer)

    def test_sharing_turned_off_on_a_bridge_of_its_own(self):
        # As macOS shares: the USB interface (c0) a port of a bridge with a hardware address of its own, which holds
        # 192.168.2.1 and the DHCP server. Turned off while plugged in, the bridge goes and the computer takes an address
        # in the MPC's range on c0's own hardware address. Its first request is refused for now, the lease looks at its
        # router at once, finds it gone and ends; a request a few seconds later is served.
        self.inside(self.pc, f"ip link add br0 type bridge && ip link set br0 address {BRIDGE} && ip link set c0 master br0"
                             " && ip link set br0 up && ip addr add 192.168.2.1/24 dev br0")
        self.settled()
        self.computer(asks=False)
        server = self.serve(device="br0")
        self.start_driver(every=600, router=600)  # no look of its own meanwhile: what ends the lease is the refusal
        self.assertEqual(self.say(f"serve {PAGE}"), "serving")
        address = self.held()
        self.assertNotEqual(self.hardware(self.pc, "br0"), self.hardware(self.pc, "c0"))
        self.assertEqual(self.ask_page(self.pc, address), "yes")  # the computer as it shares: the router
        server.kill()
        server.wait()
        self.inside(self.pc, "ip link del br0 && ip addr add 192.168.155.3/28 dev c0")
        self.assertEqual(self.ask_page(self.pc, "192.168.155.1"), "checking")
        # One look at the router (three ARP requests a second apart), unanswered, ends the lease.
        took = self.poll(lambda: self.ask_page(self.pc, "192.168.155.1") == "yes", 3 + 2 + SLACK, "served")
        self.assertGreater(took, 2, "served before the router's look could end")
        # The page may answer as the lease's end begins (the router let go first), a moment before its state says so.
        self.poll(lambda: self.state()[0] != "held", 1, "the lease ended")
        self.assertEqual(self.ours(), ("", ""))
        # Ended by a refusal: the look after finds the one refused in the MPC's range, and leaves the link alone.
        time.sleep(1 + DOWN + SLACK)
        self.assertEqual(self.changes(), [])
        self.assertNotIn(RELINKED, self.log())

    def test_sharing_turned_off_leaving_the_computer_no_address(self):
        # As a Mac stops sharing: its bridge and server go, and it is left with no address on the cable, asking for one
        # only when the link goes down and up (the brief of task 8D). Once its lease has ended and no one answers in
        # the MPC's range, the lease turns the link off and on, once: the computer asks the MPC's own server, and
        # 192.168.155.1 and melodee.local answer it again, with nothing pressed. systemd-networkd, which raises a link
        # taken down at once (always-up), is told to leave it down first, and has its own setting back after.
        self.mpc_server()
        self.computer()
        server = self.sharing()
        self.start_driver()
        self.assertEqual(self.say("mdns"), "mdns ok")
        address = self.held()
        time.sleep(ROUTER + 1)  # held, its router answering each look: the link left alone
        self.assertEqual(self.changes(), [])
        self.assertEqual(self.state()[:2], ["held", address])
        server.kill()
        server.wait()
        self.inside(self.pc, "ip addr flush dev c0")
        self.assertFalse(self.reached())
        start = time.monotonic()
        self.poll(lambda: any(said in self.log() for said in (RELINKED, REFUSED, RAISED)), ENDED + 2 + POLICY + SLACK,
                  "the link turned off")
        self.assertNotIn(REFUSED, self.log())
        self.assertNotIn(RAISED, self.log())
        self.assertNotIn("forcing link up", self.networkd_said())
        self.poll(self.reached, REACHED - (time.monotonic() - start), "192.168.155.1 answering the computer")
        took = time.monotonic() - start
        seen = self.changes()
        self.assertEqual([kind for kind, _ in seen], ["down", "up"], seen)
        self.assertGreater(seen[1][1] - seen[0][1], DOWN - 0.5, seen)
        self.assertLess(seen[1][1] - seen[0][1], DOWN + 1.5, seen)
        mine = self.computer_address()
        self.assertTrue(mine.startswith("192.168.155."), mine)
        self.poll(lambda: self.ask_name(mine) == ["192.168.155.1", "192.168.155.1"], 10, "melodee.local answered")
        self.assertEqual(self.log().count(RELINKED), 1, self.log())
        self.assertLess(took, REACHED)
        self.assertEqual(self.guard(), 0)  # what would have brought the link up is gone with the cycle
        self.networkd_as_it_was()
        self.assertEqual(self.calls().count("reload"), 2)  # told before, and after
        # Once: the computer answering in the range, the looks after leave the link alone.
        time.sleep(EVERY + 2)
        self.assertEqual(len(self.changes()), 2, self.changes())
        self.assertEqual(self.state()[0], "none")
        self.assertEqual(self.calls().count("reload"), 2)
        # Sharing turned on again: a lease again, as for sharing turned on while plugged in.
        self.sharing()
        self.wait_for("held", PROMISED + SLACK)
        self.assertTrue(self.state()[1].startswith(LEASED))
        self.assertEqual(len(self.changes()), 2, self.changes())

    def test_the_link_is_left_alone_while_the_computer_answers_in_the_range(self):
        # Sharing turned off, the computer at once in the MPC's range (as Windows and Linux are, and a Mac that keeps
        # its address): the lease ends, and the look after finds it there.
        self.computer(asks=False)
        server = self.sharing()
        self.start_driver()
        self.held()
        self.stops_sharing(server)
        self.poll(lambda: self.state()[0] != "held", ENDED + SLACK, "the lease ended")
        time.sleep(EVERY + 2)
        self.assertEqual(self.changes(), [])
        self.assertNotIn(RELINKED, self.log())

    def test_the_link_is_left_alone_for_a_computer_that_never_shared(self):
        # No lease ever held, so none ended: a computer with no address at all (each look asks it by DHCP), then one
        # in the MPC's range.
        self.computer()
        self.start_driver()
        sniffer = self.sniff(2 * EVERY + 2)
        self.assertGreaterEqual(len(self.heard(sniffer, 2 * EVERY + 2)["dhcp"]), 2)
        self.plain_computer()
        time.sleep(EVERY + 2)
        self.assertEqual(self.changes(), [])
        self.assertNotIn(RELINKED, self.log())

    def test_networkd_is_told_to_leave_the_link_down_meanwhile(self):
        # systemd-networkd raises a link taken down at once (always-up) and reads drop-ins only at a reload: the lease's
        # own (ActivationPolicy=manual, readable by networkd's user though the driver's umask is 077) is in force, as
        # networkd answers, before the link goes down; once it is up again the drop-in and the folder made for it are
        # gone and networkd's own setting is back in force. Nothing is left running or written. As after a fresh start,
        # when nothing has made /run/systemd/network yet: the lease makes it, readable by networkd's user.
        self.drop_ins.rmdir()
        self.computer(asks=False)
        off = self.link_off_after_sharing()
        ours = self.drop_ins / DROP_IN
        self.assertEqual(ours.read_text(), "[Link]\nActivationPolicy=manual\n")
        self.assertEqual(stat.S_IMODE(ours.stat().st_mode), 0o644)
        self.assertEqual(stat.S_IMODE(ours.parent.stat().st_mode), 0o755)
        self.assertEqual(stat.S_IMODE(self.drop_ins.stat().st_mode), 0o755)
        self.assertEqual(self.in_force(), {"policy": "manual", "dropins": [str(ours)]})
        self.assertEqual(self.calls().count("reload"), 1)
        self.assertTrue((self.run_folder / "down").exists())
        self.poll(self.mpc_link_up, DOWN + SLACK, "the link on again")
        self.assertGreater(time.monotonic() - off, DOWN - 0.5)
        self.networkd_as_it_was()
        self.assertEqual(self.calls().count("reload"), 2)
        self.assertNotIn("forcing link up", self.networkd_said())
        self.assertEqual(self.networkd_said().count("Reconfiguring"), 2, self.networkd_said())
        self.assertEqual([kind for kind, _ in self.changes()], ["down", "up"])
        self.poll(lambda: not (self.run_folder / "down").exists(), 1, "run/down gone")
        self.assertEqual(self.guard(), 0)
        self.assertEqual(self.log().count(RELINKED), 1, self.log())

    def test_stop_while_the_link_is_off_turns_it_on(self):
        # stop() while the link is off turns it on at once, gives networkd its own setting back, and leaves nothing
        # running.
        self.link_off_after_sharing()
        start = time.monotonic()
        self.assertEqual(self.say("stop"), "stopped")
        self.assertLess(time.monotonic() - start, 2)
        self.assertTrue(self.mpc_link_up())
        self.assertEqual(sorted(p.name for p in self.run_folder.iterdir()), ["udhcpc.log"])
        self.assertEqual(self.guard(), 0)
        self.assertEqual(self.calls().count("reload"), 2)
        self.networkd_as_it_was()

    def test_the_link_comes_up_by_itself_when_melodee_is_killed_meanwhile(self):
        # Melodee killed while the link is off (a crash, SIGKILL; the MPC's unit does not start it again): the guard it
        # started first, which outlives it, turns the link on when the five seconds are over, takes its drop-in away and
        # reloads networkd. It holds none of Melodee's files and leaves nothing running; the next start finds the link
        # on and says nothing of it.
        off = self.link_off_after_sharing()
        guard = self.guard()
        files = self.files_of(self.session(guard))
        self.driver.send_signal(signal.SIGKILL)
        self.assertEqual(self.driver.wait(5), -signal.SIGKILL)
        self.poll(self.mpc_link_up, GUARD + SLACK, "the link on again by itself")
        self.assertGreater(time.monotonic() - off, DOWN - 1)
        self.assertTrue(guard)
        self.assertTrue(files and all(fds and set(fds.values()) == {"/dev/null"} for fds in files.values()), files)
        self.networkd_as_it_was()
        self.poll(lambda: not self.session(guard), 2, "the guard gone")
        self.assertIn("inet 192.168.155.1/28", self.inside(self.mpc, "ip -4 -o addr show dev m0"))
        self.assertTrue((self.run_folder / "down").exists())  # Melodee's own record, for the next start
        self.start_driver()
        self.looked()
        self.assertFalse((self.run_folder / "down").exists())
        self.assertNotIn("left the link down", self.log())  # it was on: nothing to say
        self.assertNotIn("left systemd-networkd", self.log())
        self.networkd_as_it_was()

    def test_the_link_comes_up_at_once_as_systemd_stops_the_unit(self):
        # Melodee ended while the link is off, systemd stops its unit: SIGTERM (and SIGCONT) to each process left in
        # its control group. The guard turns the link on then, at once, gives networkd its own setting back, and ends:
        # the stop is not held up.
        self.link_off_after_sharing()
        guard = self.guard()
        self.driver.send_signal(signal.SIGKILL)
        self.assertEqual(self.driver.wait(5), -signal.SIGKILL)
        for pid in self.session(guard):
            os.kill(pid, signal.SIGTERM)
            os.kill(pid, signal.SIGCONT)
        self.poll(self.mpc_link_up, 1, "the link on as the unit stops")
        self.poll(lambda: not self.session(guard), 1, "the guard gone")
        self.networkd_as_it_was()

    def test_the_next_start_turns_on_a_link_left_off(self):
        # Melodee and its guard both killed (SIGKILL to the whole control group): the link stays off, networkd told to
        # leave it so, until the next start, which turns it on, gives networkd its own setting back and says so. Then
        # Melodee killed alone and started again at once: the next start does it, and the guard of the run before,
        # doing it again, does no harm and ends.
        self.link_off_after_sharing()
        guard = self.guard()
        self.driver.send_signal(signal.SIGKILL)
        self.assertEqual(self.driver.wait(5), -signal.SIGKILL)
        for pid in self.session(guard):
            os.kill(pid, signal.SIGKILL)
        time.sleep(GUARD + 1)
        self.assertFalse(self.mpc_link_up())  # nothing else turns it on
        self.assertEqual(self.in_force()["policy"], "manual")
        self.start_driver()
        self.poll(self.mpc_link_up, 5, "the link on again at the next start")
        self.looked()
        self.networkd_as_it_was()
        self.assertEqual(self.log().count("left the link down: up again"), 1, self.log())
        self.assertEqual(self.log().count("left systemd-networkd told to leave the link down"), 1, self.log())
        self.assertFalse((self.run_folder / "down").exists())
        self.say("quit")
        self.driver.wait(10)
        self.processes.append(self.driver)
        self.driver = None
        self.link_off_after_sharing()
        guard = self.guard()
        self.driver.send_signal(signal.SIGKILL)
        self.assertEqual(self.driver.wait(5), -signal.SIGKILL)
        self.start_driver()
        self.poll(self.mpc_link_up, 2, "the link on again at the next start")
        self.assertTrue(self.session(guard))  # the guard still there
        self.networkd_as_it_was()
        self.poll(lambda: not self.session(guard), GUARD + SLACK, "the guard gone")
        self.assertTrue(self.mpc_link_up())
        self.assertIn("inet 192.168.155.1/28", self.inside(self.mpc, "ip -4 -o addr show dev m0"))
        self.assertEqual(self.log().count("left the link down: up again"), 2, self.log())
        self.networkd_as_it_was()

    def test_a_link_that_will_not_go_down_is_left_as_it_is(self):
        # `ip link set usb0 down` failing: the failure said, not "the link goes down"; nothing changed, nothing left
        # running, and no five seconds waited (the next ask, for need(), goes at once).
        wrapper = self.work / "ip-no-down"
        wrapper.write_text('#!/bin/sh\n[ "$1 $2 $4" = "link set down" ] && { echo "ip: refused" >&2; exit 2; }\n'
                           f'exec {self.bin}/ip "$@"\n')
        wrapper.chmod(0o755)
        self.computer(asks=False)
        server = self.sharing()
        self.start_driver(ip=str(wrapper))
        self.held()
        server.kill()
        server.wait()
        self.inside(self.pc, "ip addr flush dev c0")
        self.poll(lambda: REFUSED in self.log(), ENDED + 2 + POLICY + SLACK, "the failure said")
        sniffer = self.sniff(4)
        self.assertFalse(self.need(3000)[0])
        dhcp = self.heard(sniffer, 4)["dhcp"]
        self.assertTrue(dhcp and dhcp[0] < 2, dhcp)
        self.assertIn("ended with 2", self.log())
        self.assertNotIn(RELINKED, self.log())
        self.assertNotIn(RAISED, self.log())
        self.assertEqual(self.changes(), [])
        self.assertTrue(self.mpc_link_up())
        self.assertEqual(self.guard(), 0)
        self.assertFalse((self.run_folder / "down").exists())
        self.networkd_as_it_was()  # it was told, and is told again
        self.assertEqual(self.calls().count("reload"), 2)

    def test_a_link_raised_again_by_another_is_said_so(self):
        # networkd there, but no networkctl to tell it with: the link taken down (ip ends with 0) is raised again by
        # networkd at once. What is logged says so, not that it would not go down; nothing is left.
        self.computer(asks=False)
        server = self.sharing()
        self.start_driver(every=600, router=600, networkctl=False)
        self.ended_by_need(server)
        self.poll(lambda: RAISED in self.log(), 1 + DOWN + SLACK, "said so")
        self.assertIn("forcing link up", self.networkd_said())
        self.assertNotIn(REFUSED, self.log())
        self.assertTrue(self.mpc_link_up())
        self.poll(lambda: not (self.run_folder / "down").exists(), 1, "run/down gone")
        self.assertEqual(self.guard(), 0)
        self.assertEqual(self.calls(), [])
        self.assertEqual(list(self.drop_ins.iterdir()), [])

    def test_without_networkd_the_link_goes_down_and_up_as_before(self):
        # No networkd answering (its networkctl there, no daemon behind it), then no networkctl at all: the link goes
        # down for the pause and up again as it always did, its guard as soon as it does, and nothing is written in
        # networkd's folder.
        self.mpc_server()
        self.computer()
        for networkctl in (True, False):
            server = self.sharing()
            if networkctl:
                self.start_driver(every=600, router=600, networkd=False)
            else:
                self.restart_driver(every=600, router=600, networkd=False, networkctl=False)
            before = len(self.changes())
            self.ended_by_need(server)
            self.poll(lambda: not self.mpc_link_up(), 1 + 1 + SLACK, "the link turned off")
            guard = self.guard()
            self.assertTrue(guard)
            self.poll(self.reached, DOWN + 5 + SLACK, "192.168.155.1 answering the computer")
            self.assertEqual([kind for kind, _ in self.changes()[before:]], ["down", "up"], self.changes())
            self.assertEqual(self.guard(), 0)
            self.assertEqual(list(self.drop_ins.iterdir()), [])
            self.assertEqual(self.calls(), ["--json=short status m0"])  # asked once, in the first round alone
        self.assertEqual(self.log().count(RELINKED), 2, self.log())
        self.assertNotIn(RAISED, self.log())

    def test_the_guard_of_a_link_without_networkd_comes_sooner(self):
        # With no networkd to tell, the guard brings the link up the pause and a second after it went down, as before.
        server = self.sharing()
        self.start_driver(every=600, router=600, networkd=False, networkctl=False)
        self.ended_by_need(server)
        self.poll(lambda: not self.mpc_link_up(), 1 + 1 + SLACK, "the link turned off")
        off = time.monotonic()
        self.driver.send_signal(signal.SIGKILL)
        self.assertEqual(self.driver.wait(5), -signal.SIGKILL)
        self.poll(self.mpc_link_up, GUARD_PLAIN + SLACK, "the link on again by itself")
        self.assertGreater(time.monotonic() - off, DOWN - 1)

    def test_a_drop_in_of_anothers_is_kept(self):
        # networkd's folder for usb0's .network is there already, with a drop-in of another's: the lease's own goes
        # beside it, networkd reads both, and only the lease's goes away; the folder stays, and stays the next time,
        # when it is there and empty.
        folder = (self.drop_ins / DROP_IN).parent
        folder.mkdir(mode=0o755)
        theirs = folder / "10-theirs.conf"
        theirs.write_text("[Link]\nRequiredForOnline=no\n")
        theirs.chmod(0o644)
        before = theirs.stat()
        self.mpc_server()
        self.computer()
        for round in range(2):
            server = self.sharing()
            if round == 0:
                self.start_driver(every=600, router=600)
            self.ended_by_need(server)
            self.poll(lambda: not self.mpc_link_up(), 1 + 1 + SLACK, "the link turned off")
            read = [str(theirs), str(self.drop_ins / DROP_IN)] if round == 0 else [str(self.drop_ins / DROP_IN)]
            self.assertEqual(self.in_force(), {"policy": "manual", "dropins": read})
            self.poll(self.reached, DOWN + 5 + SLACK, "192.168.155.1 answering the computer")
            self.networkd_as_it_was(folder_stays=True)
            if round == 0:
                after = theirs.stat()
                self.assertEqual(theirs.read_text(), "[Link]\nRequiredForOnline=no\n")
                self.assertEqual((after.st_ino, after.st_mode, after.st_mtime_ns), (before.st_ino, before.st_mode, before.st_mtime_ns))
                self.assertEqual(self.in_force()["dropins"], [str(theirs)])
                theirs.unlink()
            else:
                self.assertEqual(list(folder.iterdir()), [])
        self.assertEqual(self.log().count(RELINKED), 2, self.log())

    def test_networkd_whose_answer_never_says_manual_is_waited_for_two_seconds(self):
        # A drop-in of another's that networkd reads after the lease's sets always-up again, so its answer never says
        # manual: the lease looks at it again and again for POLICY s from the reload, then says so once, takes its own
        # drop-in away (networkd reloaded, as it read it) and leaves the link alone. The other's stays.
        folder = (self.drop_ins / DROP_IN).parent
        folder.mkdir(mode=0o755)
        theirs = folder / "zz-theirs.conf"
        theirs.write_text("[Link]\nActivationPolicy=always-up\n")
        theirs.chmod(0o644)
        self.computer(asks=False)
        server = self.sharing()
        self.start_driver(every=600, router=600)
        self.ended_by_need(server)
        self.poll(lambda: "could not be told" in self.log(), 1 + 1 + POLICY + SLACK, "said so")
        self.assertIn("could not be told to leave the link down (its answer still ActivationPolicy=always-up"
                      f" {POLICY:g} s after the reload): the link is left as it is", self.log())
        self.assertGreater(self.calls().count("--json=short status m0"), 3)  # looked at again and again, not once
        self.poll(lambda: not (self.run_folder / "down").exists(), 1, "run/down gone")
        self.assertEqual(self.calls().count("reload"), 2)
        self.networkd_as_it_was(folder_stays=True)
        self.assertEqual(self.in_force()["dropins"], [str(theirs)])
        self.assertEqual(theirs.read_text(), "[Link]\nActivationPolicy=always-up\n")
        self.assertEqual(self.changes(), [])
        self.assertTrue(self.mpc_link_up())
        self.assertEqual(self.guard(), 0)
        self.assertNotIn(RELINKED, self.log())

    def test_networkd_that_will_not_reload(self):
        # networkctl reload refused before the link goes down: said once (for two leases ended so), the link left alone
        # and nothing left in networkd's folder. Refused as the drop-in goes away, after the pause: the link comes up all
        # the same, and the reload is tried again every two seconds, said once, until networkd takes it.
        self.computer(asks=False)
        refused = self.networkd_state / "reload-fails"
        refused.touch()
        for round in range(2):
            server = self.sharing()
            if round == 0:
                self.start_driver(every=600, router=600)
            self.ended_by_need(server)
            self.poll(lambda: self.calls().count("reload") == round + 1, 1 + 1 + SLACK, "networkd asked to reload")
            self.poll(lambda: not (self.run_folder / "down").exists(), 1, "run/down gone")
            self.assertTrue(self.mpc_link_up())
            self.assertEqual(self.changes(), [])
            self.assertEqual(self.guard(), 0)
            self.assertEqual(list(self.drop_ins.iterdir()), [])
            self.assertEqual(self.in_force()["policy"], "always-up")
        self.assertEqual(self.log().count("could not be told to leave the link down (networkctl reload ended with 1)"), 1,
                         self.log())
        self.assertNotIn(RELINKED, self.log())
        refused.unlink()
        server = self.sharing()
        self.ended_by_need(server)
        self.poll(lambda: not self.mpc_link_up(), 1 + 1 + SLACK, "the link turned off")
        refused.touch()
        self.poll(self.mpc_link_up, DOWN + SLACK, "the link on again")
        self.poll(lambda: "would not take its own setting back" in self.log(), 1, "the failure said")
        self.assertFalse((self.drop_ins / DROP_IN).exists())
        self.assertEqual(self.in_force()["policy"], "manual")  # not reloaded: still in force
        self.assertTrue((self.run_folder / "down").exists())
        time.sleep(2 + 1)  # tried again, refused again
        self.assertGreaterEqual(self.calls().count("reload"), 2 + 3, self.calls())
        refused.unlink()
        self.networkd_as_it_was(within=2 + 2 * TAKES + SLACK)  # at the next try
        self.poll(lambda: not (self.run_folder / "down").exists(), 1, "run/down gone")
        self.assertEqual(self.guard(), 0)
        self.assertEqual(self.log().count("would not take its own setting back"), 1, self.log())
        self.assertEqual([kind for kind, _ in self.changes()], ["down", "up"])

    # Which ends of a lease turn the link off and on: its router's silence (above) and need()'s look; not a refusal
    # (the one refused answers in the MPC's range), a NAK, a lease udhcpc could not keep, or Melodee stopping.

    def test_a_lease_ended_by_need_turns_the_link_off_and_on(self):
        self.mpc_server()
        self.computer()
        server = self.sharing()
        self.start_driver(every=600, router=600)  # no look of its own: what ends the lease is need()'s
        self.held()
        server.kill()
        server.wait()
        self.inside(self.pc, "ip addr flush dev c0")
        self.assertFalse(self.need(20000)[0])  # its look unanswered, then a patient ask that finds no lease
        self.poll(self.reached, 1 + 1 + DOWN + 5 + SLACK, "192.168.155.1 answering the computer")
        self.assertEqual([kind for kind, _ in self.changes()], ["down", "up"], self.changes())
        self.assertEqual(self.log().count(RELINKED), 1, self.log())

    def test_a_nak_or_a_failed_lease_leaves_the_link_alone(self):
        # Ended by udhcpc, not by its router's silence: the look after leaves the link alone, though no one answers in
        # the MPC's range (the computer is on 192.168.2.1 alone), and asks; the computer's server gives a lease again.
        # Each as udhcpc ends a lease: its script run with the event, then udhcpc gone (as -n has it after a lease it
        # could not get; after a NAK it asks again, which the lease's own ask does here).
        self.computer(asks=False)
        self.sharing()
        self.start_driver()
        self.held()
        for event in ("nak", "leasefail"):
            child = self.udhcpc_running()
            self.assertTrue(child)
            self.inside(self.mpc, f"env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin {self.run_folder}/udhcpc.sh {event}")
            os.kill(child, signal.SIGKILL)
            self.poll(lambda: self.state()[0] != "held", 3, f"the lease ended ({event})")
            self.wait_for("held", PROMISED + SLACK)
        self.assertEqual(self.changes(), [])
        self.assertNotIn(RELINKED, self.log())

    def test_stopping_leaves_the_link_alone(self):
        # Melodee stopping ends the lease (udhcpc gives it back): the link left as it is, then and after.
        self.computer(asks=False)
        server = self.sharing()
        self.start_driver()
        self.held()
        self.assertEqual(self.say("stop"), "stopped")
        server.kill()
        server.wait()
        self.inside(self.pc, "ip addr flush dev c0")
        time.sleep(ENDED + 1 + DOWN + SLACK)
        self.assertEqual(self.changes(), [])
        self.assertTrue(self.mpc_link_up())
        self.assertNotIn(RELINKED, self.log())

    def test_another_device_refused_again_and_again_keeps_a_good_lease(self):
        # A device the computer bridges to, in the MPC's range, asks the page over and over: each time refused for now,
        # and the lease looks at its router at most once every two seconds; the router answers, and the lease stays.
        self.sharing()
        self.other_device("192.168.155.9")
        self.start_driver(every=600, router=600)
        self.assertEqual(self.say(f"serve {PAGE}"), "serving")
        address = self.held()
        seconds = 6
        sniffer = self.sniff(seconds + 1)
        start, answers = time.monotonic(), []
        while time.monotonic() - start < seconds:
            answers.append(self.ask_page(self.other, "192.168.155.1"))
        looks = [at for at, sender, target in self.heard(sniffer, seconds + 1)["arp"] if sender == address and target == "192.168.2.1"]
        self.assertGreaterEqual(len(answers), 10, answers)
        self.assertEqual(set(answers), {"checking"}, answers)
        self.assertGreaterEqual(len(looks), 2, looks)  # looked at again while it asks
        self.assertLessEqual(len(looks), (seconds + 1) / 2 + 1, looks)  # once every two seconds at the most
        self.assertEqual(self.state()[:2], ["held", address])
        self.assertEqual(self.ask_page(self.pc, address), "yes")

    def test_an_offer_in_the_own_range_is_refused(self):
        self.inside(self.pc, "ip addr add 192.168.155.3/28 dev c0")
        server = self.serve("192.168.155.5", "192.168.155.10", "255.255.255.240", "192.168.155.3")
        self.start_driver(every=600, router=600)  # it answers in the MPC's range: only need() asks
        for _ in range(3):  # offered and refused each time
            self.assertFalse(self.need(20000)[0])
        self.assertEqual(self.state(), ["none", "-", "-"])
        self.assertEqual(self.ours(), ("", ""))
        self.assertNotIn("default", self.inside(self.mpc, "ip -4 route show table all"))
        self.assertEqual(self.inside(self.mpc, "ip -4 -o addr show dev m0").count("inet "), 1)
        self.assertIsNone(server.poll())  # it did offer
        self.assertEqual(self.log().count("refused"), 1, self.log())  # the same refusal said once

    def test_a_server_started_late_is_found_with_nobody_asking(self):
        self.inside(self.pc, "ip addr add 192.168.2.1/24 dev c0")
        self.start_driver()
        self.poll(self.udhcpc_running, 5, "the first ask")
        self.poll(lambda: not self.udhcpc_running(), 15, "the first ask over")
        self.assertNotEqual(self.state()[0], "held")  # none, or asking again at the next look
        self.serve()
        self.wait_for("held", PROMISED + SLACK)

    def test_quiet_while_a_computer_answers_in_the_own_range(self):
        self.plain_computer()
        seconds = 90 if REAL else 5 * EVERY
        sniffer = self.sniff(seconds)
        self.start_driver()
        heard = self.heard(sniffer, seconds)
        asked = [(at, target) for at, sender, target in heard["arp"] if sender == "192.168.155.1"]
        looks = [at for at, target in asked if target == "192.168.155.3"]
        self.assertEqual(heard["dhcp"], [])
        self.assertGreaterEqual(len(looks), 2, heard)
        self.assertLessEqual(len(looks), seconds / EVERY + 1, heard)  # one ARP request each a look: it answers the first
        self.assertEqual({target for _, target in asked}, OWN_RANGE)  # every other address of the /28, at once
        self.assertEqual(self.state()[0], "none")

    def test_quiet_without_a_word_from_the_computer(self):
        # A computer that took its address from the MPC's server and never sent the MPC a packet leaves no ARP entry;
        # each look asks every address of the range, and it answers: no DHCP at all. need() asks at once all the same.
        self.plain_computer(talks=False)
        seconds = 3 * EVERY + 2
        sniffer = self.sniff(seconds)
        self.start_driver()
        heard = self.heard(sniffer, seconds)
        self.assertEqual(heard["dhcp"], [])
        self.assertGreaterEqual(len([1 for _, _, target in heard["arp"] if target == "192.168.155.3"]), 3, heard)
        sniffer = self.sniff(10)
        held, took = self.need(15000)
        self.assertFalse(held)
        dhcp = self.heard(sniffer, 10)["dhcp"]
        self.assertTrue(dhcp and dhcp[0] < 2, dhcp)  # asked at once

    def asleep_until_the_lease_ends(self, server):
        """A lease held, then the computer asleep for longer than three looks: the lease ends, and a look asks by DHCP
        while it sleeps (nobody answers in the range; the first look after the end turns the link off and on, once)."""
        self.start_driver()
        self.held()
        self.asleep(server)
        self.poll(lambda: self.state()[0] != "held", ENDED + SLACK, "the lease ended")
        sniffer = self.sniff(EVERY + 5 + DOWN)
        self.assertTrue(self.heard(sniffer, EVERY + 5 + DOWN)["dhcp"], "asked while it sleeps")

    def test_a_computer_back_from_sleep_still_sharing_has_its_lease(self):
        server = self.sharing()
        self.computer(asks=False)
        self.asleep_until_the_lease_ends(server)
        # Asleep, no one answers in the MPC's range once its lease has ended: the link turned off and on once, and not
        # again however long it sleeps.
        self.assertEqual([kind for kind, _ in self.changes()], ["down", "up"])
        time.sleep(EVERY + 2)
        self.assertEqual(len(self.changes()), 2)
        self.awake(server)
        self.wait_for("held", PROMISED + SLACK)
        self.assertTrue(self.state()[1].startswith(LEASED))
        self.assertEqual(len(self.changes()), 2)
        self.assertEqual(self.log().count(RELINKED), 1, self.log())

    def test_a_computer_back_from_sleep_not_sharing_is_sent_no_dhcp(self):
        server = self.sharing()
        self.asleep_until_the_lease_ends(server)
        server.send_signal(signal.SIGCONT)
        self.stops_sharing(server)  # back as one that does not share: in the MPC's range, never talking to it
        self.inside(self.pc, "ip link set c0 arp on")
        seconds = 3 * EVERY + 5
        heard = self.heard(self.sniff(seconds), seconds)
        answered = [at for at, _, target in heard["arp"] if target == "192.168.155.3"]
        self.assertGreaterEqual(len(answered), 3, heard)
        # Once a look's ARP request reaches it, it answers: no DHCP from then on (an ask begun while it slept may end).
        self.assertEqual([at for at in heard["dhcp"] if at > answered[0]], [], heard)
        self.assertEqual(self.state()[0], "none")

    def test_need_is_not_told_yes_without_an_answer(self):
        # No packet socket of its own (no CAP_NET_RAW): whether the computer answers cannot be told. Asked anyway at a
        # look, the lease is held and kept; need(), whose fetch failed, is told no, and why is said once.
        self.sharing()
        self.start_driver(every=600, router=600, raw=False)
        self.wait_for("held", 20)
        for _ in range(3):
            self.assertFalse(self.need(10000)[0])
        self.assertEqual(self.state()[0], "held")
        self.assertEqual(self.log().count("no ARP request of its own"), 1, self.log())

    def test_stop_leaves_everything_as_it_was(self):
        self.sharing()
        before = self.mpc_network()
        self.start_driver(every=600, router=600)
        self.held()
        self.assertNotEqual(self.mpc_network(), before)
        self.assertTrue(self.udhcpc_running())
        self.assertEqual(self.say("stop"), "stopped")
        self.assertEqual(self.mpc_network(), before)
        self.assertEqual(self.state(), ["off", "-", "-"])
        self.assertEqual(self.say("names"), "names -")
        self.assertFalse(self.udhcpc_running())
        self.assertEqual(sorted(p.name for p in self.run_folder.iterdir()), ["udhcpc.log"])

    def test_cable_down_and_up_asks_again(self):
        self.sharing()
        self.start_driver(every=600, router=600)  # no look of its own meanwhile: what asks is the cable
        self.wait_for("held", 20)
        self.inside(self.pc, "ip link set c0 down")
        self.wait_for("no_cable", 5)
        self.assertEqual(self.ours(), ("", ""))
        self.assertFalse(self.need(2000)[0])
        self.inside(self.pc, "ip link set c0 up")
        self.wait_for("held", 20)
        self.assertTrue(self.ours()[0])

    def test_sharing_turned_on_while_plugged_in(self):
        # Review focus 3: the computer at 192.168.155.3 turns on internet sharing and is on 192.168.2.1 alone. The page
        # opens at melodee.local within a look and a few seconds (usb_lease.h), nothing asked for first.
        listener = self.background(self.mpc, sys.executable, "-c", LISTEN)
        self.assertEqual(listener.stdout.readline().strip(), "listening")
        self.plain_computer()
        self.start_driver()
        self.assertEqual(self.say("mdns"), "mdns ok")
        self.poll(lambda: self.ask_name("192.168.155.3") == ["192.168.155.1", "192.168.155.1"], 10, "melodee.local answered")
        self.sharing()
        self.assertEqual(self.ask_name("192.168.2.1"), ["none"])  # nothing heard from outside the range, yet
        self.wait_for("held", PROMISED + SLACK - 3)  # the ask above took up to 3 s of it
        address = self.state()[1]
        self.assertEqual(self.ask_name("192.168.2.1"), [address, address])  # answered from the lease's address
        said = self.sh(["ip", "netns", "exec", self.pc, sys.executable, "-c",
                        f"import socket; print(socket.create_connection(('{address}', 8088), 5).recv(16))"])
        self.assertEqual(said.strip(), "b'melodee'")

    def test_only_what_is_answered_is_announced(self):
        # A second interface (as the Move's Wi-Fi beside its USB): the group is joined on the first's alone, so only its
        # addresses are announced, as before there were more.
        self.sh(["ip", "link", "add", "x0", "netns", self.mpc, "type", "veth", "peer", "name", "x1", "netns", self.pc])
        self.inside(self.mpc, "ip link set x0 up && ip addr add 10.77.0.1/24 dev x0")
        self.inside(self.pc, "ip link set x1 up && ip addr add 10.77.0.2/24 dev x1")
        self.settled()
        self.plain_computer()
        on_usb, on_other = self.sniff(4), self.sniff(4, device="x1")
        self.start_driver(every=600, router=600)
        self.assertEqual(self.say("mdns"), "mdns ok")
        usb, other = self.heard(on_usb, 4)["mdns"], self.heard(on_other, 4)["mdns"]
        self.assertTrue(usb and all(source == "192.168.155.1" for _, source in usb), usb)
        self.assertEqual(other, [])
        self.assertEqual(self.ask_name("192.168.155.3"), ["192.168.155.1", "192.168.155.1"])

    def test_what_an_earlier_run_left_is_taken_away_and_nothing_else(self):
        # Its own (the label, the protocol and metric) as run/held names them: taken away at the start.
        self.run_folder.mkdir(mode=0o700)
        (self.run_folder / "held").write_text("192.168.2.77/24 192.168.2.1\n")
        self.inside(self.mpc, "ip addr add 192.168.2.77/24 dev m0 label m0:melodee"
                              " && ip route add default via 192.168.2.1 dev m0 metric 2048 proto 77")
        script = str(self.run_folder / "udhcpc.sh")
        leftover = subprocess.Popen(["ip", "netns", "exec", self.mpc, str(self.bin / "udhcpc"), "-f", "-i", "m0", "-s",
                                     script, "-t", "1000", "-T", "5"],
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        self.processes.append(leftover)
        self.poll(lambda: script.encode() in Path(f"/proc/{leftover.pid}/cmdline").read_bytes(), 5, "the leftover udhcpc")
        (self.run_folder / "udhcpc.pid").write_text(f"{leftover.pid}\n")
        self.start_driver(every=600, router=600)
        self.looked()
        self.assertEqual(self.ours(), ("", ""))
        leftover.wait(5)
        self.say("stop")
        # The same address and route, not its own (no label, another protocol): left as they are.
        (self.run_folder).mkdir(mode=0o700, exist_ok=True)
        (self.run_folder / "held").write_text("192.168.2.77/24 192.168.2.1\n")
        self.inside(self.mpc, "ip addr add 192.168.2.77/24 dev m0 && ip route add default via 192.168.2.1 dev m0 metric 2048")
        before = self.mpc_network()
        self.say("start")
        self.looked()
        self.say("stop")
        self.assertEqual(self.mpc_network(), before)

    def test_a_pid_file_naming_another_process(self):
        # Neither a process that is no udhcpc nor a udhcpc run with another script is ended for what run/ says.
        self.run_folder.mkdir(mode=0o700)
        other = subprocess.Popen(["sleep", "600"])
        self.processes.append(other)
        theirs = subprocess.Popen(["ip", "netns", "exec", self.mpc, str(self.bin / "udhcpc"), "-f", "-i", "m0", "-s",
                                   str(self.work / "their.sh"), "-t", "1000", "-T", "60"],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        self.processes.append(theirs)
        self.poll(lambda: b"their.sh" in Path(f"/proc/{theirs.pid}/cmdline").read_bytes(), 5, "their udhcpc")
        for named in (other, theirs):
            (self.run_folder / "udhcpc.pid").write_text(f"{named.pid}\n")
            self.start_driver(every=600, router=600)
            self.looked()
            self.say("stop")
            self.assertTrue(alive(named.pid), "a process run/udhcpc.pid named that was not ours was ended")
            self.assertFalse((self.run_folder / "udhcpc.pid").exists())

    def test_taken_away_and_put_back(self):
        # As systemd-networkd does with foreign addresses and routes when it configures the link again.
        self.sharing()
        self.start_driver(every=600, router=600, verify=1000)
        address = self.held()
        self.inside(self.mpc, "ip route del default via 192.168.2.1 dev m0 metric 2048 proto 77")
        self.poll(lambda: "default via 192.168.2.1" in self.ours()[1], 3, "the route put back")
        self.inside(self.mpc, f"ip addr del {address}/24 dev m0")
        self.poll(lambda: all(self.ours()), 3, "the address and route put back")
        self.assertEqual(self.state()[0], "held")

    def test_udhcpc_ends_with_melodee(self):
        self.sharing()
        self.start_driver(every=600, router=600)
        self.held()
        child = self.udhcpc_running()
        self.assertTrue(child)
        self.driver.send_signal(signal.SIGKILL)  # ip netns exec runs it in its own place: the driver itself
        self.assertEqual(self.driver.wait(5), -signal.SIGKILL)
        # Nothing of stop()'s ran: what it takes away is all still there, so what ends udhcpc is the kernel
        # (PR_SET_PDEATHSIG).
        self.assertTrue(all(self.ours()), self.ours())
        for name in ("udhcpc.sh", "held", "udhcpc.pid"):
            self.assertTrue((self.run_folder / name).exists(), name)
        self.poll(lambda: not alive(child), 3, "udhcpc ended with Melodee")
        self.start_driver(every=600, router=600)  # the next start takes away what it left
        self.looked()
        self.say("stop")
        self.assertEqual(self.ours(), ("", ""))

    def test_udhcpc_holds_nothing_of_melodees(self):
        self.sharing()
        self.start_driver(every=600, router=600)
        self.held()
        child = self.udhcpc_running()
        fds = {int(fd.name): os.readlink(fd) for fd in Path(f"/proc/{child}/fd").iterdir()}
        self.assertEqual(fds[0], "/dev/null")
        self.assertEqual(fds[1], str(self.run_folder / "udhcpc.log"))
        self.assertEqual(fds[2], str(self.run_folder / "udhcpc.log"))
        marker = str(self.run_folder) + ".marker"  # held open by the driver, as Melodee holds its files
        self.assertNotIn(marker, fds.values())
        self.assertTrue(all(fd < 3 or not target.startswith("/") for fd, target in fds.items()), fds)  # its own sockets alone

    def test_the_router_gone_ends_the_lease(self):
        server = self.sharing()
        self.start_driver()
        address = self.held()
        # A look the router does not answer (three ARP requests) is not enough to end it: the next, sooner, answered.
        self.inside(self.pc, "ip link set c0 arp off")
        watcher = self.watch_arp(address)
        self.arp_requests(watcher, 3, ROUTER + 5)  # one look's three, unanswered
        self.inside(self.pc, "ip link set c0 arp on")
        time.sleep(AGAIN + 1)
        self.assertEqual(self.state()[:2], ["held", address])
        # Sharing turned off: a few looks unanswered, and the lease ends.
        self.stops_sharing(server)
        self.poll(lambda: self.state()[0] != "held", ENDED + SLACK, "the lease ended")
        self.assertEqual(self.ours(), ("", ""))
        self.assertEqual(self.say("names"), "names -")

    def test_a_router_unanswered_is_looked_at_again_sooner(self):
        # Looks at the router every 10 s while it answers (router_ms, whatever the looks in the MPC's range are: none
        # here); once one goes unanswered, the next two come five seconds apart, so a computer gone ends its lease about
        # 13 s after its first unanswered look, not 23 s.
        server = self.sharing()
        self.start_driver(every=600, router=max(ROUTER, 10))
        address = self.held()
        self.stops_sharing(server)
        watcher = self.watch_arp(address)
        first = self.arp_requests(watcher, 1, max(ROUTER, 10) + 5)
        since = time.monotonic()
        self.assertEqual(first[0][1], "192.168.2.1")
        took = self.poll(lambda: self.state()[0] != "held", 2 * 5 + 3 + SLACK, "the lease ended")
        self.assertGreater(time.monotonic() - since, 2 * 5, "ended before three looks")
        self.assertLess(took, 2 * 5 + 3 + SLACK)

    def test_need_looks_at_the_router_at_once(self):
        server = self.sharing()
        self.start_driver(every=600, router=600)  # no look of its own meanwhile
        self.held()
        self.stops_sharing(server)
        held, took = self.need(20000)  # three ARP requests, then a patient ask that finds no lease
        self.assertFalse(held)
        self.assertLess(took, 3000 + 7000 + 1500)
        self.assertEqual(self.ours(), ("", ""))

    def test_need_with_the_stop_flag(self):
        self.sharing()
        self.start_driver(every=600, router=600)
        self.looked()
        self.assertLess(self.need(20000, stop=True)[1], 300)  # asking nothing, waiting for nothing
        self.held()
        self.assertLess(self.need(20000, stop=True)[1], 300)

    def test_no_udhcpc_anywhere(self):
        self.sharing()
        nowhere = self.work / "nowhere"
        self.start_driver(every=1, udhcpc=f"{nowhere}/udhcpc,{nowhere}/sbin/udhcpc", ip=f"{nowhere}/ip,{self.bin}/ip")
        held, took = self.need(5000)
        self.assertFalse(held)
        self.assertLess(took, 1000)
        for _ in range(3):  # asked again: said once
            self.assertFalse(self.need(5000)[0])
        self.assertEqual(self.log().count("no udhcpc"), 1, self.log())
        self.assertEqual(self.ours(), ("", ""))


if __name__ == "__main__":
    unittest.main()
