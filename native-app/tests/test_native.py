#!/usr/bin/env python3
"""End-to-end tests for the NATIVE engine: the real retrosyncd, the C++
engine (native-app/engine, built for the PC as build/rssync_cli), real files.

This is tests/test_sync.py with the phone side swapped: every sync runs the
C++ engine through rssync_cli instead of pys60/rssync.py. The assertions are
unchanged, plus a few native-only tests at the end (bigger chunks than the
server allows, pipelined downloads, sharing config.txt with the Python app,
Python and native engines agreeing on encoding and ignore rules).
Run:  sh native-app/tests/run.sh
"""

import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVE = os.path.dirname(HERE)
ROOT = os.path.dirname(NATIVE)
sys.path.insert(0, os.path.join(ROOT, "pc"))
sys.path.insert(0, os.path.join(ROOT, "pys60"))

import retrosyncd          # noqa: E402
import rssync as pyengine  # noqa: E402   (only for its Config/enc, to compare)

CLI = os.environ.get("RSSYNC_CLI", os.path.join(NATIVE, "build", "rssync_cli"))
KEY = "0123456789abcdef0123456789abcdef"
DEVICE = "test-phone-1"


class _NativeEngine(object):
    """Stands in for the rssync module: same names the tests use."""

    class SyncError(Exception):
        pass

    class Cancelled(Exception):
        pass

    class Folder(object):
        def __init__(self, name, local, mode="twoway", ignores=None):
            self.name = name
            self.local = local
            self.mode = mode
            self.ignores = ignores or []

    class Config(object):
        def __init__(self, path):
            self.path = path
            self.server = ""
            self.port = 8388
            self.key = ""
            self.device = ""
            self.chunk = 32768
            self.folders = []

        def state_dir(self):
            return os.path.join(os.path.dirname(self.path), "native-data")

    class Stats(object):
        def __init__(self, out):
            self.errors = []
            self.summary_text = ""
            for line in out.splitlines():
                if line.startswith("STATS "):
                    b = [int(x) for x in line.split(" ")[1:]]
                    (self.sent, self.got, self.bytes_sent, self.bytes_got,
                     self.deleted_local, self.deleted_remote, self.conflicts) = b
                elif line.startswith("ERR "):
                    rel, msg = line[4:].split("\t", 1)
                    self.errors.append((rel, msg))
                elif line.startswith("SUMMARY "):
                    self.summary_text = line[8:]

    @staticmethod
    def run_cli(args):
        p = subprocess.run([CLI] + args, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=120)
        return p.returncode, p.stdout.decode("utf-8", "surrogateescape")

    @staticmethod
    def enc(path):
        code, out = _NativeEngine.run_cli(["enc", path])
        return out[:-1]

    @staticmethod
    def dec(text):
        code, out = _NativeEngine.run_cli(["dec", text])
        return out[:-1]

    @staticmethod
    def discover(port=8389, timeout=2.0, extra_hosts=None):
        args = ["discover", "--port", str(port), "--timeout", str(int(timeout * 1000))]
        if extra_hosts:
            args += ["--extra", extra_hosts[0]]
        code, out = _NativeEngine.run_cli(args)
        found = []
        for line in out.splitlines():
            if line.startswith("FOUND "):
                name, host, port = line[6:].split("\t")
                found.append((name, host, int(port)))
        return found


rssync = _NativeEngine


