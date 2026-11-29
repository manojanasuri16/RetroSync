#!/usr/bin/env python3
""""Delete on this phone when deleted on Android" (mirror_delete) for backup
folders, end to end: the C++ engine (build/rssync_cli) against the real
pc/retrosyncd.py and, when it is built, the Kotlin server of the Android app
(android/engine/build/libs/engine-all.jar, run headless).

Run:  sh native-app/tests/run.sh            (all native tests)
      python3 native-app/tests/test_mirror.py -k Kotlin
"""

import os
import shutil
import socket
import subprocess
import tempfile
import threading
import unittest

import test_native
from test_native import KEY, DEVICE, Rig, rssync, pyengine

ROOT = test_native.ROOT
JAR = os.environ.get("RS_KOTLIN_JAR", os.path.join(ROOT, "android", "engine", "build", "libs",
                                                   "engine-all.jar"))
HAVE_JAVA = shutil.which("java") is not None and os.path.isfile(JAR)


class Result(object):
    def __init__(self, code, out, err):
        self.code = code
        self.out = out
        self.log = err
        self.stats = rssync.Stats(out) if code == 0 else None
        self.deleted = self.pending = self.kept = self.blocked = None
        for line in out.splitlines():
            if line.startswith("MIRROR "):
                self.deleted, self.pending, self.kept, self.blocked = \
                    [int(x) for x in line.split(" ")[1:]]


class MirrorMixin(object):
    """Rig helpers for the mirror tests (mixed into either server's rig)."""

    def msync(self, mirror=1, approve=0, env=None):
        fol = self.cfg.folders[0]
        args = [test_native.CLI, "sync", "--host", self.cfg.server, "--port",
                str(self.cfg.port), "--key", self.cfg.key, "--device", self.cfg.device,
                "--folder", fol.name, "--local", fol.local, "--mode", fol.mode,
                "--state", self.cfg.state_dir(), "--mirror-delete", str(mirror),
                "--approve", str(approve)]
        e = dict(os.environ)
        e["RS_LOG"] = "1"
        if env:
            e.update(env)
        p = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120,
                           env=e)
        return Result(p.returncode, p.stdout.decode("utf-8", "replace"),
                      p.stderr.decode("utf-8", "replace"))

    def pc_delete(self, rel):
        os.remove(os.path.join(self.pc_root, rel.replace("/", os.sep)))

    def trash_files(self):
        """{rel: bytes} of everything in this phone's trash for the folder."""
        out = {}
        base = os.path.join(self.cfg.state_dir(), "trash", "photos")
        for dp, dn, fn in os.walk(base):
            for n in fn:
                full = os.path.join(dp, n)
                rel = os.path.relpath(full, base).replace(os.sep, "/")
                rel = rel.split("/", 1)[1]          # drop the time stamp folder
                with open(full, "rb") as f:
                    out[rel] = f.read()
        return out

    def state_paths(self):
        path = os.path.join(self.cfg.state_dir(), "state", "photos.txt")
        out = []
        if os.path.exists(path):
            with open(path) as f:
                for line in f:
                    if line.strip():
                        out.append(rssync.dec(line.split("\t")[0]))
        return sorted(out)

    def marker(self):
        return os.path.join(self.cfg.state_dir(), "state", "photos.mirror")


class PyRig(MirrorMixin, Rig):
    pass


