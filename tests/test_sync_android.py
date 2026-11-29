#!/usr/bin/env python3
"""The same end-to-end tests as test_sync.py, but the server is the Kotlin engine
of the Android app (android/engine, run headless from its fat jar) instead of
pc/retrosyncd.py. The client is the real phone engine pys60/rssync.py.

Build the jar first:   (cd android && ./gradlew :engine:fatJar)
Run:                   python3 tests/test_sync_android.py
"""

import os
import shutil
import socket
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "pys60"))

import rssync                      # noqa: E402
import test_sync                   # noqa: E402
from test_sync import KEY, DEVICE  # noqa: E402

JAR = os.path.join(ROOT, "android", "engine", "build", "libs", "engine-all.jar")


class _Folder(object):
    def __init__(self, state_dir):
        self.state_dir = state_dir


class KotlinRig(test_sync.Rig):
    """test_sync.Rig with the Kotlin server in place of retrosyncd."""

    def __init__(self, mode="twoway", pc_mode="twoway", discovery=-1, pairing="",
                 devices=None, folder_device=DEVICE):
        self.tmp = tempfile.mkdtemp(prefix="retrosync-ktest-")
        self.pc_root = os.path.join(self.tmp, "pc", "photos")
        self.phone_root = os.path.join(self.tmp, "phone", "photos")
        os.makedirs(self.pc_root)
        os.makedirs(self.phone_root)
        state = os.path.join(self.tmp, "pcstate", "folders", "photos")
        self.folder = _Folder(state)
        conf = os.path.join(self.tmp, "server.conf")
        lines = ["name\ttest-pc", "port\t0", "discovery\t%d" % discovery]
        if pairing:
            lines.append("pairing\t" + pairing)
        for d, k in (devices if devices is not None else {DEVICE: KEY}).items():
            lines.append("device\t%s\t%s" % (d, k))
        lines.append("folder\tphotos\t%s\t%s\t%s\t%s" % (folder_device, pc_mode, self.pc_root, state))
        with open(conf, "w") as f:
            f.write("\n".join(lines) + "\n")
        self.proc = subprocess.Popen(["java", "-jar", JAR, conf], stdout=subprocess.PIPE,
                                     stderr=open(os.path.join(self.tmp, "server.log"), "w"))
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
        shutil.rmtree(self.tmp, ignore_errors=True)


test_sync.Rig = KotlinRig
from test_sync import (FirstSync, Changes, Deletions, Conflicts, Robustness,  # noqa: E402,F401
                       Modes, Encoding)


class Discovery(unittest.TestCase):
    def test_a_phone_finds_the_app(self):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
        s.close()
        rig = KotlinRig(discovery=port)
        try:
            found = rssync.discover(port=port, timeout=2.0, extra_hosts=["127.0.0.1"])
            self.assertIn(("test-pc", "127.0.0.1", rig.port), [tuple(f) for f in found])
        finally:
            rig.close()


class MultiDevice(unittest.TestCase):
    def test_two_phones_pair_with_the_pairing_key(self):
        rig = KotlinRig(pairing="aaaabbbbccccddddaaaabbbbccccdddd", devices={}, folder_device="")
        try:
            for dev in ("n82-0001", "n79-0002"):
                rig.cfg.device = dev
                rig.cfg.key = "aaaabbbbccccddddaaaabbbbccccdddd"
                rig.phone_write(dev + ".txt", dev.encode())
                st = rig.sync()
                self.assertEqual(st.errors, [])
            self.assertEqual(sorted(rig.pc_names()), ["n79-0002.txt", "n82-0001.txt"])
            rig.cfg.key = KEY
            self.assertRaises(rssync.SyncError, rig.sync)
        finally:
            rig.close()

    def test_wrong_device_with_per_device_key(self):
        rig = KotlinRig(devices={DEVICE: KEY, "other": "f" * 32})
        try:
            rig.cfg.device = "other"
            rig.cfg.key = "f" * 32
            self.assertRaises(rssync.SyncError, rig.sync)
        finally:
            rig.close()


