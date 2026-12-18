# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Melodee's tests (tests/) and the core's (core/tests/), each module in a process of its own, as many at once as there
are cores (./build.sh). A module's output is printed when it ends, then its time; at the end the times, longest
first. Exit 1 when any module failed."""
import os
from pathlib import Path
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed

ROOT = Path(__file__).resolve().parents[1]
# Started first: the modules that take longest, so that the short ones fill the cores beside them.
FIRST = ["core/tests/test_core.py", "tests/test_melodee.py", "tests/test_store.py", "tests/test_web_server.py",
         "tests/test_schwung_host.py", "tests/test_usb_lease.py", "tests/test_plugin_hosts.py",
         "tests/test_schwung_manager.py"]


def modules():
    found = sorted(str(p.relative_to(ROOT)) for d in ("tests", "core/tests") for p in (ROOT / d).glob("test_*.py"))
    return [m for m in FIRST if m in found] + [m for m in found if m not in FIRST]


def run(module):
    folder, name = module.rsplit("/", 1)
    start = time.monotonic()
    done = subprocess.run([sys.executable, "-m", "unittest", "discover", "-s", folder, "-p", name, "-v"], cwd=ROOT,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    # 5: the module holds no tests (Python 3.12 on), as test_companions.py, a script of its own.
    return module, 0 if done.returncode == 5 else done.returncode, done.stdout, time.monotonic() - start


def main():
    jobs = int(os.environ.get("MELODEE_TEST_JOBS") or os.cpu_count() or 2)
    start = time.monotonic()
    results = []
    with ThreadPoolExecutor(jobs) as pool:
        for future in as_completed([pool.submit(run, m) for m in modules()]):
            module, code, output, seconds = future.result()
            results.append((module, code, seconds))
            print(f"==== {module} ({seconds:.0f} s) {'ok' if code == 0 else f'FAILED, exit {code}'}", flush=True)
            print(output, flush=True)
    print(f"==== test times, {jobs} at once, {time.monotonic() - start:.0f} s in all")
    for module, code, seconds in sorted(results, key=lambda r: -r[2]):
        print(f"{seconds:6.0f} s  {module}{'' if code == 0 else '  FAILED'}")
    failed = [m for m, code, _ in results if code != 0]
    if failed:
        print("FAILED: " + " ".join(failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