class KotlinRig(MirrorMixin, Rig):
    """test_native.Rig with the Android app's Kotlin server (headless jar)."""

    def __init__(self, mode="sendonly", pc_mode="twoway"):
        self.tmp = tempfile.mkdtemp(prefix="retrosync-kmirror-")
        self.pc_root = os.path.join(self.tmp, "pc", "photos")
        self.phone_root = os.path.join(self.tmp, "phone", "photos")
        os.makedirs(self.pc_root)
        os.makedirs(self.phone_root)
        state = os.path.join(self.tmp, "pcstate", "folders", "photos")
        conf = os.path.join(self.tmp, "server.conf")
        with open(conf, "w") as f:
            f.write("name\ttest-android\nport\t0\ndiscovery\t-1\n")
            f.write("device\t%s\t%s\n" % (DEVICE, KEY))
            f.write("folder\tphotos\t%s\t%s\t%s\t%s\n" % (DEVICE, pc_mode, self.pc_root, state))
        self.srvlog = open(os.path.join(self.tmp, "server.log"), "w")
        self.proc = subprocess.Popen(["java", "-jar", JAR, conf], stdout=subprocess.PIPE,
                                     stderr=self.srvlog)
        first = self.proc.stdout.readline().decode().strip()
        assert first.startswith("LISTENING "), first
        self.port = int(first.split()[1])
        self.cfg = rssync.Config(os.path.join(self.tmp, "phone", "config.txt"))
        self.cfg.server = "127.0.0.1"
        self.cfg.port = self.port
        self.cfg.key = KEY
        self.cfg.device = DEVICE
        self.cfg.folders = [rssync.Folder("photos", self.phone_root, mode)]

    def close(self):
        self.proc.kill()
        self.proc.wait()
        self.proc.stdout.close()
        self.srvlog.close()
        shutil.rmtree(self.tmp, ignore_errors=True)


T0 = 1700000000


