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
        apt-get install -y --no-install-recommends busybox iproute2 && python3 -m unittest tests.test_usb_lease -v'

The lease looks every 30 s; here every 4 s, and the waits of 40 s and 90 s are cut to match. $MELODEE_LEASE_REAL=1
runs them at the real interval."""
import os
from pathlib import Path
import select
import shutil
import signal
import socket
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
EVERY = 30.0 if REAL else 4.0
LEASED = "192.168.2."  # what the stand-in server offers: .100 to .110


def build(folder):
    binary = Path(folder) / "usb_lease"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread",
                    "-I" + str(ROOT / "src"), "-I" + str(ROOT / "core/src"), str(ROOT / "tests/usb_lease.cpp"),
                    source("src/melodee/net/usb_lease.cpp"), source("src/melodee/net/https.cpp"),
                    source("src/melodee/shell/update.cpp"), source("src/melodee/web/mdns.cpp"), "-ldl", "-o", str(binary)],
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
    def test_offers_and_name_servers(self):
        with tempfile.TemporaryDirectory() as temp:
            result = subprocess.run([str(build(temp)), "--checks"], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertRegex(result.stdout, r"usb-lease checks: (\d+) of \1 passed")


# Counts, in the computer's namespace, what the MPC sends it for SECONDS: DHCP (to port 67) and the lease's look for a
# computer (an empty UDP packet to port 9).
COUNTER = r"""
import socket, struct, sys, time
s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(3))
s.bind((sys.argv[1], 0))
s.settimeout(0.25)
end, dhcp, looks = time.time() + float(sys.argv[2]), 0, 0
print("counting", flush=True)
while time.time() < end:
    try:
        frame, where = s.recvfrom(65535)
    except socket.timeout:
        continue
    if where[2] == socket.PACKET_OUTGOING or frame[12:14] != b"\x08\x00" or frame[23] != 17:
        continue
    port = struct.unpack("!H", frame[14 + (frame[14] & 15) * 4 + 2:][:2])[0]
    dhcp += port == 67
    looks += port == 9
