# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""/data/UserData shown to Melodee alone (src/melodee/schwung/private_view.h), against a model of the MPC's mounts made
in each test's own mount namespace: / and /media shared, /data a mount of its own (ext4 on the MPC, a tmpfs here, named
as a block device is so the storage list has it) holding UserData, TempProjects, UserContent and Settings, a card a
tmpfs under /media. tests/schwung/view_tests.cpp lays the view out and links it to the card as Melodee does, calls
show_at() as Melodee's main() does, makes folders as Melodee makes them, reads the storage list as Melodee reads it,
and runs a command in the namespace it is in then, as a program Melodee starts would (a module's); the test's own shell
is the rest of the MPC (edisksd lending the card, another app's files).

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
mkdir -p "$T/view/schwung"
echo mine > "$T/view/schwung/ours.txt"
# /data as the rest of the MPC sees it: each entry's kind, mode, owner, size and times, and each file's bytes.
snapshot() { find /data -printf '%p %y %m %U %G %s %T@ %C@\n' | sort; find /data -type f -exec md5sum {} + | sort; }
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

    # The three /data/UserData a unit may have: another app's schwung and breakbeat-samples in it (Kerem's MPC), there
    # without schwung, or not there (most MPCs). Their times set back, so a change to one is seen.
    USER_DATA = {
        "another app's": r"""
            mkdir -p /data/UserData/schwung /data/UserData/breakbeat-samples
            printf 'another app' > /data/UserData/schwung/theirs.txt
            printf 'beat' > /data/UserData/breakbeat-samples/b.wav
            touch -d '2020-01-02 03:04:05' /data/UserData/schwung/theirs.txt /data/UserData/breakbeat-samples/b.wav \
                /data/UserData/schwung /data/UserData/breakbeat-samples /data/UserData/UserLibrary /data/UserData /data
            """,
        "without schwung": "touch -d '2020-01-02 03:04:05' /data/UserData /data\n",
        "not there": "rm -r /data/UserData\ntouch -d '2020-01-02 03:04:05' /data\n",
    }
    # What a module writes: a name of its own at the top, in UserLibrary and war_bells_presets as Schwung's modules do,
    # in Schwung's folder; and whether it sees what another app keeps there.
    WRITES = r"""
        mkdir -p /data/UserData/new && echo x > /data/UserData/new/x && echo "inside: x"
        mkdir -p /data/UserData/UserLibrary/Samples && echo y > /data/UserData/UserLibrary/Samples/y && echo "inside: y"
        mkdir -p /data/UserData/war_bells_presets/Loops && echo w > /data/UserData/war_bells_presets/Loops/w \
            && echo "inside: w"
        echo z > /data/UserData/schwung/z && echo "inside: z"
        for theirs in UserLibrary/a.txt schwung/theirs.txt breakbeat-samples/b.wav; do
            test -e "/data/UserData/$theirs" && echo "inside: $theirs seen"
        done
        true
        """

    def test_what_a_module_writes_stays_off_internal_storage(self):
        # The view laid out as Melodee lays it out, a module loaded from the card: /data byte for byte and time for
        # time as it was, whatever /data/UserData there is; what went to UserLibrary and war_bells_presets is on the
        # card, the rest in the view in RAM, gone when Melodee starts again. Nothing another app keeps there is seen.
        for name, setup in self.USER_DATA.items():
            with self.subTest(user_data=name):
                out = self.model(setup + r"""
                    mkdir -p /media/card
                    mount -t tmpfs card /media/card
                    mkdir -p /media/card/Melodee/Schwung/modules/sound_generators/synth
                    snapshot > "$T/before"
                    "$VIEW_TESTS" --start "$T/view" "$T/code"
                    "$VIEW_TESTS" --card "$T/view" "$T/code" /media/card/Melodee/Schwung
                    "$VIEW_TESTS" --module /media/card/Melodee/Schwung
                    "$VIEW_TESTS" "$T/view" /data/UserData sh "$T/inner.sh"
                    snapshot > "$T/after"
                    cmp -s "$T/before" "$T/after" && echo "outside: same" || diff "$T/before" "$T/after"
                    C=/media/card/Melodee/Schwung/UserData
                    echo "card: $(cat $C/UserLibrary/Samples/y) $(cat $C/war_bells_presets/Loops/w)"
                    echo "view: $(cat "$T/view/new/x") $(cat "$T/view/schwung/z")"
                    "$VIEW_TESTS" --start "$T/view" "$T/code"
                    echo "started again: $(ls -A "$T/view" | tr '\n' ' ')/ $(ls -A "$T/view/schwung" | tr '\n' ' ')"
                    test -d /media/card/Melodee/Schwung/modules/sound_generators/synth && synth=synth
                    echo "card kept: $(cat $C/UserLibrary/Samples/y) $(cat $C/war_bells_presets/Loops/w) $synth"
                    """, inner=self.WRITES)
                for line in ("shown", "inside: x", "inside: y", "inside: w", "inside: z", "outside: same",
                             "card: y w", "view: x z", "started again: move-anything schwung / host shadow shared ",
                             "card kept: y w synth"):
                    self.assertIn(line + "\n", out, out)
                self.assertNotIn(" seen\n", out, out)

    def test_card_away_nothing_reaches_internal_storage(self):
        # No card (none in, or set_card() told it was lent): what the module writes stays in RAM. The card lent while
        # the view still leads to it: what goes to it fails, and a module loaded then makes no card folder. Either way
        # /data is as it was and nothing is under the card's empty mount point. The card back: UserLibrary leads to it
        # again, what was in RAM under that name gone.
        for name, setup in self.USER_DATA.items():
            with self.subTest(user_data=name):
                out = self.model(setup + r"""
                    mkdir -p /media/card
                    "$VIEW_TESTS" --start "$T/view" "$T/code"
                    "$VIEW_TESTS" --card "$T/view" "$T/code"
                    snapshot > "$T/before"
                    "$VIEW_TESTS" "$T/view" /data/UserData sh "$T/inner.sh" | sed 's/^/none /'
                    echo "none view: $(cat "$T/view/new/x" "$T/view/UserLibrary/Samples/y" "$T/view/schwung/z" | tr '\n' ' ')"
                    mount -t tmpfs card /media/card
                    mkdir -p /media/card/Melodee/Schwung/modules/sound_generators/synth
                    "$VIEW_TESTS" --card "$T/view" "$T/code" /media/card/Melodee/Schwung
                    "$VIEW_TESTS" --module /media/card/Melodee/Schwung
                    test -e "$T/view/UserLibrary/Samples/y" && echo "back: RAM's y still seen"
                    "$VIEW_TESTS" "$T/view" /data/UserData sh "$T/inner.sh" | sed 's/^/back /'
                    echo "back card: $(cat /media/card/Melodee/Schwung/UserData/UserLibrary/Samples/y)"
                    umount /media/card
                    "$VIEW_TESTS" --module /media/card/Melodee/Schwung | sed 's/^/lent /'
                    "$VIEW_TESTS" "$T/view" /data/UserData sh "$T/inner.sh" 2>/dev/null | sed 's/^/lent /'
                    snapshot > "$T/after"
                    cmp -s "$T/before" "$T/after" && echo "outside: same" || diff "$T/before" "$T/after"
                    echo "mount point holds: $(ls -A /media/card | wc -l)"
                    """, inner=self.WRITES)
                for line in ("none shown", "none inside: x", "none inside: y", "none inside: w", "none inside: z",
                             "none view: x y z ", "back shown", "back inside: y", "back card: y",
                             "lent no card folders: No such file or directory", "lent shown",
                             "lent inside: x", "lent inside: z", "outside: same", "mount point holds: 0"):
                    self.assertIn(line + "\n", out, out)
                for line in ("back: RAM's y still seen", "lent inside: y", "lent inside: w", " seen\n"):
                    self.assertNotIn(line, out, out)

    # What Schwung's modules keep by name in Schwung's folder and beside it (the catalog's 149 on 2026-12-16): folders
    # (made on the card as a module loads), and files a module writes through the name (fopen: no link of the card's
    # made for it, the file made on the card through it). Schwung's folder by its old name (move-anything: eucalypso
    # logs there) is the view's own.
    DATA_FOLDERS = ("cache config module_data beatbank groovebank clementine-xt concat-cache corpora helm-config "
                    "vial-config surge-config tinyvoice-banks midi recordings presets").split()
    DATA_FILES = "forge_kits.dat weird_dreams_kits.dat webstream_search_history.json yt_search_history.json".split()
    DATA_WRITES = r"""
        for d in FOLDERS; do
            mkdir -p "/data/UserData/schwung/$d/in" && echo "$d" > "/data/UserData/schwung/$d/in/f" && echo "inside: $d"
        done
        for d in pianoteq war_bells_presets; do
            mkdir -p "/data/UserData/$d/in" && echo "$d" > "/data/UserData/$d/in/f" && echo "inside: $d"
        done
        for f in FILES; do echo "$f" > "/data/UserData/schwung/$f" && echo "inside: $f"; done
        echo loop > /data/UserData/war_bells_loop.wav && echo "inside: war_bells_loop.wav"
        echo log >> /data/UserData/move-anything/eucalypso.log && echo "inside: eucalypso.log"
        test -L /data/UserData/move-anything/shared && echo "inside: move-anything/shared"
        true
        """

    def test_module_data_leads_to_the_card(self):
        out = self.model(r"""
            mkdir -p /media/card
            mount -t tmpfs card /media/card
            S=/media/card/Melodee/Schwung
            mkdir -p $S/modules/sound_generators/synth
            snapshot > "$T/before"
            "$VIEW_TESTS" --start "$T/view" "$T/code"
            "$VIEW_TESTS" --card "$T/view" "$T/code" $S
            "$VIEW_TESTS" --module $S
            "$VIEW_TESTS" "$T/view" /data/UserData sh "$T/inner.sh"
            snapshot > "$T/after"
            cmp -s "$T/before" "$T/after" && echo "outside: same" || diff "$T/before" "$T/after"
            for d in FOLDERS; do echo "card: $d $(cat $S/$d/in/f)"; done
            for d in pianoteq war_bells_presets; do echo "card: $d $(cat $S/UserData/$d/in/f)"; done
            for f in FILES; do test -f $S/$f && ! test -L $S/$f && echo "card: $f $(cat $S/$f)"; done
            echo "card: loop $(cat $S/UserData/war_bells_loop.wav)"
            test -f "$T/view/schwung/eucalypso.log" && echo "view: eucalypso.log"
            test -e $S/eucalypso.log -o -e $S/UserData/move-anything && echo "card: move-anything"
            # Started again: what is on the card seen again through the view; the files' links made whether or not
            # the card has them.
            "$VIEW_TESTS" --start "$T/view" "$T/code"
            "$VIEW_TESTS" --card "$T/view" "$T/code" $S
            echo "again: $(cat "$T/view/schwung/cache/in/f" "$T/view/pianoteq/in/f" "$T/view/schwung/forge_kits.dat" \
                "$T/view/war_bells_loop.wav" | tr '\n' ' ')"
            # Saved by a temporary file renamed over the name (mv), which no module of the catalog does for these files
            # (2026-12-16: Forge and Weird Dreams write theirs with fopen alone, War Bells its loop with fopen and
            # removes only its slots, Webstream renames into config/ and only reads these two): as it is today, the
            # link gives way to a file in RAM and the card's file stays as it was; at the next card pass, the same card
            # or another, the link is back and what was saved is gone.
            "$VIEW_TESTS" "$T/view" /data/UserData sh -c 'cd /data/UserData/schwung && echo renamed > forge_kits.dat.tmp \
                && mv forge_kits.dat.tmp forge_kits.dat && echo "renamed inside: $(cat forge_kits.dat)"'
            state() {
                test -L "$T/view/schwung/forge_kits.dat" && echo "$1: a link" || echo "$1: $(cat "$T/view/schwung/forge_kits.dat") in RAM"
                echo "$1: card $(cat $S/forge_kits.dat)"
            }
            state renamed
            "$VIEW_TESTS" --card "$T/view" "$T/code" $S
            state "same card"
            "$VIEW_TESTS" --card "$T/view" "$T/code" /media/other
            "$VIEW_TESTS" --card "$T/view" "$T/code" $S
            state "card again"
            rm $S/yt_search_history.json
            "$VIEW_TESTS" --card "$T/view" "$T/code" /media/other
            "$VIEW_TESTS" --card "$T/view" "$T/code" $S
            echo "linked: $(readlink "$T/view/schwung/yt_search_history.json") $(readlink "$T/view/move-anything")"
            # Lent: the links lead to the empty mount point, where nothing is made.
            umount /media/card
            "$VIEW_TESTS" "$T/view" /data/UserData sh "$T/inner.sh" 2>/dev/null | sed 's/^/lent /'
            echo "mount point holds: $(ls -A /media/card | wc -l)"
            """.replace("FOLDERS", " ".join(self.DATA_FOLDERS)).replace("FILES", " ".join(self.DATA_FILES)),
            inner=self.DATA_WRITES.replace("FOLDERS", " ".join(self.DATA_FOLDERS)).replace("FILES", " ".join(self.DATA_FILES)))
        expected = ["shown", "outside: same", "card: loop loop", "view: eucalypso.log", "inside: eucalypso.log",
                    "inside: move-anything/shared", "again: cache pianoteq forge_kits.dat loop ",
                    "linked: /media/card/Melodee/Schwung/yt_search_history.json schwung", "mount point holds: 0",
                    "lent inside: eucalypso.log", "renamed inside: renamed", "renamed: renamed in RAM",
                    "renamed: card forge_kits.dat", "same card: a link", "same card: card forge_kits.dat",
                    "card again: a link", "card again: card forge_kits.dat"]
        expected += [f"inside: {d}" for d in self.DATA_FOLDERS + ["pianoteq", "war_bells_presets"] + self.DATA_FILES]
        expected += [f"card: {d} {d}" for d in self.DATA_FOLDERS + ["pianoteq", "war_bells_presets"] + self.DATA_FILES]
        for line in expected:
            self.assertIn(line + "\n", out, out)
        self.assertNotIn("card: move-anything", out, out)
        for name in self.DATA_FOLDERS + ["pianoteq", "war_bells_presets"] + self.DATA_FILES + ["war_bells_loop.wav"]:
            self.assertNotIn(f"lent inside: {name}\n", out, out)

    def test_schwung_folder_made_a_link_by_a_module(self):
        # A module put a link to the card where Schwung's folder is in the view (rm -r and ln -s through
        # /data/UserData/schwung), or a file: at the next card change, and with the same card again, it is a folder in
        # RAM again with its code's links, and nothing on the card it led to is removed or replaced.
        for made in ("ln -s /media/card/Melodee/Schwung", "touch"):
            with self.subTest(made=made):
                out = self.model(r"""
                    mkdir -p /media/card /media/other
                    mount -t tmpfs card /media/card
                    mount -t tmpfs other /media/other
                    S=/media/card/Melodee/Schwung
                    mkdir -p $S/modules/sound_generators/synth $S/presets $S/cache $S/UserData/UserLibrary
                    echo synth > $S/modules/sound_generators/synth/module.json
                    echo preset > $S/presets/p.json
                    echo cached > $S/cache/c.json
                    "$VIEW_TESTS" --start "$T/view" "$T/code"
                    "$VIEW_TESTS" --card "$T/view" "$T/code" $S
                    rm -r "$T/view/schwung" && MADE "$T/view/schwung"
                    find $S | sort > "$T/before"
                    "$VIEW_TESTS" --card "$T/view" "$T/code" /media/other/Melodee/Schwung
                    "$VIEW_TESTS" --card "$T/view" "$T/code" $S
                    rm -r "$T/view/schwung" && MADE "$T/view/schwung"
                    "$VIEW_TESTS" --card "$T/view" "$T/code" $S
                    find $S | sort > "$T/after"
                    cmp -s "$T/before" "$T/after" && echo "card: same" || diff "$T/before" "$T/after"
                    echo "card: $(cat $S/modules/sound_generators/synth/module.json) $(cat $S/presets/p.json) $(cat $S/cache/c.json)"
                    test -L $S/modules || test -L $S/presets || test -L $S/cache && echo "card: a link made on it"
                    test -d "$T/view/schwung" && ! test -L "$T/view/schwung" && echo "view: a folder"
                    echo "view: $(readlink "$T/view/schwung/shared") $(readlink "$T/view/schwung/modules")"
                    """.replace("MADE", made))
                for line in ("card: same", "card: synth preset cached", "view: a folder"):
                    self.assertIn(line + "\n", out, out)
                self.assertRegex(out, r"view: /\S+/code/shared /media/card/Melodee/Schwung/modules\n")
                self.assertNotIn("card: a link made on it", out, out)

    def test_links_a_module_makes_in_breakbeat_samples(self):
        # Breakbeat links its own samples (Built-in) and UserLibrary's (User Library) into breakbeat-samples each time
        # it starts, and reads its breaks through them. The card (exFAT on the MPC, here nosymfollow) can hold no link
        # and follow none, so that folder is one in RAM in the view: the module's links there, and one to each entry
        # of the card's (the user's own breaks), made again for each card. Nothing is made on the card.
        out = self.model(r"""
            mkdir -p /media/card
            mount -t tmpfs card /media/card
            S=/media/card/Melodee/Schwung
            mkdir -p $S/modules/sound_generators/breakbeat/samples $S/UserData/breakbeat-samples/Mine \
                $S/UserData/UserLibrary/Samples
            echo amen > $S/modules/sound_generators/breakbeat/samples/amen.wav
            echo mine > $S/UserData/breakbeat-samples/Mine/m.wav
            mount -o remount,nosymfollow /media/card 2>/dev/null || echo "no nosymfollow"
            "$VIEW_TESTS" --start "$T/view" "$T/code"
            "$VIEW_TESTS" --card "$T/view" "$T/code" $S
            "$VIEW_TESTS" "$T/view" /data/UserData sh -c '
                B=/data/UserData/breakbeat-samples
                ln -s /data/UserData/schwung/modules/sound_generators/breakbeat/samples "$B/Built-in" && echo "inside: linked"
                ln -s /data/UserData/UserLibrary/Samples "$B/User Library" && echo "inside: linked library"
                echo "inside: $(cat "$B/Built-in/amen.wav") $(cat "$B/Mine/m.wav")"
                test -d "$B/User Library" && echo "inside: library seen"'
            find $S/UserData/breakbeat-samples | sort | sed "s/^/card: /"
            # A new card's entries, and the module's links kept till Melodee starts again.
            mkdir -p $S/UserData/breakbeat-samples/More
            "$VIEW_TESTS" --card "$T/view" "$T/code" /media/other
            "$VIEW_TESTS" --card "$T/view" "$T/code" $S
            ls "$T/view/breakbeat-samples" | tr '\n' ' ' | sed "s/^/view: /"; echo
            """)
        for line in ("inside: linked", "inside: linked library", "inside: amen mine", "inside: library seen",
                     "view: Built-in Mine More User Library "):
            self.assertIn(line + "\n", out, out)
        self.assertEqual([l for l in out.splitlines() if l.startswith("card: ")],
                         ["card: /media/card/Melodee/Schwung/UserData/breakbeat-samples",
                          "card: /media/card/Melodee/Schwung/UserData/breakbeat-samples/Mine",
                          "card: /media/card/Melodee/Schwung/UserData/breakbeat-samples/Mine/m.wav"], out)

    def test_names_beside_their_new_names(self):
        # A card holding X and X.new, in Schwung's folder and in UserData, whichever its folder lists first: both
        # linked, each to its own, and nothing left in the view under a name of the links' own making.
        out = self.model(r"""
            mkdir -p /media/card
            mount -t tmpfs card /media/card
            S=/media/card/Melodee/Schwung
            mkdir -p $S/UserData
            for pair in "cache cache.new" "keep.new keep"; do (cd $S && mkdir $pair); done
            for pair in "Extra Extra.new" "Loops.new Loops"; do (cd $S/UserData && mkdir $pair); done
            "$VIEW_TESTS" --start "$T/view" "$T/code"
            "$VIEW_TESTS" --card "$T/view" "$T/code" $S
            for n in cache cache.new keep keep.new; do echo "schwung/$n -> $(readlink "$T/view/schwung/$n")"; done
            for n in Extra Extra.new Loops Loops.new; do echo "$n -> $(readlink "$T/view/$n")"; done
            echo "hidden: $(ls -A "$T/view" "$T/view/schwung" | grep -c '^\.')"
            """)
        for n in ("cache", "cache.new", "keep", "keep.new"):
            self.assertIn(f"schwung/{n} -> /media/card/Melodee/Schwung/{n}\n", out, out)
        for n in ("Extra", "Extra.new", "Loops", "Loops.new"):
            self.assertIn(f"{n} -> /media/card/Melodee/Schwung/UserData/{n}\n", out, out)
        self.assertIn("hidden: 0\n", out, out)

    def test_missing_folder_is_not_made(self):
        # No such folder: none made, whether UserData is there without schwung or not there at all; inside it is the
        # view, and what is beside it on /data stays as it is. The real UserData's own entries are not seen inside.
        for setup in ("", "rm -r /data/UserData"):
            with self.subTest(setup=setup or "UserData there"):
                out = self.model(setup + r"""
                    ls -la --full-time /data /data/* > "$T/before"
                    "$VIEW_TESTS" "$T/view" /data/UserData sh -c '
                        test -f /data/UserData/schwung/ours.txt && echo "inside: ours"
                        test -e /data/UserData/UserLibrary && echo "inside: UserLibrary seen"
                        cat /data/Settings/s.txt'
                    test -e /data/UserData/schwung && echo "outside: made"
                    ls -la --full-time /data /data/* > "$T/after"
                    cmp -s "$T/before" "$T/after" && echo "outside: same"
                    """)
                for line in ("shown", "inside: ours", "settings", "outside: same"):
                    self.assertIn(line + "\n", out, out)
                self.assertNotIn("outside: made", out)
                self.assertNotIn("UserLibrary seen", out)

    def test_new_files_in_data_reach_the_disk(self):
        # Written inside, by Melodee and by a program it starts, in the folders it writes to: there outside, whether
        # UserData was there or /data itself was covered.
        for setup in ("", "rm -r /data/UserData"):
            with self.subTest(setup=setup or "UserData there"):
                out = self.model(setup + r"""
                    "$VIEW_TESTS" "$T/view" /data/UserData sh -c '
                        echo autosave > /data/TempProjects/Temp-Project.xpj
                        sh -c "mkdir -p /data/UserContent/Projects && echo project > /data/UserContent/Projects/p.xpj"'
                    echo "outside: $(cat /data/TempProjects/Temp-Project.xpj) $(cat /data/UserContent/Projects/p.xpj)"
                    """)
                self.assertIn("shown\n", out, out)
                self.assertIn("outside: autosave project\n", out, out)

    def test_folder_made_at_the_top_of_data(self):
        # /data covered (no UserData) and no TempProjects: made as Melodee makes it (its autosave's folder), it is made
        # on the disk, with the mode mkdir gives it outside, and is there inside at once: a file written and renamed
        # in it (as the autosave is) is there outside. One that is there already is used as it is.
        out = self.model(r"""
            rm -r /data/UserData /data/TempProjects
            "$VIEW_TESTS" - - --make /data/Control/inner
            "$VIEW_TESTS" "$T/view" /data/UserData --make "/data/TempProjects/Temp-Project_[ProjectData]" \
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
        # with the view as without, whether UserData is there with schwung in it, without, or not there (/data
        # covered): the card it picks its projects and samples from, and the internal storage's figures.
        for setup in ("mkdir -p /data/UserData/schwung", "", "rm -r /data/UserData"):
            with self.subTest(setup=setup or "UserData there"):
                out = self.model(setup + r"""
                    mkdir -p /media/card
                    mount -t tmpfs -o size=32m /dev/model-card /media/card
                    "$VIEW_TESTS" - - --storage > "$T/outside"
                    "$VIEW_TESTS" "$T/view" /data/UserData --storage > "$T/inside"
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
            mkdir -p /media/card/Melodee/Schwung/modules /media/card/Melodee/Schwung/UserData/UserLibrary
            echo synth > /media/card/Melodee/Schwung/modules/a.txt
            echo sample > /media/card/Melodee/Schwung/UserData/UserLibrary/s.wav
            "$VIEW_TESTS" --start "$T/view" "$T/code"
            "$VIEW_TESTS" --card "$T/view" "$T/code" /media/card/Melodee/Schwung
            "$VIEW_TESTS" "$T/view" /data/UserData sh "$T/inner.sh" &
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
            cat /data/UserData/schwung/modules/a.txt /data/UserData/UserLibrary/s.wav
            touch "$T/seen"
            wait_for "$T/unmounted"
            mounted && echo "inside: still mounted" || echo "inside: gone"
            touch "$T/checked"
            wait_for "$T/mounted"
            mounted && echo "inside: back"
            umount /media/card && echo "inside: unmounted"
            """)
        for line in ("shown", "synth", "sample", "outside: unmounted", "inside: gone", "inside: back", "inside: unmounted",
                     "outside: gone"):
            self.assertIn(line + "\n", out, out)

    def test_private_mounts_refused(self):
        # Mounts that are not shared (a card lent would stay mounted on one side): not shown, still the namespace it
        # started in, nothing made.
        out = self.model(r"""
            readlink /proc/self/ns/mnt > "$T/outer"
            "$VIEW_TESTS" "$T/view" /data/UserData sh -c '
                readlink /proc/self/ns/mnt > "$T/inner"
                test -e /data/UserData/schwung && echo "inside: made"
                true'
            cmp -s "$T/outer" "$T/inner" && echo "same namespace"
            """, shared=False)
        self.assertIn("not shown: ", out, out)
        self.assertIn("same namespace\n", out, out)
        self.assertNotIn("inside: made", out)

    def test_failure_part_way_changes_nothing(self):
        # Shared mounts, but no view to show (a step after the namespace was made fails, after /data was covered where
        # UserData is not there): back in the namespace it started in, nothing covered, nothing made.
        for setup, made in (("", "/data/UserData/schwung"), ("rm -r /data/UserData", "/data/UserData")):
            with self.subTest(setup=setup or "UserData there"):
                out = self.model(setup + r"""
                    readlink /proc/self/ns/mnt > "$T/outer"
                    "$VIEW_TESTS" "$T/no-view" /data/UserData sh -c '
                        readlink /proc/self/ns/mnt > "$T/inner"
                        test -e MADE && echo "inside: made"
                        grep -c -e " /data/UserData " -e melodee-schwung /proc/self/mountinfo | sed "s/^/inside: covered /"'
                    cmp -s "$T/outer" "$T/inner" && echo "same namespace"
                    """.replace("MADE", made))
                self.assertIn("not shown: ", out, out)
                self.assertIn("same namespace\n", out, out)
                self.assertIn("inside: covered 0\n", out, out)
                self.assertNotIn("inside: made", out)

    # The MPC's resolver: /etc/resolv.conf leads to connman's file in /run (a tmpfs of its own, shared), which names a
    # resolver on localhost alone. RESOLVER is that link (in $T here, as the tests cannot replace the container's).
    RESOLVER = r"""
        mkdir -p /run && mount -t tmpfs run /run && mkdir /run/connman /run/melodee
        printf 'nameserver ::1\nnameserver 127.0.0.1\n' > /run/connman/resolv.conf
        ln -s /run/connman/resolv.conf "$T/resolv.conf"
        """
    SYSTEM = r"""
        echo "system: $(tr '\n' ' ' < /run/connman/resolv.conf)"
        grep -c " /run/connman" /proc/self/mountinfo | sed "s/^/system mounts: /"
        ls /run/connman | tr '\n' ' ' | sed "s/^/system files: /"; echo
        """

    def test_name_servers_shown_to_modules_alone(self):
        # A lease's name servers in place of connman's file, in Melodee's namespace alone, its programs' too: changed
        # in place, then the system's file again when the lease goes. Nothing of the system's changed meanwhile.
        out = self.model(self.RESOLVER + r"""
            "$VIEW_TESTS" "$T/view" /data/UserData --names 192.0.2.53,198.51.100.7 "$T/resolv.conf" /run/melodee/resolv.conf \
                --cat "$T/resolv.conf" --sh 'stat -L -c "inode %i" "$T/resolv.conf" > "$T/first"' \
                --sh 'stat -L -c "%s" "$T/resolv.conf" > "$T/first-size"' \
                --names 203.0.113.9 "$T/resolv.conf" /run/melodee/resolv.conf --cat "$T/resolv.conf" \
                --sh 'stat -L -c "inode %i" "$T/resolv.conf" > "$T/second"; cmp -s "$T/first" "$T/second" && echo "in place"' \
                --sh 'echo "sizes: $(cat "$T/first-size") $(stat -L -c "%s" "$T/resolv.conf")"' \
                --sh 'grep -c " /run/connman/resolv.conf " /proc/self/mountinfo | sed "s/^/inside mounts: /"' \
                --sh 'echo x >> "$T/resolv.conf" 2>/dev/null && echo "inside: written"; true' \
                --sh 'echo "$(cat /run/connman/resolv.conf | tr "\n" " ")" > "$T/seen-inside"' \
                sh -c 'echo "program: $(tr "\n" " " < "$T/resolv.conf")"' > "$T/out" 2>&1
            cat "$T/out"
            """ + self.SYSTEM + r"""
            "$VIEW_TESTS" "$T/view" /data/UserData --names 192.0.2.53 "$T/resolv.conf" /run/melodee/resolv.conf \
                --names "" "$T/resolv.conf" /run/melodee/resolv.conf --cat "$T/resolv.conf" \
                --sh 'grep -c " /run/connman/resolv.conf " /proc/self/mountinfo | sed "s/^/after: mounts /"'
            """)
        self.assertIn("shown\nnames: shown\n", out, out)
        self.assertIn("for Schwung's modules; nameserver 192.0.2.53; nameserver 198.51.100.7; #", out, out)
        self.assertIn("nameserver 203.0.113.9; #", out, out)
        self.assertIn("in place\n", out, out)
        # One length whatever the servers (a last comment line fills it): a change is one write over the old text,
        # never a moment empty or short, and leaves no line of the old after it.
        self.assertIn("sizes: 256 256\n", out, out)
        self.assertIn("inside mounts: 1\n", out, out)
        self.assertNotIn("inside: written", out)
        program = next(l for l in out.splitlines() if l.startswith("program: "))
        self.assertEqual(program.split(), ["program:", "#", "Melodee:", "the", "name", "servers", "of", "the", "computer's",
                                           "shared", "internet,", "for", "Schwung's", "modules", "nameserver", "203.0.113.9",
                                           "#"], out)
        # The system's: connman's file as it was, no mount on it, nothing made beside it.
        self.assertIn("system: nameserver ::1 nameserver 127.0.0.1 \n", out, out)
        self.assertIn("system mounts: 0\n", out, out)
        self.assertIn("system files: resolv.conf \n", out, out)
        # The lease gone: connman's file seen again, nothing mounted on it.
        self.assertIn("names: shown\nnames: shown\n", out, out)
        self.assertIn(": nameserver ::1; nameserver 127.0.0.1\nafter: mounts 0\n", out, out)

    def test_name_servers_where_they_cannot_be_shown(self):
        # connman's file not there yet: nothing shown, nothing made in its place; shown once it is there. Its file
        # replaced by a new one (connman's rename, in the system's namespace): shown again on it. Melodee not in a namespace of its own, or the
        # file on / (no mount of its own): refused, nothing changed. A server that is not one: refused.
        out = self.model(self.RESOLVER + r"""
            rm /run/connman/resolv.conf
            "$VIEW_TESTS" "$T/view" /data/UserData --names 192.0.2.53 "$T/resolv.conf" /run/melodee/resolv.conf \
                --sh 'ls /run/connman | wc -l | sed "s/^/files: /"' \
                --sh 'printf "nameserver ::1\n" > /run/connman/resolv.conf; sleep 1.1' \
                --names 192.0.2.53 "$T/resolv.conf" /run/melodee/resolv.conf --cat "$T/resolv.conf" \
                --sh "nsenter --mount=/proc/$$/ns/mnt sh -c 'printf \"nameserver 127.0.0.1\\n\" > /run/connman/new; mv /run/connman/new /run/connman/resolv.conf'" \
                --cat "$T/resolv.conf" \
                --names 192.0.2.53 "$T/resolv.conf" /run/melodee/resolv.conf --cat "$T/resolv.conf" \
                --names "192.0.2.53
nameserver 6.6.6.6" "$T/resolv.conf" /run/melodee/resolv.conf
            echo "system: $(tr '\n' ' ' < /run/connman/resolv.conf)"
            # Refused pass after pass (connman's file not there), the file is written only when the servers change.
            rm /run/connman/resolv.conf
            "$VIEW_TESTS" "$T/view" /data/UserData --names 192.0.2.53 "$T/resolv.conf" /run/melodee/resolv.conf \
                --sh 'printf "kept\n" > /run/melodee/resolv.conf' \
                --names 192.0.2.53 "$T/resolv.conf" /run/melodee/resolv.conf --sh 'sleep 1.1' \
                --names 192.0.2.53 "$T/resolv.conf" /run/melodee/resolv.conf --cat /run/melodee/resolv.conf \
                --names 198.51.100.7 "$T/resolv.conf" /run/melodee/resolv.conf --cat /run/melodee/resolv.conf 2>&1 \
                | grep '^cat ' | sed 's/^/refused /'
            printf 'nameserver 127.0.0.1\n' > /run/connman/resolv.conf
            "$VIEW_TESTS" - - --names 192.0.2.53 "$T/resolv.conf" /run/melodee/resolv.conf
            printf 'nameserver ::1\n' > "$T/on-root.conf"
            "$VIEW_TESTS" "$T/view" /data/UserData --names 192.0.2.53 "$T/on-root.conf" /run/melodee/resolv.conf \
                --cat "$T/on-root.conf"
            """)
        lines = out.splitlines()
        self.assertTrue(any(l.startswith("names: not shown: ") and "leads to nothing" in l for l in lines), out)
        self.assertIn("files: 0\n", out, out)
        self.assertIn("names: shown\n", out, out)
        # Shown, then connman's new file (the bind on the old one gone with it), then shown again on the new one.
        last = lambda l: [x for x in l.split(": ", 1)[1].split("; ") if x.startswith("nameserver")][-1]
        self.assertEqual([last(l) for l in lines if l.startswith("cat ")][:3],
                         ["nameserver 192.0.2.53", "nameserver 127.0.0.1", "nameserver 192.0.2.53"], out)
        self.assertTrue(any(l.startswith("names: not shown: ") and "not a name server" in l for l in lines), out)
        self.assertIn("system: nameserver 127.0.0.1 \n", out, out)
        refused = [l.split(": ", 1)[1] for l in lines if l.startswith("refused cat ")]
        self.assertEqual(len(refused), 2, out)
        self.assertEqual(refused[0], "kept", out)
        self.assertIn("; nameserver 198.51.100.7; #", refused[1], out)
        self.assertTrue(any(l.startswith("names: not shown: ") and "namespace of Melodee's own" in l for l in lines), out)
        self.assertTrue(any(l.startswith("names: not shown: ") and "not on a mount of its own" in l for l in lines), out)
        self.assertIn(": nameserver ::1\n", out.split("not on a mount of its own", 1)[-1], out)


if __name__ == "__main__":
    unittest.main()