class AndroidExtras(test_sync.Base):
    def test_large_upload_interrupted_then_resumed(self):
        blob = os.urandom(3 * 1024 * 1024)
        self.rig.phone_write("video.bin", blob, 1700000000)
        seen = [0]

        def cancel():
            seen[0] += 1
            return seen[0] > 20

        self.assertRaises(rssync.Cancelled, self.rig.sync, None, cancel)
        parts = []
        for dp, dn, fn in os.walk(os.path.join(self.rig.folder.state_dir, "parts")):
            parts += [n for n in fn if n.endswith(".part")]
        self.assertEqual(len(parts), 1)
        self.assertFalse(os.path.exists(os.path.join(self.rig.pc_root, "video.bin")))
        st = self.rig.sync()
        self.assertEqual(st.errors, [])
        self.assertEqual(self.rig.pc_read("video.bin"), blob)

    def test_traversal_variants_refused(self):
        for cmd in (b"PUT ..%2F..%2Fx 1 1", b"PUT %2Fetc%2Fx 1 1", b"DEL a%2F..%2F..%2Fb", b"GET ..%2Fx 0 10"):
            s = socket.create_connection(("127.0.0.1", self.rig.port))
            f = s.makefile("rwb")
            f.write(("RETROSYNC/1 %s %s %s\n" % (rssync.enc("photos"), DEVICE, KEY)).encode())
            f.flush()
            self.assertTrue(f.readline().startswith(b"OK"))
            f.write(cmd + b"\n")
            f.flush()
            self.assertTrue(f.readline().startswith(b"ERR"), cmd)
            f.close()
            s.close()
        self.assertEqual(self.rig.pc_names(), [])


class ServerSafety(test_sync.Base):
    """The server must never turn an unreadable or vanished folder into deletions."""

    def _raw_index(self):
        s = socket.create_connection(("127.0.0.1", self.rig.port))
        f = s.makefile("rwb")
        f.write(("RETROSYNC/1 %s %s %s\n" % (rssync.enc("photos"), DEVICE, KEY)).encode())
        f.flush()
        first = f.readline().decode().strip()
        if not first.startswith("OK"):
            s.close()
            return first, []
        f.write(b"INDEX\n")
        f.flush()
        lines = []
        while True:
            l = f.readline().decode().strip()
            lines.append(l)
            if l.startswith("END") or l.startswith("ERR"):
                break
        s.close()
        return first, lines

    def test_unreadable_directory_is_an_io_error_not_deletions(self):
        if os.geteuid() == 0:
            self.skipTest("root ignores directory permissions")
        self.rig.phone_write("d/a.txt", b"a")
        self.rig.phone_write("b.txt", b"b")
        self.rig.sync()
        d = os.path.join(self.rig.pc_root, "d")
        os.chmod(d, 0)
        try:
            first, lines = self._raw_index()
            self.assertTrue(lines[-1].startswith("ERR io"), lines)
            self.assertFalse([l for l in lines if l.startswith("X ")])
        finally:
            os.chmod(d, 0o755)

    def test_missing_folder_with_history_is_nofolder(self):
        self.rig.phone_write("a.txt", b"a")
        self.rig.sync()
        shutil.rmtree(self.rig.pc_root)
        first, lines = self._raw_index()
        self.assertEqual(first, "ERR nofolder folder missing on Android")
        self.assertFalse(os.path.exists(self.rig.pc_root))
        self.assertRaises(rssync.SyncError, self.rig.sync)
        self.assertTrue(os.path.exists(os.path.join(self.rig.phone_root, "a.txt")))

    def test_trashed_file_is_a_deletion_not_a_live_file(self):
        self.rig.phone_write("p.jpg", b"jpeg")
        self.rig.sync()
        os.rename(os.path.join(self.rig.pc_root, "p.jpg"), os.path.join(self.rig.pc_root, ".trashed-1799999999-p.jpg"))
        first, lines = self._raw_index()
        self.assertTrue(first.startswith("OK"))
        self.assertIn("X p.jpg 0 0", lines)
        self.assertFalse([l for l in lines if ".trashed" in l])
        self.assertEqual(lines[-1], "END 1")

    def test_state_saved_after_upload_without_commit(self):
        self.rig.phone_write("u.txt", b"u")
        self.rig.sync()
        os.remove(os.path.join(self.rig.folder.state_dir, "state.json"))
        # a fresh upload writes state.json again right away (no COMMIT sent here)
        s = socket.create_connection(("127.0.0.1", self.rig.port))
        f = s.makefile("rwb")
        f.write(("RETROSYNC/1 %s %s %s\n" % (rssync.enc("photos"), DEVICE, KEY)).encode())
        f.flush()
        self.assertTrue(f.readline().startswith(b"OK"))
        f.write(b"PUT n.txt 3 1700000000\n")
        f.flush()
        self.assertTrue(f.readline().startswith(b"GO"))
        f.write(b"CHUNK 3\nabcCHUNK 0\n")
        f.flush()
        self.assertTrue(f.readline().startswith(b"STORED"))
        with open(os.path.join(self.rig.folder.state_dir, "state.json")) as fh:
            self.assertIn("n.txt", fh.read())
        s.close()


if __name__ == "__main__":
    unittest.main(verbosity=1)
