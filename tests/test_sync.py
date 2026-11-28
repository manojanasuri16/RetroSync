#!/usr/bin/env python3
"""End-to-end tests: the real retrosyncd, the real phone engine, real files.

The phone engine (pys60/rssync.py) is plain Python and does not import
Symbian modules, so it can be driven here exactly as the phone drives it.
Run:  python3 tests/test_sync.py        (or: python3 -m unittest discover tests)
"""

import os
import shutil
import socket
import sys
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "pc"))
sys.path.insert(0, os.path.join(ROOT, "pys60"))

import retrosyncd          # noqa: E402
import rssync              # noqa: E402

KEY = "0123456789abcdef0123456789abcdef"
DEVICE = "test-phone-1"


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

    def sync(self, folder=None, cancel=None):
        s = rssync.Session(self.cfg.server, self.cfg.port, self.cfg.key,
                           self.cfg.device, folder or self.cfg.folders[0],
                           self.cfg.state_dir(), cancelled=cancel)
        return s.run()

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


if __name__ == "__main__":
    unittest.main(verbosity=2)