print(dhcp, looks, flush=True)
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
        for ns in (self.mpc, self.pc):
            self.sh(["ip", "netns", "add", ns])
            self.addCleanup(subprocess.run, ["ip", "netns", "del", ns], capture_output=True)
        self.sh(["ip", "link", "add", "m0", "netns", self.mpc, "type", "veth", "peer", "name", "c0", "netns", self.pc])
        # The MPC's usb0: its own address, loose reverse path filtering, no default route.
        self.inside(self.mpc, "ip link set lo up && ip link set m0 up && ip addr add 192.168.155.1/28 dev m0"
                              " && mount -o remount,rw /proc/sys && echo 2 > /proc/sys/net/ipv4/conf/m0/rp_filter"
                              " && echo 2 > /proc/sys/net/ipv4/conf/all/rp_filter")
        self.inside(self.pc, "ip link set lo up && ip link set c0 up")
        for _ in range(50):  # IPv6's own addresses settled (duplicate address detection), so a snapshot holds still
            if not any(self.inside(ns, "ip -6 addr show tentative").strip() for ns in (self.mpc, self.pc)):
                break
            time.sleep(0.1)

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

    def start_driver(self, every=EVERY, probe=0, verify=2000):
        if self.driver:
            self.processes.append(self.driver)
        log = open(self.work / "driver.log", "a")
        self.addCleanup(log.close)
        self.driver = subprocess.Popen(
            ["ip", "netns", "exec", self.mpc, str(self.binary), "m0", str(self.run_folder), str(self.bin / "udhcpc"),
             str(self.bin / "ip"), str(int(every * 1000)), str(probe), str(verify)],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log, text=True)
        self.assertEqual(self.say("start"), "started")

    def say(self, line, wait=60):
        self.driver.stdin.write(line + "\n")
        self.driver.stdin.flush()
        ready, _, _ = select.select([self.driver.stdout], [], [], wait)
        self.assertTrue(ready, f"no answer to {line}")
        return self.driver.stdout.readline().strip()

    def state(self):
        return self.say("state").split()[1:]

    def wait_for(self, name, seconds):
        """The seconds until the lease's state is `name`; fails after `seconds`."""
        start = time.monotonic()
        while time.monotonic() - start < seconds:
            if self.state()[0] == name:
                return time.monotonic() - start
            time.sleep(0.25)
        self.fail(f"not {name} within {seconds} s: {self.state()}")

    def serve(self, first="192.168.2.100", last="192.168.2.110", mask="255.255.255.0", router="192.168.2.1"):
        conf = self.work / "udhcpd.conf"
        conf.write_text(f"start {first}\nend {last}\ninterface c0\nlease_file {self.work}/leases\npidfile {self.work}/udhcpd.pid\n"
                        f"opt subnet {mask}\nopt router {router}\nopt dns {router}\nopt lease 600\n")
        (self.work / "leases").touch()
        return self.background(self.pc, str(self.bin / "udhcpd"), "-f", str(conf))

    def sharing(self):
        """The computer as one that shares its internet: 192.168.2.1/24 alone, with its DHCP server."""
        self.inside(self.pc, "ip addr flush dev c0 && ip addr add 192.168.2.1/24 dev c0")
        return self.serve()

    def plain_computer(self):
        """The computer as one that does not: 192.168.155.3 from the MPC's server, and talking to the MPC."""
        self.inside(self.pc, "ip addr flush dev c0 && ip addr add 192.168.155.3/28 dev c0 && ping -c 1 -W 2 192.168.155.1")

    def mpc_network(self):
        """What the MPC's namespace has: its addresses and routes (every table), and its resolver's file."""
        return (self.inside(self.mpc, "ip -4 addr show; ip -6 addr show; ip -4 route show table all; ip -6 route show table all")
                + Path("/etc/resolv.conf").read_text())

    def ours(self):
        """The lease's address and route as the MPC's namespace has them."""
        address = self.inside(self.mpc, "ip -4 -o addr show dev m0 label m0:melodee")
        route = self.inside(self.mpc, "ip -4 route show default proto 77 metric 2048")
        return address.strip(), route.strip()

    def count(self, seconds):
        p = self.background(self.pc, sys.executable, "-c", COUNTER, "c0", str(seconds))
        self.assertEqual(p.stdout.readline().strip(), "counting")
        return p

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

    # ------------------------------------------------------------------ the lease

    def test_lease_held_beside_the_own_address(self):
        self.sharing()
        self.start_driver(every=600)
        answer = self.say("need 20000").split()
        self.assertEqual(answer[:2], ["need", "yes"], answer)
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
        self.assertEqual(self.say("need 1000").split()[1], "yes")  # held: at once
        self.assertEqual(self.inside(self.pc, f"ping -c 1 -W 2 {address} >/dev/null && echo up").strip(), "up")

    def test_an_offer_in_the_own_range_is_refused(self):
        self.inside(self.pc, "ip addr add 192.168.155.3/28 dev c0")
        server = self.serve("192.168.155.5", "192.168.155.10", "255.255.255.240", "192.168.155.3")
        self.start_driver(every=600)
        self.assertEqual(self.say("need 20000").split()[1], "no")
        self.assertEqual(self.state(), ["none", "-", "-"])
        self.assertEqual(self.ours(), ("", ""))
        self.assertNotIn("default", self.inside(self.mpc, "ip -4 route show table all"))
        self.assertEqual(self.inside(self.mpc, "ip -4 -o addr show dev m0").count("inet "), 1)
        self.assertIn("refused", (self.work / "driver.log").read_text())
        self.assertIsNone(server.poll())  # it did offer

    def test_a_server_started_late_is_found_with_nobody_asking(self):
        self.inside(self.pc, "ip addr add 192.168.2.1/24 dev c0")
        self.start_driver()
        time.sleep(2)
        self.assertNotEqual(self.state()[0], "held")
        self.serve()
        took = self.wait_for("held", 40 if REAL else EVERY + 10)
        print(f"\nfound {took:.1f} s after the server started, every {EVERY:g} s", flush=True)

    def test_quiet_while_a_computer_answers_in_the_own_range(self):
        self.plain_computer()
        seconds = 90 if REAL else 5 * EVERY
        counter = self.count(seconds)
        self.start_driver()
        out, _ = counter.communicate(timeout=seconds + 30)
        dhcp, looks = map(int, out.split())
        print(f"\n{seconds:g} s: {dhcp} DHCP packets, {looks} looks", flush=True)
        self.assertEqual(dhcp, 0)
        self.assertGreaterEqual(looks, 2)
        self.assertLessEqual(looks, seconds / EVERY + 1)  # one empty packet a look
        self.assertEqual(self.state()[0], "none")

    def test_stop_leaves_everything_as_it_was(self):
        self.sharing()
        before = self.mpc_network()
        self.start_driver(every=600)
        self.assertEqual(self.say("need 20000").split()[1], "yes")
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
        self.start_driver(every=600)  # no look of its own meanwhile: what asks is the cable
        self.wait_for("held", 20)
        self.inside(self.pc, "ip link set c0 down")
        self.wait_for("no_cable", 5)
        self.assertEqual(self.ours(), ("", ""))
        self.assertEqual(self.say("need 2000").split()[1], "no")
        self.inside(self.pc, "ip link set c0 up")
        took = self.wait_for("held", 20)
        print(f"\nheld again {took:.1f} s after the cable came up", flush=True)
        self.assertTrue(self.ours()[0])

    def test_sharing_turned_on_while_plugged_in(self):
        # Review focus 3: the computer at 192.168.155.3 turns on internet sharing and is on 192.168.2.1 alone. The page
        # opens at melodee.local within about a minute, nothing asked for first.
        listener = self.background(self.mpc, sys.executable, "-c", LISTEN)
        self.assertEqual(listener.stdout.readline().strip(), "listening")
        self.plain_computer()
        self.start_driver()
        self.assertEqual(self.say("mdns"), "mdns ok")
        time.sleep(1.5)
        self.assertEqual(self.ask_name("192.168.155.3"), ["192.168.155.1", "192.168.155.1"])
        self.sharing()
        changed = time.monotonic()
        self.assertEqual(self.ask_name("192.168.2.1"), ["none"])  # nothing heard from outside the range, yet
        self.wait_for("held", 45 + EVERY + 20)  # the old entry may be fresh for up to 45 s
        took = time.monotonic() - changed
        address = self.state()[1]
        self.assertEqual(self.ask_name("192.168.2.1"), [address, address])  # answered from the lease's address
        print(f"\nheld {took:.1f} s after the computer changed, every {EVERY:g} s", flush=True)
        said = self.sh(["ip", "netns", "exec", self.pc, sys.executable, "-c",
                        f"import socket; print(socket.create_connection(('{address}', 8088), 5).recv(16))"])
        self.assertEqual(said.strip(), "b'melodee'")

    def test_what_an_earlier_run_left_is_taken_away_and_nothing_else(self):
        # Its own (the label, the protocol and metric) as run/held names them: taken away at the start.
        self.run_folder.mkdir(mode=0o700)
        (self.run_folder / "held").write_text("192.168.2.77/24 192.168.2.1\n")
        self.inside(self.mpc, "ip addr add 192.168.2.77/24 dev m0 label m0:melodee"
                              " && ip route add default via 192.168.2.1 dev m0 metric 2048 proto 77")
        leftover = subprocess.Popen(["ip", "netns", "exec", self.mpc, str(self.bin / "udhcpc"), "-f", "-i", "m0", "-s",
                                     str(self.run_folder / "udhcpc.sh"), "-t", "1000", "-T", "5"],
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        self.processes.append(leftover)
        (self.run_folder / "udhcpc.pid").write_text(f"{leftover.pid}\n")
        time.sleep(0.5)
        self.start_driver(every=600)
        time.sleep(1)
        self.assertEqual(self.ours(), ("", ""))
        leftover.wait(5)
        self.say("stop")
        # The same address and route, not its own (no label, another protocol): left as they are.
        (self.run_folder).mkdir(mode=0o700, exist_ok=True)
        (self.run_folder / "held").write_text("192.168.2.77/24 192.168.2.1\n")
        self.inside(self.mpc, "ip addr add 192.168.2.77/24 dev m0 && ip route add default via 192.168.2.1 dev m0 metric 2048")
        before = self.mpc_network()
        self.say("start")
        time.sleep(1)
        self.say("stop")
        self.assertEqual(self.mpc_network(), before)

    def test_taken_away_and_put_back(self):
        # As systemd-networkd does with foreign addresses and routes when it configures the link again.
        self.sharing()
        self.start_driver(every=600, verify=1000)
        self.assertEqual(self.say("need 20000").split()[1], "yes")
        address = self.state()[1]
        self.inside(self.mpc, "ip route del default via 192.168.2.1 dev m0 metric 2048 proto 77")
        time.sleep(3)
        self.assertIn("default via 192.168.2.1", self.ours()[1])
        self.inside(self.mpc, f"ip addr del {address}/24 dev m0")
        time.sleep(3)
        self.assertTrue(self.ours()[0] and self.ours()[1], self.ours())
        self.assertEqual(self.state()[0], "held")

    def test_udhcpc_ends_with_melodee(self):
        self.sharing()
        self.start_driver(every=600)
        self.assertEqual(self.say("need 20000").split()[1], "yes")
        child = self.udhcpc_running()
        self.assertTrue(child)
        self.driver.send_signal(signal.SIGKILL)  # ip netns exec runs it in its own place: the driver itself
        self.driver.wait(5)
        for _ in range(60):
            if not alive(child):
                break
            time.sleep(0.05)
        self.assertFalse(alive(child), "udhcpc outlived Melodee")
        self.assertTrue(self.ours()[0])  # left behind: the next start takes it away
        self.start_driver(every=600)
        time.sleep(1)
        self.say("stop")
        self.assertEqual(self.ours(), ("", ""))


if __name__ == "__main__":
    unittest.main()