class MirrorCases(object):
    """Run against every server (see the subclasses at the end)."""

    RIG = PyRig

    def setUp(self):
        self.rig = self.RIG(mode="sendonly", pc_mode="twoway")

    def tearDown(self):
        self.rig.close()

    def backup(self, names, mirror=1):
        """Phone files uploaded by a first sync (which also arms the option)."""
        for i, n in enumerate(names):
            self.rig.phone_write(n, ("photo %s" % n).encode() * 20, T0 + i)
        r = self.rig.msync(mirror=mirror)
        self.assertEqual(r.code, 0, r.out + r.log)
        self.assertEqual(r.stats.sent, len(names))
        return r

    # ---- the option off (or not a backup folder) changes nothing

    def test_option_off_is_unchanged(self):
        self.backup(["a.jpg", "b.jpg"], mirror=0)
        self.rig.pc_delete("a.jpg")
        for _ in range(2):
            r = self.rig.msync(mirror=0)
            self.assertEqual(r.code, 0, r.out)
            self.assertEqual((r.stats.sent, r.stats.got, r.stats.deleted_local), (0, 0, 0))
            self.assertEqual((r.deleted, r.pending, r.kept, r.blocked), (0, 0, 0, 0))
        # as before 1.0.5: the phone keeps the file and its record, the
        # computer copy stays deleted, nothing goes to the trash
        self.assertEqual(self.rig.phone_names(), ["a.jpg", "b.jpg"])
        self.assertEqual(self.rig.pc_names(), ["b.jpg"])
        self.assertEqual(self.rig.state_paths(), ["a.jpg", "b.jpg"])
        self.assertEqual(self.rig.trash_files(), {})
        self.assertFalse(os.path.exists(self.rig.marker()))
        self.assertNotIn("removed", r.stats.summary_text)

    def test_ignored_in_two_way_folders(self):
        self.rig.cfg.folders[0].mode = "twoway"
        self.rig.pc_write("from-android.jpg", b"x")
        r = self.rig.msync(mirror=1)
        self.assertEqual(r.stats.got, 1)          # two-way still pulls
        self.assertFalse(os.path.exists(self.rig.marker()))

    # ---- the normal case

    def test_deleted_on_android_goes_to_the_phone_trash(self):
        self.backup(["DCIM/a.jpg", "DCIM/b.jpg", "c.mp4"])
        self.assertTrue(os.path.exists(self.rig.marker()))
        want = self.rig.phone_read("DCIM/a.jpg")
        self.rig.pc_delete("DCIM/a.jpg")
        r = self.rig.msync()
        self.assertEqual(r.code, 0, r.out)
        self.assertEqual((r.deleted, r.pending, r.kept, r.blocked), (1, 0, 0, 0), r.log)
        self.assertEqual(r.stats.sent, 0)          # not uploaded again
        self.assertEqual(r.stats.got, 0)           # and nothing downloaded
        self.assertEqual(self.rig.phone_names(), ["DCIM/b.jpg", "c.mp4"])
        self.assertEqual(self.rig.trash_files(), {"DCIM/a.jpg": want})
        self.assertEqual(self.rig.state_paths(), ["DCIM/b.jpg", "c.mp4"])
        self.assertIn("1 file removed because deleted on Android", r.stats.summary_text)
        self.assertIn("removed here because deleted on Android: DCIM/a.jpg", r.log)
        # quiet afterwards, also while the server still lists the deletion
        r = self.rig.msync()
        self.assertEqual((r.stats.sent, r.stats.got, r.deleted, r.pending), (0, 0, 0, 0))
        self.assertEqual(self.rig.pc_names(), ["DCIM/b.jpg", "c.mp4"])

    def test_new_phone_files_are_still_backed_up_and_nothing_comes_down(self):
        self.backup(["a.jpg", "b.jpg"])
        self.rig.pc_delete("a.jpg")
        self.rig.pc_write("only-on-android.jpg", b"android")
        self.rig.phone_write("new.jpg", b"new photo", T0 + 50)
        r = self.rig.msync()
        self.assertEqual((r.stats.sent, r.stats.got, r.deleted), (1, 0, 1))
        self.assertEqual(self.rig.phone_names(), ["b.jpg", "new.jpg"])

    def test_changed_on_the_phone_since_upload_is_sent_again(self):
        self.backup(["a.jpg", "b.jpg"])
        self.rig.pc_delete("a.jpg")
        self.rig.phone_write("a.jpg", b"edited after the upload", T0 + 500)
        r = self.rig.msync()
        self.assertEqual((r.deleted, r.kept, r.stats.sent), (0, 1, 1), r.log)
        self.assertEqual(self.rig.phone_read("a.jpg"), b"edited after the upload")
        self.assertEqual(self.rig.pc_read("a.jpg"), b"edited after the upload")
        self.assertIn("changed on this phone since it was sent", r.log)
        self.assertEqual(self.rig.trash_files(), {})

    def test_a_file_this_phone_never_uploaded_is_never_deleted(self):
        # the server knows c.jpg (another phone, or this one before its sync
        # history was forgotten) and lists it as deleted; this phone has its
        # own c.jpg that it never synced: it is backed up, not deleted
        self.backup(["a.jpg"])
        other = self.rig.cfg.state_dir() + "-other"
        os.makedirs(os.path.join(self.rig.tmp, "other"))
        with open(os.path.join(self.rig.tmp, "other", "c.jpg"), "wb") as f:
            f.write(b"from another phone")
        code, out = rssync.run_cli(["sync", "--port", str(self.rig.port), "--key", KEY,
                                    "--device", DEVICE, "--folder", "photos", "--local",
                                    os.path.join(self.rig.tmp, "other"), "--mode", "sendonly",
                                    "--state", other])
        self.assertEqual(code, 0, out)
        self.rig.pc_delete("c.jpg")
        self.rig.phone_write("c.jpg", b"this phone's own c", T0 + 9)
        r = self.rig.msync()
        self.assertEqual(r.deleted, 0)
        self.assertIn("c.jpg", self.rig.phone_names())
        self.assertEqual(self.rig.pc_read("c.jpg"), b"this phone's own c")

    # ---- the first sync with the option on

    def test_first_sync_after_turning_it_on_asks(self):
        self.backup(["a.jpg", "b.jpg", "c.jpg"], mirror=0)
        self.rig.pc_delete("a.jpg")
        r = self.rig.msync(mirror=0)                  # off: nothing happens
        self.assertEqual(r.deleted, 0)
        # turned on: even one deletion waits for the user's OK the first time
        for _ in range(2):
            r = self.rig.msync(mirror=1)
            self.assertEqual((r.deleted, r.pending), (0, 1), r.log)
            self.assertIn("first sync with the option on", r.log)
            self.assertIn("1 deleted on Android wait for your OK", r.stats.summary_text)
            self.assertIn("a.jpg", self.rig.phone_names())
            self.assertFalse(os.path.exists(self.rig.marker()))
        r = self.rig.msync(mirror=1, approve=1)       # "Yes"
        self.assertEqual((r.deleted, r.pending), (1, 0))
        self.assertTrue(os.path.exists(self.rig.marker()))
        # after that, small deletions go without asking
        self.rig.pc_delete("b.jpg")
        r = self.rig.msync()
        self.assertEqual((r.deleted, r.pending), (1, 0))
        # turning it off forgets the first sync: on again asks again
        r = self.rig.msync(mirror=0)
        self.assertFalse(os.path.exists(self.rig.marker()))
        self.rig.pc_delete("c.jpg")
        r = self.rig.msync(mirror=1)
        self.assertEqual((r.deleted, r.pending), (0, 1))

    # ---- mass deletions

    def test_mass_delete_asks_and_yes_deletes(self):
        names = ["p%02d.jpg" % i for i in range(20)]
        self.backup(names)
        for n in names[:15]:
            self.rig.pc_delete(n)
        # 15 > max(10, 20/4): waits, whether nobody answers (timer) or "No"
        for _ in range(2):
            r = self.rig.msync()
            self.assertEqual((r.deleted, r.pending, r.blocked), (0, 15, 0), r.log)
            self.assertEqual(len(self.rig.phone_names()), 20)
            self.assertIn("more than 10 at once", r.log)
            self.assertEqual(r.stats.sent, 0)
        # an OK for fewer than are waiting is not an OK
        r = self.rig.msync(approve=14)
        self.assertEqual((r.deleted, r.pending), (0, 15))
        r = self.rig.msync(approve=15)                 # "Yes"
        self.assertEqual((r.deleted, r.pending), (15, 0), r.log)
        self.assertEqual(self.rig.phone_names(), names[15:])
        self.assertEqual(sorted(self.rig.trash_files()), names[:15])
        self.assertEqual(r.log.count("removed here because deleted on Android"), 15)

    def test_up_to_a_quarter_goes_without_asking(self):
        names = ["p%02d.jpg" % i for i in range(60)]
        self.backup(names)
        for n in names[:15]:                           # 15 = 60/4: not more
            self.rig.pc_delete(n)
        r = self.rig.msync()
        self.assertEqual((r.deleted, r.pending), (15, 0), r.log)
        self.assertEqual(len(self.rig.phone_names()), 45)

    # ---- the server's list looks wrong

    def test_android_folder_emptied_deletes_nothing(self):
        names = ["p%02d.jpg" % i for i in range(15)]
        self.backup(names)
        for n in names:
            self.rig.pc_delete(n)
        r = self.rig.msync(approve=15)                 # not even with an OK
        self.assertEqual((r.deleted, r.pending, r.blocked), (0, 0, 1), r.log)
        self.assertIn("Android folder looks empty: nothing deleted here", r.stats.summary_text)
        self.assertEqual(len(self.rig.phone_names()), 15)
        # one new photo later the folder is not empty any more: then it asks
        self.rig.phone_write("new.jpg", b"new", T0 + 99)
        r = self.rig.msync()
        self.assertEqual((r.stats.sent, r.deleted, r.blocked), (1, 0, 1))
        r = self.rig.msync()
        self.assertEqual((r.deleted, r.pending, r.blocked), (0, 15, 0))

    def test_android_folder_missing_deletes_nothing(self):
        names = ["p%02d.jpg" % i for i in range(15)]
        self.backup(names)
        shutil.rmtree(self.rig.pc_root)
        r = self.rig.msync(approve=15)
        # the PC daemon recreates the folder (the phone's guard catches the
        # empty list); the Android server refuses with ERR nofolder (then
        # there are no deletion stats at all). Either way: nothing deleted.
        self.assertFalse(r.deleted)
        self.assertEqual(len(self.rig.phone_names()), 15)
        self.assertEqual(self.rig.trash_files(), {})

    def test_small_folder_emptied_asks(self):
        self.backup(["a.jpg", "b.jpg", "c.jpg"])
        for n in ("a.jpg", "b.jpg", "c.jpg"):
            self.rig.pc_delete(n)
        r = self.rig.msync()
        self.assertEqual((r.deleted, r.pending, r.blocked), (0, 3, 0), r.log)
        self.assertIn("the Android folder has no files", r.log)
        r = self.rig.msync(approve=3)
        self.assertEqual((r.deleted, r.pending), (3, 0))
        self.assertEqual(self.rig.phone_names(), [])


