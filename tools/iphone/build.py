#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Build the two programs Melodee runs beside itself for an iPhone that shares its internet (src/melodee/net/iphone_tether.h):

  usbmuxd        the libimobiledevice project's, unchanged: it pairs with the phone
  iphone-link    tools/iphone/iphone_link.cpp, Melodee's own: the phone's tethering as a network interface
  licenses/      the licence texts and where the sources are (the release zip carries them)

Run by the Makefile (`make iphone`) inside Melodee's build image:
    python3 tools/iphone/build.py build/iphone
The sources come from build/deps/iphone, which src/melodee/dependencies.py checks. Only the files needed are compiled, and
linked in: what stays shared is the C library and the MPC's own libssl and libcrypto. Both programs are files of their own
in the release (autorun/melodee/iphone/).

To build elsewhere (a Mac with zig), these name the tools: CC, CXX, CXX_LINK (how the C++ library is
linked in), and SSL_INCLUDE and SSL_LIBS (a folder with openssl/ in it, and the two libraries).
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import shlex
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "src/melodee"))
from dependencies import IPHONE  # noqa: E402

DEPS = ROOT / "build/deps/iphone"
CC, CXX = shlex.split(os.environ.get("CC", "gcc")), shlex.split(os.environ.get("CXX", "g++"))
FLAGS = ["-O2", "-ffunction-sections", "-fdata-sections", f"-ffile-prefix-map={ROOT}=."]
# What each project's configure finds on the MPC's Linux (glibc, OpenSSL 3).
HAVE = """STDINT_H STDLIB_H STRING_H SYS_TYPES_H SYS_TIME_H SYS_INOTIFY_H NETPACKET_PACKET_H ASPRINTF VASPRINTF STRDUP STRNDUP
STRERROR STPCPY STPNCPY STRCASECMP STRPTIME MEMMEM GETIFADDRS GMTIME_R LOCALTIME_R TIMEGM TM_TM_GMTOFF TM_TM_ZONE
GETTIMEOFDAY CLOCK_GETTIME POLL PPOLL PSELECT PTHREAD_CANCEL PTHREAD_ONCE MALLOC REALLOC OPENSSL FVISIBILITY""".split()
INCLUDES = ["libplist/include", "libimobiledevice-glue/include", "libusbmuxd/include", "libimobiledevice/include",
            "libimobiledevice", "libimobiledevice/3rd_party", "libusb/libusb"]
# Each part: the project, its files, and what they need besides.
PARTS = {
    "libusb": ([f"libusb/{name}.c" for name in ("core", "descriptor", "hotplug", "io", "strerror", "sync")]
               + [f"libusb/os/{name}.c" for name in ("events_posix", "threads_posix", "linux_usbfs", "linux_netlink")],
               [f"-I{ROOT / 'tools/iphone/libusb'}"]),
    "libplist": (["src/*.c", "libcnary/node.c", "libcnary/node_list.c"],
                 [f"-I{DEPS / 'libplist/src'}", f"-I{DEPS / 'libplist/libcnary/include'}"]),
    "libimobiledevice-glue": (["src/*.c"], [f"-I{DEPS / 'libimobiledevice-glue/src'}"]),
    "libusbmuxd": (["src/libusbmuxd.c"], []),
    "libimobiledevice": ([f"src/{name}.c" for name in ("idevice", "lockdown", "notification_proxy", "property_list_service", "service")]
                         + ["common/userpref.c", "common/debug.c"], [f"-I{DEPS / 'libimobiledevice/src'}"]),
    "usbmuxd": (["src/*.c"], ["-DHAVE_LIBIMOBILEDEVICE=1", "-DHAVE_ENUM_IDEVICE_CONNECTION_TYPE=1", f"-I{DEPS / 'usbmuxd/src'}"]),
}