class Rig(object):
    """A computer with one folder, and a phone with one folder."""

    def __init__(self, mode="twoway", pc_mode="twoway"):
        self.tmp = tempfile.mkdtemp(prefix="retrosync-test-")
        self.pc_root = os.path.join(self.tmp, "pc", "photos")
        self.phone_root = os.path.join(self.tmp, "phone", "photos")
        os.makedirs(self.pc_root)
        os.makedirs(self.phone_root)
        cfg = retrosyncd.Config(None)
        cfg.name = "test-pc"
        cfg.state_dir = os.path.join(self.tmp, "pcstate")
        cfg.devices = {DEVICE: KEY}
        self.folder = retrosyncd.Folder(
            "photos", self.pc_root, DEVICE, pc_mode, [],
            os.path.join(cfg.state_dir, "folders", "photos"))
        cfg.folders = [self.folder]
        self.log = retrosyncd.Log("", echo=False)
        self.srv = retrosyncd.Server(("127.0.0.1", 0), cfg, self.log)
        self.port = self.srv.server_address[1]
        self.thread = threading.Thread(target=self.srv.serve_forever)
        self.thread.daemon = True
        self.thread.start()

        self.cfg = rssync.Config(os.path.join(self.tmp, "phone", "config.txt"))
        self.cfg.server = "127.0.0.1"
        self.cfg.port = self.port
        self.cfg.key = KEY
        self.cfg.device = DEVICE
        self.cfg.folders = [rssync.Folder("photos", self.phone_root, mode)]

    def close(self):
        self.srv.shutdown()
        self.srv.server_close()
        shutil.rmtree(self.tmp, ignore_errors=True)

    # ---- running a sync

    def sync(self, folder=None, cancel=None, chunk=None, pipeline=None):
        # cancel: the tests pass a callable that returns True from its N-th
        # call on; the native CLI takes that N as --cancel-after
        fol = folder or self.cfg.folders[0]
        args = ["sync", "--host", self.cfg.server, "--port", str(self.cfg.port),
                "--key", self.cfg.key, "--device", self.cfg.device,
                "--folder", fol.name, "--local", fol.local, "--mode", fol.mode,
                "--state", self.cfg.state_dir(), "--ignores", ",".join(fol.ignores),
                "--chunk", str(chunk or self.cfg.chunk)]
        if pipeline:
            args += ["--pipeline", str(pipeline)]
        if cancel is not None:
            n = 0
            while not cancel():
                n += 1
                if n > 100000:
                    break
            args += ["--cancel-after", str(n)]
        code, out = rssync.run_cli(args)
        if code == 2:
            raise rssync.SyncError(out.strip())
        if code == 3:
            raise rssync.Cancelled("cancelled")
        if code != 0:
            raise RuntimeError("rssync_cli failed (%d): %s" % (code, out))
        return rssync.Stats(out)

    # ---- files

    def pc_write(self, rel, data, mtime=None):
        path = os.path.join(self.pc_root, rel.replace("/", os.sep))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)
        if mtime is not None:
            os.utime(path, (mtime, mtime))
        return path

    def phone_write(self, rel, data, mtime=None):
        path = os.path.join(self.phone_root, rel.replace("/", os.sep))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)
        if mtime is not None:
            os.utime(path, (mtime, mtime))
        return path

    def pc_read(self, rel):
        path = os.path.join(self.pc_root, rel.replace("/", os.sep))
        with open(path, "rb") as f:
            return f.read()

    def phone_read(self, rel):
        path = os.path.join(self.phone_root, rel.replace("/", os.sep))
        with open(path, "rb") as f:
            return f.read()

    def phone_names(self):
        out = []
        for dp, dn, fn in os.walk(self.phone_root):
            for n in fn:
                out.append(os.path.relpath(os.path.join(dp, n),
                                           self.phone_root).replace(os.sep, "/"))
        out.sort()
        return out

    def pc_names(self):
        out = []
        for dp, dn, fn in os.walk(self.pc_root):
            for n in fn:
                out.append(os.path.relpath(os.path.join(dp, n),
                                           self.pc_root).replace(os.sep, "/"))
        out.sort()
        return out


class Base(unittest.TestCase):
    def setUp(self):
        self.rig = Rig()

    def tearDown(self):
        self.rig.close()


class FirstSync(Base):
    def test_pulls_everything_from_the_computer(self):
        self.rig.pc_write("a.txt", b"hello")
        self.rig.pc_write("sub/dir/b.bin", b"\x00\x01\x02" * 50000)
        st = self.rig.sync()
        self.assertEqual(st.got, 2)
        self.assertEqual(st.errors, [])
        self.assertEqual(self.rig.phone_read("a.txt"), b"hello")
        self.assertEqual(self.rig.phone_read("sub/dir/b.bin"), b"\x00\x01\x02" * 50000)

    def test_pushes_everything_from_the_phone(self):
        self.rig.phone_write("note.txt", b"from the n79")
        self.rig.phone_write("Photos/img.jpg", b"jpegdata")
        st = self.rig.sync()
        self.assertEqual(st.sent, 2, st.errors)
        self.assertEqual(self.rig.pc_read("note.txt"), b"from the n79")
        self.assertEqual(self.rig.pc_read("Photos/img.jpg"), b"jpegdata")

    def test_identical_files_are_not_transferred(self):
        self.rig.pc_write("same.txt", b"identical", 1700000000)
        self.rig.phone_write("same.txt", b"identical", 1700000000)
        st = self.rig.sync()
        self.assertEqual(st.sent + st.got, 0)

    def test_mtime_slack_is_not_a_change(self):
        # FAT rounds timestamps to two seconds: that is not a modification
        self.rig.pc_write("f.txt", b"data", 1700000000)
        self.rig.sync()
        os.utime(os.path.join(self.rig.phone_root, "f.txt"), (1700000001, 1700000001))
        st = self.rig.sync()
        self.assertEqual(st.sent + st.got, 0)

    def test_nothing_to_do_second_time(self):
        self.rig.pc_write("a.txt", b"one")
        self.rig.sync()
        st = self.rig.sync()
        self.assertEqual((st.sent, st.got, st.deleted_local, st.deleted_remote),
                         (0, 0, 0, 0))