class MirrorRetrosyncd(MirrorCases, unittest.TestCase):
    """Against pc/retrosyncd.py (in process), plus what needs its internals."""

    RIG = PyRig

    def test_no_tombstone_no_delete(self):
        # the server forgot the file (tombstones are kept 30 days): a file
        # that is merely missing on the server is never deleted on the phone
        self.backup(["a.jpg", "b.jpg"])
        self.rig.pc_delete("a.jpg")
        self.rig.folder.files.pop("a.jpg")
        r = self.rig.msync()
        self.assertEqual((r.deleted, r.pending, r.stats.sent), (0, 0, 0), r.log)
        self.assertEqual(self.rig.phone_names(), ["a.jpg", "b.jpg"])
        self.assertEqual(self.rig.state_paths(), ["a.jpg", "b.jpg"])

    def test_trash_on_another_drive_is_a_checked_copy(self):
        self.backup(["a.jpg", "b.jpg"])
        want = self.rig.phone_read("a.jpg")
        self.rig.pc_delete("a.jpg")
        r = self.rig.msync(env={"RS_TRASH_OTHER_DRIVE": "1"})
        self.assertEqual(r.deleted, 1, r.log)
        self.assertEqual(self.rig.phone_names(), ["b.jpg"])
        self.assertEqual(self.rig.trash_files(), {"a.jpg": want})

    def test_trash_folder_unusable_keeps_the_file(self):
        self.backup(["a.jpg", "b.jpg"])
        self.rig.pc_delete("a.jpg")
        # a file where the trash folder should be: no move, no copy, no erase
        os.makedirs(self.rig.cfg.state_dir(), exist_ok=True)
        with open(os.path.join(self.rig.cfg.state_dir(), "trash"), "w") as f:
            f.write("in the way")
        r = self.rig.msync()
        self.assertEqual(r.deleted, 0)
        self.assertEqual(len(r.stats.errors), 1, r.out)
        self.assertEqual(self.rig.phone_names(), ["a.jpg", "b.jpg"])
        self.assertIn("a.jpg", self.rig.state_paths())