def compile_part(name, objects):
    """The part's objects, compiled as it comes (its own warnings left out)."""
    patterns, extra = PARTS[name]
    folder = objects / name
    folder.mkdir(parents=True, exist_ok=True)
    defines = ["-D_GNU_SOURCE", "-D_FILE_OFFSET_BITS=64", *(f"-DHAVE_{one}=1" for one in HAVE), f'-DPACKAGE_NAME="{name}"',
               f'-DPACKAGE_STRING="{name}"', f'-DPACKAGE_VERSION="{IPHONE[name][1][:7]}"', '-DPACKAGE_BUGREPORT=""', '-DPACKAGE_URL=""']
    if name == "libusb":
        defines = []  # its config.h has them
    include = [f"-I{DEPS / path}" for path in INCLUDES]
    if os.environ.get("SSL_INCLUDE"):
        include.append("-I" + os.environ["SSL_INCLUDE"])
    sources = [path for pattern in patterns for path in sorted((DEPS / name).glob(pattern))]
    if len(sources) < len(patterns):
        raise SystemExit(f"files missing in {DEPS / name}: run python3 tools/dependencies.py")
    made = []
    for source in sources:
        target = folder / (source.stem + ".o")
        made.append((target, [*CC, *FLAGS, "-w", *defines, *include, *extra, "-c", str(source), "-o", str(target)]))
    with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        for _ in pool.map(lambda job: subprocess.run(job[1], check=True), made):
            pass
    return [str(target) for target, _ in made]


def licenses(out):
    folder = out / "licenses"
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    for name, path in (("usbmuxd-GPL-3.0.txt", "usbmuxd/COPYING.GPLv3"), ("libimobiledevice-LGPL-2.1.txt", "libimobiledevice/COPYING.LESSER"),
                       ("libusbmuxd-LGPL-2.1.txt", "libusbmuxd/COPYING"), ("libplist-LGPL-2.1.txt", "libplist/COPYING.LESSER"),
                       ("libimobiledevice-glue-LGPL-2.1.txt", "libimobiledevice-glue/COPYING"), ("libusb-LGPL-2.1.txt", "libusb/COPYING"),
                       ("libusb-AUTHORS.txt", "libusb/AUTHORS")):
        shutil.copyfile(DEPS / path, folder / name)
    (folder / "README.txt").write_text(
        "An iPhone that shares its internet is reached by two programs of their own, usbmuxd and iphone-link. Melodee runs\n"
        "them while USB HOST is On and an iPhone is in the USB hub.\n\n"
        "usbmuxd is the libimobiledevice project's, unchanged, under the GNU GPL, version 3 (it may be had under version 2\n"
        "too). Linked into it, also unchanged: libimobiledevice, libusbmuxd, libplist, libimobiledevice-glue and libusb, under\n"
        "the GNU LGPL, version 2.1 or later. It uses the MPC's own OpenSSL.\n"
        "iphone-link is tools/iphone/iphone_link.cpp, Melodee's own (AGPL 3.0), with libusbmuxd, libplist,\n"
        "libimobiledevice-glue and libusb linked in.\n\n"
        "The sources, each at the commit built here:\n"
        + "".join(f"  https://github.com/{repository}/tree/{commit}\n" for repository, commit, _ in IPHONE.values())
        + "How they are built, and what else it takes to link them again with a changed library: tools/iphone/ in Melodee's\n"
        "source, at the address in the README.txt beside Melodee.\n")


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else "build/iphone").resolve()
    objects = out / "obj"
    shutil.rmtree(objects, ignore_errors=True)
    made = {name: compile_part(name, objects) for name in PARTS}
    link = ["-Wl,--gc-sections", "-lpthread", "-lm", "-s"]
    ssl = shlex.split(os.environ.get("SSL_LIBS", "-lssl -lcrypto"))
    subprocess.run([*CC, "-o", str(out / "usbmuxd"), *(one for name in ("usbmuxd", "libimobiledevice", "libusbmuxd", "libimobiledevice-glue", "libplist", "libusb")
                                                       for one in made[name]), *ssl, *link], check=True)
    client = [one for name in ("libusbmuxd", "libimobiledevice-glue", "libplist", "libusb") for one in made[name]]
    subprocess.run([*CXX, "-std=c++17", *FLAGS, "-Wall", "-Wextra", "-Werror", f"-I{ROOT / 'src'}",
                    *(word for path in ("libusb/libusb", "libusbmuxd/include", "libplist/include") for word in ("-isystem", str(DEPS / path))),
                    str(ROOT / "tools/iphone/iphone_link.cpp"), *client, *shlex.split(os.environ.get("CXX_LINK", "-static-libgcc -static-libstdc++")), "-o", str(out / "iphone-link"), *link], check=True)
    shutil.rmtree(objects)
    licenses(out)
    for name in ("usbmuxd", "iphone-link"):
        print(f"{out / name}: {(out / name).stat().st_size // 1024} KiB")


if __name__ == "__main__":
    main()