class Changes(Base):
    def test_pc_change_goes_to_phone(self):
        self.rig.pc_write("a.txt", b"one", 1700000000)
        self.rig.sync()
        self.rig.pc_write("a.txt", b"second version", 1700000100)
        st = self.rig.sync()
        self.assertEqual(st.got, 1)
        self.assertEqual(self.rig.phone_read("a.txt"), b"second version")

    def test_phone_change_goes_to_pc(self):
        self.rig.phone_write("a.txt", b"one", 1700000000)
        self.rig.sync()
        self.rig.phone_write("a.txt", b"edited on the phone", 1700000100)
        st = self.rig.sync()
        self.assertEqual(st.sent, 1)
        self.assertEqual(self.rig.pc_read("a.txt"), b"edited on the phone")

    def test_phone_change_keeps_folder_nesting(self):
        self.rig.phone_write("Images/Camera/2009/0701/photo.jpg", b"x" * 4000)
        self.rig.sync()
        self.assertTrue(os.path.isfile(os.path.join(
            self.rig.pc_root, "Images", "Camera", "2009", "0701", "photo.jpg")))


class Deletions(Base):
    def test_pc_delete_reaches_phone(self):
        self.rig.pc_write("gone.txt", b"bye")
        self.rig.pc_write("stay.txt", b"hi")
        self.rig.sync()
        os.remove(os.path.join(self.rig.pc_root, "gone.txt"))
        st = self.rig.sync()
        self.assertEqual(st.deleted_local, 1)
        self.assertEqual(self.rig.phone_names(), ["stay.txt"])

    def test_phone_delete_reaches_pc_and_keeps_a_copy(self):
        self.rig.phone_write("gone.txt", b"bye")
        self.rig.sync()
        os.remove(os.path.join(self.rig.phone_root, "gone.txt"))
        st = self.rig.sync()
        self.assertEqual(st.deleted_remote, 1)
        self.assertEqual(self.rig.pc_names(), [])
        # nothing is thrown away on the computer
        found = []
        for dp, dn, fn in os.walk(self.rig.folder.state_dir):
            for n in fn:
                if n == "gone.txt":
                    found.append(os.path.join(dp, n))
        self.assertEqual(len(found), 1)
        self.assertIn(os.sep + "trash" + os.sep, found[0])

    def test_delete_on_both_sides_is_quiet(self):
        self.rig.pc_write("x.txt", b"1")
        self.rig.sync()
        os.remove(os.path.join(self.rig.pc_root, "x.txt"))
        os.remove(os.path.join(self.rig.phone_root, "x.txt"))
        st = self.rig.sync()
        self.assertEqual((st.deleted_local, st.deleted_remote), (0, 0))

    def test_a_deleted_file_that_changed_on_the_phone_comes_back(self):
        self.rig.pc_write("keep.txt", b"old", 1700000000)
        self.rig.sync()
        os.remove(os.path.join(self.rig.pc_root, "keep.txt"))
        self.rig.phone_write("keep.txt", b"newer on the phone", 1700000200)
        st = self.rig.sync()
        self.assertEqual(st.sent, 1)
        self.assertEqual(self.rig.pc_read("keep.txt"), b"newer on the phone")

    def test_a_file_changed_on_the_pc_comes_back_to_the_phone(self):
        self.rig.phone_write("keep.txt", b"old", 1700000000)
        self.rig.sync()
        os.remove(os.path.join(self.rig.phone_root, "keep.txt"))
        self.rig.pc_write("keep.txt", b"newer on the computer", 1700000200)
        st = self.rig.sync()
        self.assertEqual(st.got, 1)
        self.assertEqual(self.rig.phone_read("keep.txt"), b"newer on the computer")