@unittest.skipUnless(HAVE_JAVA, "Kotlin server jar not built (android: ./gradlew :engine:fatJar)")
class MirrorKotlin(MirrorCases, unittest.TestCase):
    """The same cases against the Android app's server."""

    RIG = KotlinRig


class FakeServer(object):
    """A server that sends a scripted INDEX, to test a broken file list."""

    def __init__(self, index_lines, end, cut=False):
        self.lsock = socket.socket()
        self.lsock.bind(("127.0.0.1", 0))
        self.lsock.listen(1)
        self.port = self.lsock.getsockname()[1]
        self.index_lines = index_lines
        self.end = end
        self.cut = cut
        self.t = threading.Thread(target=self.serve)
        self.t.daemon = True
        self.t.start()

    def serve(self):
        c, _ = self.lsock.accept()
        f = c.makefile("rwb")
        f.readline()
        f.write(b"OK photos twoway fake\n")
        f.flush()
        while True:
            line = f.readline()
            if not line:
                break
            if line.startswith(b"INDEX"):
                for l in self.index_lines:
                    f.write(l + b"\n")
                if self.cut:
                    f.flush()
                    c.close()
                    return
                f.write(b"END %d\n" % self.end)
            elif line.startswith(b"PUT"):
                f.write(b"ERR denied no\n")
            elif line.startswith(b"COMMIT"):
                f.write(b"OK 0 0 0 0 0\n")
            elif line.startswith(b"BYE"):
                f.write(b"BYE\n")
                f.flush()
                break
            f.flush()
        c.close()

    def close(self):
        self.lsock.close()


