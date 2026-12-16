# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Schwung's folder shown to Melodee alone (src/melodee/schwung/private_view.h), against a model of the MPC's mounts
made in each test's own mount namespace: / and /media shared, /data a mount of its own (ext4 on the MPC, a tmpfs here,
named as a block device is so the storage list has it) holding UserData, TempProjects, UserContent and Settings, a card
a tmpfs under /media. tests/schwung/view_tests.cpp calls show_at() as Melodee's main() does, makes folders as Melodee
makes them, reads the storage list as Melodee reads it, and runs a command in the namespace it is in then, as a program
Melodee starts would; the test's own shell is the rest of the MPC (edisksd lending the card, another app's files).

It needs root and the right to make mount namespaces, which ./build.sh's container does not give, so there it is
skipped. Run it in the build image with:

    docker run --rm --platform linux/arm64 --cap-add SYS_ADMIN --security-opt seccomp=unconfined \\
        --security-opt apparmor=unconfined -v "$PWD:/work" -w /work melodee-builder \\
        python3 -m unittest tests.test_schwung_view -v

Only in a container: the model makes /data and /media where the container's root has none."""
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

# The MPC as far as the view goes: shared mounts (each test's namespace makes them so: a container's are private),
# /data and /media mounts of their own, the folders Melodee writes to and reads on /data, and the view in RAM.
MODEL = r"""
set -e
mkdir -p /data /media
mount -t tmpfs -o size=64m /dev/model-data /data
mount -t tmpfs media /media
mkdir -p /data/UserData/UserLibrary /data/TempProjects /data/UserContent /data/Settings
echo kept > /data/UserData/UserLibrary/a.txt
echo settings > /data/Settings/s.txt
mkdir -p "$T/view"
echo mine > "$T/view/ours.txt"
wait_for() { n=0; until [ -e "$1" ]; do n=$((n + 1)); [ $n -lt 200 ] || { echo "no $1"; exit 1; }; sleep 0.05; done; }
set +e
"""


def in_container():
    return Path("/.dockerenv").exists() or Path("/run/.containerenv").exists()


def can_unshare():
    if platform.system() != "Linux" or not shutil.which("unshare") or os.geteuid() != 0:
        return False
    return subprocess.run(["unshare", "-m", "true"], capture_output=True).returncode == 0


@unittest.skipUnless(in_container() and can_unshare(),
                     "needs root and CAP_SYS_ADMIN in a container: run it as this file's docstring says")
class PrivateViewTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.binary = Path(cls.temp.name) / "view-tests"
        subprocess.run([os.environ.get("CXX", "g++"), "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-I" + str(ROOT / "src"), "-I" + str(ROOT / "base/src"), str(ROOT / "tests/schwung/view_tests.cpp"),
                        str(ROOT / "src/melodee/schwung/private_view.cpp"), str(ROOT / "base/src/drivers/platform.cpp"),
                        "-o", str(cls.binary)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def model(self, script, shared=True, inner=None):
        """`script` run after MODEL in a mount namespace of its own (the MPC), its mounts shared unless `shared` is
        false; `inner` written to $T/inner.sh for the commands to run in Melodee's. Its output."""
        with tempfile.TemporaryDirectory() as temp:
            if inner is not None:
                (Path(temp) / "inner.sh").write_text(inner)
            full = ("mount --make-rshared /\n" if shared else "") + MODEL + script
            result = subprocess.run(["unshare", "-m", "sh", "-c", full], capture_output=True, text=True, timeout=60,
                                    env={**os.environ, "T": temp, "VIEW_TESTS": str(self.binary)})
            return result.stdout + result.stderr

    def test_existing_folder_is_untouched(self):
        # Another app's folder: its file's bytes and time the same after, unseen inside; what Melodee writes there goes
        # to the view in RAM.
        out = self.model(r"""
            mkdir -p /data/UserData/schwung
            printf 'another app' > /data/UserData/schwung/theirs.txt
            touch -d '2020-01-02 03:04:05' /data/UserData/schwung/theirs.txt
            stat -c '%Y %s %i' /data/UserData/schwung/theirs.txt > "$T/before"
            "$VIEW_TESTS" "$T/view" /data/UserData/schwung sh -c '
                test -f /data/UserData/schwung/ours.txt && echo "inside: ours"
                test -e /data/UserData/schwung/theirs.txt && echo "inside: theirs seen"
                echo written > /data/UserData/schwung/written.txt
                cat /data/UserData/UserLibrary/a.txt'
            stat -c '%Y %s %i' /data/UserData/schwung/theirs.txt > "$T/after"
            cmp -s "$T/before" "$T/after" && echo "outside: same"
            echo "outside: bytes $(cat /data/UserData/schwung/theirs.txt)"
            echo "outside: holds $(ls /data/UserData/schwung | tr '\n' ' ')"
            test -f "$T/view/written.txt" && echo "view: written"
            """)
        for line in ("shown", "inside: ours", "kept", "outside: same", "outside: bytes another app",
                     "outside: holds theirs.txt ", "view: written"):
            self.assertIn(line + "\n", out, out)
        self.assertNotIn("inside: theirs seen", out)

    def test_missing_folder_is_not_made(self):
        # No such folder: none made, whether UserData is there or not; inside it is the view, and what is beside it
        # stays as it is.
        for setup in ("", "rm -r /data/UserData"):
            with self.subTest(setup=setup or "UserData there"):
                out = self.model(setup + r"""
                    ls -la --full-time /data /data/* > "$T/before"
                    "$VIEW_TESTS" "$T/view" /data/UserData/schwung sh -c '
                        test -f /data/UserData/schwung/ours.txt && echo "inside: ours"
                        cat /data/Settings/s.txt'
                    test -e /data/UserData/schwung && echo "outside: made"
                    ls -la --full-time /data /data/* > "$T/after"
                    cmp -s "$T/before" "$T/after" && echo "outside: same"
                    """)
                for line in ("shown", "inside: ours", "settings", "outside: same"):
                    self.assertIn(line + "\n", out, out)
                self.assertNotIn("outside: made", out)
                if setup:
                    self.assertIn("inside: ours", out)
                else:
                    self.assertIn("kept", self.model(r"""
                        "$VIEW_TESTS" "$T/view" /data/UserData/schwung cat /data/UserData/UserLibrary/a.txt"""))

    def test_new_files_in_data_reach_the_disk(self):
        # Written inside, by Melodee and by a program it starts, in the folders it writes to: there outside, whether
        # UserData or /data itself was covered.
        for setup in ("", "rm -r /data/UserData"):
            with self.subTest(setup=setup or "UserData there"):
                out = self.model(setup + r"""
                    "$VIEW_TESTS" "$T/view" /data/UserData/schwung sh -c '
                        echo autosave > /data/TempProjects/Temp-Project.xpj
                        sh -c "mkdir -p /data/UserContent/Projects && echo project > /data/UserContent/Projects/p.xpj"
                        test -d /data/UserData/UserLibrary && echo child > /data/UserData/UserLibrary/b.txt
                        true'
                    echo "outside: $(cat /data/TempProjects/Temp-Project.xpj) $(cat /data/UserContent/Projects/p.xpj)"
                    test -d /data/UserData && echo "outside: $(cat /data/UserData/UserLibrary/b.txt)"
                    """)
                self.assertIn("shown\n", out, out)
                self.assertIn("outside: autosave project\n", out, out)
                if not setup:
                    self.assertIn("outside: child\n", out, out)

    def test_folder_made_at_the_top_of_data(self):
        # /data covered (no UserData) and no TempProjects: made as Melodee makes it (its autosave's folder), it is made
        # on the disk, with the mode mkdir gives it outside, and is there inside at once: a file written and renamed
        # in it (as the autosave is) is there outside. One that is there already is used as it is.
        out = self.model(r"""
            rm -r /data/UserData /data/TempProjects
            "$VIEW_TESTS" - - --make /data/Control/inner
            "$VIEW_TESTS" "$T/view" /data/UserData/schwung --make "/data/TempProjects/Temp-Project_[ProjectData]" \
                --make /data/UserContent/Samples/User sh -c '
                    test -d "/data/TempProjects/Temp-Project_[ProjectData]" && echo "inside: made"
                    echo autosave > /data/TempProjects/Temp-Project.xpj.new
                    mv /data/TempProjects/Temp-Project.xpj.new /data/TempProjects/Temp-Project.xpj && echo "inside: renamed"
                    test -f /data/UserData/schwung/ours.txt && echo "inside: ours"'
            test -d "/data/TempProjects/Temp-Project_[ProjectData]" && echo "outside: there"
            echo "outside: $(cat /data/TempProjects/Temp-Project.xpj)"
            test "$(stat -c %a /data/TempProjects)" = "$(stat -c %a /data/Control)" && echo "outside: mode as mkdir's"
            test -d /data/UserContent/Samples/User && echo "outside: samples"
            test -e /data/UserData && echo "outside: UserData made"
            """)
        for line in ("shown", "make /data/TempProjects/Temp-Project_[ProjectData]: made",
                     "make /data/UserContent/Samples/User: made", "inside: made", "inside: renamed", "inside: ours",
                     "outside: there", "outside: autosave", "outside: mode as mkdir's", "outside: samples"):
            self.assertIn(line + "\n", out, out)
        self.assertNotIn("outside: UserData made", out)

    def test_storage_as_without_the_view(self):
        # The storage list Melodee reads (each device, its place, kind, read-only flag, free and total space) the same
        # with the view as without, whether the folder is there, UserData only, or neither (/data covered): the card it
        # picks its projects and samples from, and the internal storage's figures.
        for setup in ("mkdir -p /data/UserData/schwung", "", "rm -r /data/UserData"):
            with self.subTest(setup=setup or "UserData there"):
                out = self.model(setup + r"""
                    mkdir -p /media/card
                    mount -t tmpfs -o size=32m /dev/model-card /media/card
                    "$VIEW_TESTS" - - --storage > "$T/outside"
                    "$VIEW_TESTS" "$T/view" /data/UserData/schwung --storage > "$T/inside"
                    head -n 1 "$T/inside"
                    grep -c "^storage /dev/model-data /data tmpfs rw " "$T/outside" | sed "s/^/outside: data /"
                    grep -c "^storage /dev/model-card /media/card tmpfs rw " "$T/outside" | sed "s/^/outside: card /"
                    grep "^storage" "$T/inside" | cmp -s - "$T/outside" && echo "same list" || diff "$T/outside" "$T/inside"
                    """)
                for line in ("shown", "outside: data 1", "outside: card 1", "same list"):
                    self.assertIn(line + "\n", out, out)

    def test_folder_on_a_card_refused(self):
        # A place on a card (a mount under /media): not made private, which would keep a card lent mounted here, so not
        # shown, and still the namespace it started in.
        out = self.model(r"""
            mkdir -p /media/card
            mount -t tmpfs card /media/card
            mkdir -p /media/card/Schwung
            readlink /proc/self/ns/mnt > "$T/outer"
            "$VIEW_TESTS" "$T/view" /media/card/Schwung sh -c 'readlink /proc/self/ns/mnt > "$T/inner"'
            cmp -s "$T/outer" "$T/inner" && echo "same namespace"
            """)
        self.assertIn("not shown: /media/card/Schwung is not on a mount of its own\n", out, out)
        self.assertIn("same namespace\n", out, out)

    def test_card_can_be_unmounted(self):
        # The view holds no reference to the card: unmounted outside (edisksd lending it) it is gone inside too, and
        # mounted again outside it is back inside; unmounted inside, gone outside.
        out = self.model(r"""
            mkdir -p /media/card
            mount -t tmpfs card /media/card
            mkdir -p /media/card/Melodee/Schwung/modules
            echo synth > /media/card/Melodee/Schwung/modules/a.txt
            ln -s /media/card/Melodee/Schwung/modules "$T/view/modules"
            "$VIEW_TESTS" "$T/view" /data/UserData/schwung sh "$T/inner.sh" &
            inner=$!
            wait_for "$T/seen"
            umount /media/card && echo "outside: unmounted"
            touch "$T/unmounted"
            wait_for "$T/checked"
            mount -t tmpfs card /media/card
            touch "$T/mounted"
            wait $inner
            grep -q ' /media/card ' /proc/self/mountinfo && echo "outside: still mounted" || echo "outside: gone"
            """, inner=r"""
            wait_for() { n=0; until [ -e "$1" ]; do n=$((n + 1)); [ $n -lt 200 ] || { echo "no $1"; exit 1; }; sleep 0.05; done; }
            mounted() { grep -q ' /media/card ' /proc/self/mountinfo; }
            cat /data/UserData/schwung/modules/a.txt
            touch "$T/seen"
            wait_for "$T/unmounted"
            mounted && echo "inside: still mounted" || echo "inside: gone"
            touch "$T/checked"
            wait_for "$T/mounted"
            mounted && echo "inside: back"
            umount /media/card && echo "inside: unmounted"
            """)
        for line in ("shown", "synth", "outside: unmounted", "inside: gone", "inside: back", "inside: unmounted",
                     "outside: gone"):
            self.assertIn(line + "\n", out, out)

    def test_private_mounts_refused(self):
        # Mounts that are not shared (a card lent would stay mounted on one side): not shown, still the namespace it
        # started in, nothing made.
        out = self.model(r"""
            readlink /proc/self/ns/mnt > "$T/outer"
            "$VIEW_TESTS" "$T/view" /data/UserData/schwung sh -c '
                readlink /proc/self/ns/mnt > "$T/inner"
                test -e /data/UserData/schwung && echo "inside: made"
                true'
            cmp -s "$T/outer" "$T/inner" && echo "same namespace"
            """, shared=False)
        self.assertIn("not shown: ", out, out)
        self.assertIn("same namespace\n", out, out)
        self.assertNotIn("inside: made", out)

    def test_failure_part_way_changes_nothing(self):
        # Shared mounts, a place not there, but no view to show (a step after the namespace was made fails): back in
        # the namespace it started in, nothing covered, nothing made.
        out = self.model(r"""
            readlink /proc/self/ns/mnt > "$T/outer"
            "$VIEW_TESTS" "$T/no-view" /data/UserData/schwung sh -c '
                readlink /proc/self/ns/mnt > "$T/inner"
                test -e /data/UserData/schwung && echo "inside: made"
                grep -c " /data/UserData " /proc/self/mountinfo | sed "s/^/inside: covered /"'
            cmp -s "$T/outer" "$T/inner" && echo "same namespace"
            """)
        self.assertIn("not shown: ", out, out)
        self.assertIn("same namespace\n", out, out)
        self.assertIn("inside: covered 0\n", out, out)
        self.assertNotIn("inside: made", out)


if __name__ == "__main__":
    unittest.main()