class Conflicts(Base):
    def test_both_changed_keeps_both(self):
        self.rig.pc_write("notes.txt", b"base", 1700000000)
        self.rig.sync()
        self.rig.pc_write("notes.txt", b"computer edit", 1700000300)
        self.rig.phone_write("notes.txt", b"phone edit", 1700000400)
        st = self.rig.sync()
        self.assertEqual(st.conflicts, 1)
        names = self.rig.phone_names()
        conflict = [n for n in names if ".sync-conflict-" in n]
        self.assertEqual(len(conflict), 1, names)
        self.assertEqual(self.rig.phone_read("notes.txt"), b"computer edit")
        self.assertEqual(self.rig.phone_read(conflict[0]), b"phone edit")
        # a second sync brings the conflict copy over, and then it is quiet
        st = self.rig.sync()
        self.assertIn(conflict[0], self.rig.pc_names())
        st = self.rig.sync()
        self.assertEqual((st.sent, st.got), (0, 0))

    def test_both_created_the_same_name_differently(self):
        self.rig.pc_write("new.txt", b"from pc", 1700000000)
        self.rig.phone_write("new.txt", b"from phone", 1700000000)
        st = self.rig.sync()
        self.assertEqual(st.conflicts, 1)
        self.assertEqual(self.rig.phone_read("new.txt"), b"from pc")
        names = self.rig.phone_names()
        self.assertEqual(len([n for n in names if ".sync-conflict-" in n]), 1)


class Robustness(Base):
    def test_wrong_key_is_refused(self):
        self.rig.cfg.key = "ffffffffffffffffffffffffffffffff"
        self.assertRaises(rssync.SyncError, self.rig.sync)

    def test_wrong_device_is_refused(self):
        self.rig.cfg.device = "another-phone"
        self.assertRaises(rssync.SyncError, self.rig.sync)

    def test_unknown_folder_is_refused(self):
        fol = rssync.Folder("nope", self.rig.phone_root, "twoway")
        self.assertRaises(rssync.SyncError, self.rig.sync, fol)

    def test_server_down_is_reported(self):
        s = socket.socket()
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
        s.close()
        self.rig.cfg.port = port
        self.assertRaises(rssync.SyncError, self.rig.sync)

    def test_cancel_then_resume(self):
        blob = os.urandom(300 * 1024)
        self.rig.pc_write("big.bin", blob)
        seen = [0]

        def cancel():
            seen[0] += 1
            return seen[0] > 3

        self.assertRaises(rssync.Cancelled, self.rig.sync, None, cancel)
        part = os.path.join(self.rig.phone_root, "big.bin.rssync-part")
        self.assertTrue(os.path.exists(part), "partial download should be kept")
        got_part = os.path.getsize(part)
        self.assertGreater(got_part, 0)
        st = self.rig.sync()
        self.assertEqual(st.errors, [])
        with open(os.path.join(self.rig.phone_root, "big.bin"), "rb") as f:
            self.assertEqual(f.read(), blob)
        self.assertFalse(os.path.exists(part))

    def test_interrupted_upload_resumes_on_the_computer(self):
        blob = os.urandom(200 * 1024)
        self.rig.phone_write("up.bin", blob)
        seen = [0]

        def cancel():
            seen[0] += 1
            return seen[0] > 2

        self.assertRaises(rssync.Cancelled, self.rig.sync, None, cancel)
        self.rig.cfg.folders[0].ignores = []
        st = self.rig.sync()
        self.assertEqual(st.errors, [])
        self.assertEqual(self.rig.pc_read("up.bin"), blob)

    def test_ignored_files_stay_home(self):
        fol = self.rig.cfg.folders[0]
        fol.ignores = ["*.tmp", "secret"]
        self.rig.pc_write("keep.txt", b"k")
        self.rig.pc_write("drop.tmp", b"t")
        self.rig.pc_write("secret/hidden.txt", b"h")
        self.rig.sync()
        self.assertEqual(self.rig.phone_names(), ["keep.txt"])

    def test_path_traversal_is_refused(self):
        s = socket.create_connection(("127.0.0.1", self.rig.port))
        f = s.makefile("rwb")
        f.write(("RETROSYNC/1 %s %s %s\n" % (rssync.enc("photos"), DEVICE, KEY)).encode())
        f.flush()
        self.assertTrue(f.readline().startswith(b"OK"))
        f.write(b"DEL ..%2Fetc%2Fpasswd\n")
        f.flush()
        line = f.readline()
        self.assertTrue(line.startswith(b"ERR"), line)
        s.close()