class BrokenIndex(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.phone = os.path.join(self.tmp, "phone")
        self.state = os.path.join(self.tmp, "st")
        os.makedirs(self.phone)
        os.makedirs(os.path.join(self.state, "state"))
        with open(os.path.join(self.phone, "a.jpg"), "wb") as f:
            f.write(b"aaaa")
        os.utime(os.path.join(self.phone, "a.jpg"), (T0, T0))
        with open(os.path.join(self.phone, "b.jpg"), "wb") as f:
            f.write(b"bb")
        os.utime(os.path.join(self.phone, "b.jpg"), (T0, T0))
        # this phone synced both, and is past its first mirrored sync
        with open(os.path.join(self.state, "state", "photos.txt"), "w") as f:
            f.write("a.jpg\t4\t%d\nb.jpg\t2\t%d\n" % (T0, T0))
        with open(os.path.join(self.state, "state", "photos.mirror"), "w") as f:
            f.write("x\n")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def run_against(self, srv):
        try:
            p = subprocess.run([test_native.CLI, "sync", "--port", str(srv.port), "--key", KEY,
                                "--device", DEVICE, "--folder", "photos", "--local",
                                self.phone, "--mode", "sendonly", "--state", self.state,
                                "--mirror-delete", "1"], stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, timeout=60)
            return Result(p.returncode, p.stdout.decode(), p.stderr.decode())
        finally:
            srv.close()

    def test_wrong_end_count_deletes_nothing(self):
        r = self.run_against(FakeServer([b"X a.jpg 0 0", b"F b.jpg 2 %d" % T0], 5))
        self.assertEqual(r.code, 0, r.out)
        self.assertEqual((r.deleted, r.blocked), (0, 2))
        self.assertIn("Android file list incomplete", r.stats.summary_text)
        self.assertEqual(sorted(os.listdir(self.phone)), ["a.jpg", "b.jpg"])

    def test_connection_lost_mid_index_deletes_nothing(self):
        r = self.run_against(FakeServer([b"X a.jpg 0 0"], 1, cut=True))
        self.assertEqual(r.code, 2, r.out)
        self.assertEqual(sorted(os.listdir(self.phone)), ["a.jpg", "b.jpg"])

    def test_the_same_list_with_the_right_count_deletes(self):
        # the control case: the fake server is good enough to delete with
        r = self.run_against(FakeServer([b"X a.jpg 0 0", b"F b.jpg 2 %d" % T0], 2))
        self.assertEqual((r.deleted, r.blocked), (1, 0), r.out)
        self.assertEqual(sorted(os.listdir(self.phone)), ["b.jpg"])


class MirrorConfig(unittest.TestCase):
    def test_round_trip_and_python_compatibility(self):
        tmp = tempfile.mkdtemp()
        try:
            a = os.path.join(tmp, "a.txt")
            b = os.path.join(tmp, "b.txt")
            with open(a, "w") as f:
                f.write("server = 192.168.1.23\nport = 8388\ndevice = n82-1\nname = n82\n"
                        "key = %s\n\n[folder:photos]\nlocal = E:\\Images\nmode = sendonly\n"
                        "ignores = \nmirror_delete = 1\n\n[folder:docs]\nlocal = E:\\Docs\n"
                        "mode = sendonly\nignores = *.tmp\n" % KEY)
            code, out = rssync.run_cli(["config", a, b])
            self.assertEqual(code, 0, out)
            self.assertIn("mirror_delete=photos\n", out)
            self.assertNotIn("mirror_delete=docs", out)
            with open(b) as f:
                text = f.read()
            self.assertEqual(text.count("mirror_delete = 1\n"), 1)
            self.assertLess(text.index("[folder:photos]"), text.index("mirror_delete = 1"))
            self.assertLess(text.index("mirror_delete = 1"), text.index("[folder:docs]"))
            # the Python app (pys60/rssync.py Config) reads it: the extra key
            # is skipped, both folders are intact
            d = pyengine.Config(b).load()
            self.assertEqual([(f.name, f.local, f.mode, f.ignores) for f in d.folders],
                             [("photos", "E:\\Images", "sendonly", []),
                              ("docs", "E:\\Docs", "sendonly", ["*.tmp"])])
            # the Python app drops the line when it saves: native reads "off"
            c = os.path.join(tmp, "c.txt")
            d.path = c
            d.save()
            code, out = rssync.run_cli(["config", c, os.path.join(tmp, "d.txt")])
            self.assertEqual(code, 0, out)
            self.assertNotIn("mirror_delete", out)
            # off is not written at all (the file stays as 1.0.4 wrote it)
            with open(os.path.join(tmp, "d.txt")) as f:
                self.assertNotIn("mirror_delete", f.read())
            # spellings
            for v, on in (("yes", 1), ("on", 1), ("true", 1), ("0", 0), ("no", 0), ("", 0)):
                with open(a, "w") as f:
                    f.write("[folder:p]\nlocal = E:\\P\nmode = sendonly\nmirror_delete = %s\n" % v)
                code, out = rssync.run_cli(["config", a, b])
                self.assertEqual("mirror_delete=p" in out, bool(on), v)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