class Modes(Base):
    def test_send_only_never_pulls(self):
        self.rig.close()
        self.rig = Rig(mode="sendonly", pc_mode="twoway")
        self.rig.pc_write("theirs.txt", b"pc only")
        self.rig.phone_write("mine.txt", b"phone only")
        st = self.rig.sync()
        self.assertEqual(st.sent, 1)
        self.assertEqual(st.got, 0)
        self.assertEqual(self.rig.phone_names(), ["mine.txt"])

    def test_receive_only_never_pushes(self):
        self.rig.close()
        self.rig = Rig(mode="receiveonly", pc_mode="twoway")
        self.rig.pc_write("theirs.txt", b"pc")
        self.rig.phone_write("mine.txt", b"phone")
        st = self.rig.sync()
        self.assertEqual(st.got, 1)
        self.assertEqual(st.sent, 0)
        self.assertEqual(self.rig.pc_names(), ["theirs.txt"])

    def test_computer_folder_receive_only_refuses_uploads(self):
        self.rig.close()
        self.rig = Rig(mode="twoway", pc_mode="receiveonly")
        self.rig.phone_write("mine.txt", b"phone")
        st = self.rig.sync()
        self.assertEqual(st.sent, 0)
        self.assertEqual(len(st.errors), 1)
        self.assertEqual(self.rig.pc_names(), [])


class Encoding(unittest.TestCase):
    def test_paths_round_trip(self):
        for path in ["a.txt", "Photos/Nokia N79/01.jpg", "ünïcode/ñame.txt",
                     "with space/and+plus.txt", "tab\there.txt", "100%.txt"]:
            self.assertEqual(rssync.dec(rssync.enc(path)), path)
            self.assertEqual(retrosyncd.dec(retrosyncd.enc(path)), path)

    def test_engine_and_daemon_agree(self):
        for path in ["a.txt", "Photos/Nokia N79/01.jpg", "ünïcode/ñame.txt"]:
            self.assertEqual(rssync.enc(path), retrosyncd.enc(path))


class Discovery(unittest.TestCase):
    def test_a_phone_finds_the_computer(self):
        rig = Rig()
        try:
            cfg = rig.srv.cfg
            cfg.bind = "127.0.0.1"
            cfg.discovery_port = 0
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
            sock.close()
            cfg.discovery_port = port
            d = retrosyncd.Discovery(cfg, rig.log)
            d.start()
            time.sleep(0.3)
            found = rssync.discover(port=port, timeout=2.0, extra_hosts=["127.0.0.1"])
            # the broadcast usually does not arrive on loopback, the direct one does
            self.assertTrue(found, "no answer to the discovery request")
            names = [f[0] for f in found]
            self.assertIn("test-pc", names)
            d.stop = True
        finally:
            rig.close()


class NativeOnly(Base):
    """What the C++ engine does on top of the Python one."""

    def test_chunk_bigger_than_the_server_allows(self):
        # GO <maxchunk> is honoured: a 64 KB setting still uploads to a
        # 32 KB server, and GETs of 64 KB come back whole
        up = os.urandom(300 * 1024 + 7)
        down = os.urandom(260 * 1024 + 3)
        self.rig.phone_write("up.bin", up)
        self.rig.pc_write("down.bin", down)
        st = self.rig.sync(chunk=65536)
        self.assertEqual(st.errors, [])
        self.assertEqual((st.sent, st.got), (1, 1))
        self.assertEqual(self.rig.pc_read("up.bin"), up)
        self.assertEqual(self.rig.phone_read("down.bin"), down)

    def test_pipelined_download_is_exact(self):
        blobs = {}
        for i, size in enumerate([0, 1, 32767, 32768, 32769, 1024 * 1024 + 5]):
            blobs["f%d.bin" % i] = os.urandom(size)
            self.rig.pc_write("f%d.bin" % i, blobs["f%d.bin" % i])
        st = self.rig.sync(pipeline=4)
        self.assertEqual(st.errors, [])
        self.assertEqual(st.got, len(blobs))
        for rel, data in blobs.items():
            self.assertEqual(self.rig.phone_read(rel), data)
        # no leftovers
        self.assertEqual(sorted(blobs), self.rig.phone_names())

    def test_cancel_mid_pipeline_then_resume(self):
        blob = os.urandom(900 * 1024)
        self.rig.pc_write("big.bin", blob)
        seen = [0]

        def cancel():
            seen[0] += 1
            return seen[0] > 6

        self.assertRaises(rssync.Cancelled, self.rig.sync, None, cancel, None, 4)
        # the server has let go of the folder: an immediate sync works
        st = self.rig.sync(pipeline=4)
        self.assertEqual(st.errors, [])
        self.assertEqual(self.rig.phone_read("big.bin"), blob)

    def test_missing_phone_folder_deletes_nothing(self):
        self.rig.phone_write("a.txt", b"1")
        self.rig.sync()
        shutil.rmtree(self.rig.phone_root)        # memory card taken out
        self.assertRaises(rssync.SyncError, self.rig.sync)
        self.assertEqual(self.rig.pc_names(), ["a.txt"])

    def test_new_phone_folder_is_created(self):
        # a folder that never synced is created on first use
        shutil.rmtree(self.rig.phone_root)
        self.rig.pc_write("x.txt", b"x")
        st = self.rig.sync()
        self.assertEqual(st.got, 1)

    def test_unicode_names_both_ways(self):
        self.rig.pc_write("Fotos/Grüße ñ.txt", b"pc")
        self.rig.phone_write("Musik/Ölmühle €.mp3", b"phone")
        st = self.rig.sync()
        self.assertEqual(st.errors, [])
        self.assertEqual(self.rig.phone_read("Fotos/Grüße ñ.txt"), b"pc")
        self.assertEqual(self.rig.pc_read("Musik/Ölmühle €.mp3"), b"phone")
        st = self.rig.sync()
        self.assertEqual((st.sent, st.got), (0, 0))

    def test_same_counts_as_the_python_engine(self):
        # the same scenario run by the Python engine and the native engine
        # gives the same counts
        def scenario(sync):
            r = Rig()
            try:
                r.pc_write("a.txt", b"a", 1700000000)
                r.phone_write("b.txt", b"b", 1700000000)
                r.pc_write("c.txt", b"c1", 1700000000)
                r.phone_write("c.txt", b"c2", 1700000050)
                s1 = sync(r)
                os.remove(os.path.join(r.pc_root, "a.txt"))
                r.phone_write("b.txt", b"bb", 1700000100)
                s2 = sync(r)
                return [(s.sent, s.got, s.deleted_local, s.deleted_remote, s.conflicts,
                         len(s.errors)) for s in (s1, s2)], r.phone_names(), r.pc_names()
            finally:
                r.close()

        def py_sync(r):
            fol = pyengine.Folder("photos", r.phone_root, "twoway")
            return pyengine.Session("127.0.0.1", r.port, KEY, DEVICE, fol,
                                    os.path.join(r.tmp, "pystate")).run()

        def native_sync(r):
            return r.sync()

        py = scenario(py_sync)
        nat = scenario(native_sync)
        self.assertEqual(py[0], nat[0])
        strip = lambda names: [n.split(".sync-conflict-")[0] for n in names]
        self.assertEqual(strip(py[1]), strip(nat[1]))
        self.assertEqual(strip(py[2]), strip(nat[2]))


class Interop(unittest.TestCase):
    def test_server_name_from_qr_pairing_is_kept_and_harmless(self):
        # "Scan QR to pair" stores the server's name as server_name = ...;
        # native keeps it, the Python app ignores the line
        tmp = tempfile.mkdtemp()
        try:
            a = os.path.join(tmp, "a.txt")
            b = os.path.join(tmp, "b.txt")
            with open(a, "w") as f:
                f.write("server = 192.168.1.23\nport = 8388\ndevice = n82-1\nname = n82\n"
                        "key = %s\nserver_name = Pixel 7\n\n[folder:photos]\n"
                        "local = E:\\Images\nmode = twoway\nignores = \n" % KEY)
            code, out = rssync.run_cli(["config", a, b])
            self.assertEqual(code, 0, out)
            self.assertIn("server_name=Pixel 7", out)
            with open(b) as f:
                self.assertIn("server_name = Pixel 7\n", f.read())
            d = pyengine.Config(b).load()
            self.assertEqual((d.server, d.port, d.device, d.name, d.key),
                             ("192.168.1.23", 8388, "n82-1", "n82", KEY))
            self.assertEqual([f.name for f in d.folders], ["photos"])
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_config_file_is_shared_with_the_python_app(self):
        tmp = tempfile.mkdtemp()
        try:
            a = os.path.join(tmp, "a.txt")
            b = os.path.join(tmp, "b.txt")
            c = pyengine.Config(a)
            c.server = "192.168.1.20"
            c.port = 9000
            c.device = "n79-12345678"
            c.name = "my n79"
            c.key = KEY
            c.auto_sync = 0
            c.interval = 15
            c.chunk = 65536
            c.folders = [pyengine.Folder("photos", "E:\\Images", "sendonly", ["*.tmp", "x?"]),
                         pyengine.Folder("Grüße", "E:\\Docs", "receiveonly")]
            c.save()
            code, out = rssync.run_cli(["config", a, b])
            self.assertEqual(code, 0, out)
            self.assertIn("folder=photos|E:\\Images|sendonly|*.tmp, x?", out)
            d = pyengine.Config(b).load()
            for k in ("server", "port", "device", "name", "key", "auto_sync", "interval",
                      "chunk"):
                self.assertEqual(getattr(d, k), getattr(c, k), k)
            self.assertEqual([(f.name, f.local, f.mode, f.ignores) for f in d.folders],
                             [(f.name, f.local, f.mode, f.ignores) for f in c.folders])
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_ignore_rules_match_the_python_engine(self):
        pats = ["*.tmp", "secret", "a?c", "*~x*", "Fo*/b*", "ü?"]
        paths = ["x.tmp", "dir/x.tmp", "secret/h.txt", "abc", "a/abc", "aXXc", "ü1",
                 "üü", "Fo/bar", "Foo/bar", "q~x", "ok.txt", "Thumbs.db", "a/.stfolder/x",
                 "f.rssync-part", "backup~", "ñ/ok"]
        code, out = rssync.run_cli(["ignores", ",".join(pats)] + paths)
        got = [x == "1" for x in out.split()]
        fol = pyengine.Folder("x", "/", "twoway", pats)
        want = [bool(fol.ignores_name(p)) for p in paths]
        self.assertEqual(got, want)


class Hostile(unittest.TestCase):
    """A server that tries to make the phone write outside its folder."""

    def test_traversal_from_the_server_is_refused(self):
        tmp = tempfile.mkdtemp()
        lsock = socket.socket()
        lsock.bind(("127.0.0.1", 0))
        lsock.listen(1)
        port = lsock.getsockname()[1]

        def serve():
            c, _ = lsock.accept()
            f = c.makefile("rwb")
            f.readline()
            f.write(b"OK photos twoway evil\n")
            f.flush()
            while True:
                line = f.readline()
                if not line:
                    break
                if line.startswith(b"INDEX"):
                    for p in (b"..%2Fevil.txt", b"a%2F..%2F..%2Fevil2.txt", b"C%3A%2Fx.txt",
                              b"%2Fabs.txt", b"good.txt"):
                        f.write(b"F " + p + b" 4 1700000000\n")
                    f.write(b"END 5\n")
                elif line.startswith(b"GET"):
                    f.write(b"DATA 4\ngood")
                elif line.startswith(b"COMMIT"):
                    f.write(b"OK 0 0 0 0 0\n")
                elif line.startswith(b"BYE"):
                    f.write(b"BYE\n")
                    f.flush()
                    break
                f.flush()
            c.close()

        t = threading.Thread(target=serve)
        t.daemon = True
        t.start()
        try:
            phone = os.path.join(tmp, "phone", "photos")
            os.makedirs(phone)
            code, out = rssync.run_cli(["sync", "--port", str(port), "--key", KEY,
                                        "--device", DEVICE, "--folder", "photos",
                                        "--local", phone, "--state",
                                        os.path.join(tmp, "st")])
            self.assertEqual(code, 0, out)
            self.assertIn("STATS 0 1 ", out)
            found = []
            for dp, dn, fn in os.walk(tmp):
                for n in fn:
                    found.append(n)
            self.assertNotIn("evil.txt", found)
            self.assertNotIn("evil2.txt", found)
            self.assertNotIn("abs.txt", found)
            self.assertEqual(sorted(os.listdir(phone)), ["good.txt"])
        finally:
            lsock.close()
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
