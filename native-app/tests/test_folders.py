#!/usr/bin/env python3
"""Tests for choosing phone folders (engine/rs_folders.cpp through
build/rssync_cli folders ...): phone path normalising, the safety checks
(drive roots, system folders, RetroSync's own data, duplicates, nesting),
server folder names made from a phone path, and "Add common folders"
(presets offered, duplicates skipped, config.txt still read by the Python app).
Run:  sh native-app/tests/run.sh
"""

import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVE = os.path.dirname(HERE)
ROOT = os.path.dirname(NATIVE)
sys.path.insert(0, os.path.join(ROOT, "pys60"))

import rssync as pyengine  # noqa: E402

CLI = os.environ.get("RSSYNC_CLI", os.path.join(NATIVE, "build", "rssync_cli"))
KEY = "0123456789abcdef0123456789abcdef"


def cli(*args):
    p = subprocess.run([CLI, "folders"] + list(args), stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    out = p.stdout.decode("utf-8")
    if p.returncode != 0:
        raise AssertionError("rssync_cli folders %r: exit %d\n%s" % (args, p.returncode, out))
    return out.splitlines()


class ConfigDir(object):
    def __init__(self, name="N82", folders=()):
        self.tmp = tempfile.mkdtemp()
        self.path = os.path.join(self.tmp, "config.txt")
        lines = ["server = 192.168.1.5", "port = 8388", "device = n82-1",
                 "name = %s" % name, "key = %s" % KEY, ""]
        for fname, local, mode in folders:
            lines += ["[folder:%s]" % fname, "local = %s" % local, "mode = %s" % mode,
                      "ignores = ", ""]
        with open(self.path, "w", encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n")

    def close(self):
        shutil.rmtree(self.tmp, ignore_errors=True)


class Normalise(unittest.TestCase):
    def test_paths_are_made_canonical(self):
        got = cli("norm", "e:\\Images", "E:/Images/", "  E:\\\\Images\\\\Camera\\ ", "E:",
                  "c:\\", "C:\\Data\\Images")
        self.assertEqual(got, ["E:\\Images", "E:\\Images", "E:\\Images\\Camera", "E:\\",
                               "C:\\", "C:\\Data\\Images"])

    def test_bad_paths_are_refused(self):
        got = cli("norm", "", "Images", "\\Images", "1:\\x", "E:Images", "E:\\a:b",
                  "E:\\a*", "E:\\a?b", "E:\\..", "E:\\x\\..\\sys", "E:\\.", "E:\\a|b",
                  "E:\\a\tb")
        self.assertEqual(got, ["<bad>"] * 13)


class SafeNames(unittest.TestCase):
    def test_only_safe_characters_are_kept(self):
        got = cli("safe", "Images", "My Photos", "a/b\\c:d", "Grüße", "  .x. ", "...",
                  "", "a" * 60, "x_y-z.1")
        self.assertEqual(got, ["Images", "My Photos", "a_b_c_d", "Gr__e", "x", "folder",
                               "folder", "a" * 40, "x_y-z.1"])

    def test_every_name_is_accepted_by_the_android_server_rule(self):
        import re
        for s in cli("safe", "Ä Ö", "a<b>c", "日本", "x" * 100, "  "):
            self.assertTrue(re.match(r"^[A-Za-z0-9._ -]+$", s), s)
            self.assertFalse(s[0] in ". " or s[-1] in ". ", s)
            self.assertLessEqual(len(s), 40)

    def test_automatic_names(self):
        cases = [
            ("N82", "E:\\Images", "N82-Images"),
            ("N82", "e:\\images\\", "N82-images"),
            ("N82", "C:\\Data\\Images", "N82-Images-C"),
            ("my n79", "E:\\Videos", "my-n79-Videos"),
            ("phone", "E:\\Images", "Images"),        # the default name is not a name
            ("", "E:\\Sounds\\Digital", "Digital"),
            ("Nokia/N82!", "E:\\Fotos 2009", "Nokia_N82_-Fotos 2009"),
            ("N82", "E:\\Grüße", "N82-Gr__e"),
            ("a very long phone name indeed", "E:\\Images",
             "a-very-long-phone-na-Images"),
        ]
        for phone, local, want in cases:
            self.assertEqual(cli("auto", phone, local), [want], (phone, local))


class Checks(unittest.TestCase):
    def setUp(self):
        self.c = ConfigDir(folders=[("N82-Images", "E:\\Images", "sendonly"),
                                    ("docs", "C:\\Data\\Docs\\", "twoway")])
        self.cfg = self.c.path

    def tearDown(self):
        self.c.close()

    def check(self, *paths, **kw):
        return [l.split()[0] for l in cli("check", self.cfg, str(kw.get("except_", -1)),
                                          *paths)]

    def test_drive_roots_are_refused(self):
        self.assertEqual(self.check("C:\\", "E:\\", "e:", "F:/"), ["root"] * 4)

    def test_system_folders_are_refused(self):
        self.assertEqual(self.check("C:\\sys", "C:\\sys\\bin", "c:\\Private\\10003a3f",
                                    "C:\\resource", "E:\\private", "E:\\System\\Apps",
                                    "C:\\system"), ["system"] * 7)

    def test_folders_named_like_system_ones_deeper_down_are_fine(self):
        self.assertEqual(self.check("E:\\Others\\private", "C:\\Data\\sys"), ["ok", "ok"])

    def test_duplicates_and_nesting_are_refused(self):
        got = cli("check", self.cfg, "-1", "E:\\Images", "e:\\IMAGES\\", "E:\\Images\\Camera",
                  "C:\\Data", "C:\\Data\\Docs\\x", "E:\\Images2", "E:\\Videos")
        self.assertEqual(got, ["same 0", "same 0", "inside 0", "contains 1", "inside 1",
                               "ok -1", "ok -1"])

    def test_the_folder_being_edited_does_not_clash_with_itself(self):
        self.assertEqual(self.check("E:\\Images", except_=0), ["ok"])
        self.assertEqual(self.check("E:\\Images\\Camera", except_=0), ["ok"])
        self.assertEqual(self.check("E:\\Images", except_=1), ["same"])

    def test_bad_paths(self):
        self.assertEqual(self.check("", "Images", "E:\\a?"), ["bad"] * 3)

    def test_retrosyncs_own_folders_are_refused(self):
        # as if config.txt were E:\RetroSync\config.txt on the phone
        os.environ["RS_CFG_AS"] = "E:\\RetroSync\\config.txt"
        try:
            got = self.check("E:\\RetroSync", "e:\\retrosync\\", "E:\\RetroSync\\native-data",
                             "E:\\RetroSync\\native-data\\state", "E:\\RetroSync\\data",
                             "E:\\RetroSync\\Photos")
        finally:
            del os.environ["RS_CFG_AS"]
        self.assertEqual(got, ["appdata"] * 5 + ["ok"])


class Presets(unittest.TestCase):
    def test_only_existing_folders_are_offered(self):
        c = ConfigDir()
        try:
            got = cli("presets", c.path, "E:\\Images", "E:\\Videos", "C:\\Data\\Images")
            self.assertEqual(got, ["offer E:\\Images|Photos|1",
                                   "offer E:\\Videos|Videos|1",
                                   "offer C:\\Data\\Images|Photos|1"])
            self.assertEqual(cli("presets", c.path), [])
        finally:
            c.close()

    def test_already_synced_ones_are_skipped(self):
        c = ConfigDir(folders=[("photos", "e:\\images\\", "twoway"),
                               ("all", "C:\\Data", "twoway")])
        try:
            got = cli("presets", c.path, "E:\\Images", "E:\\Videos", "C:\\Data\\Images",
                      "C:\\Data\\Videos", "E:\\Sounds")
            self.assertEqual(got, ["offer E:\\Videos|Videos|1",
                                   "offer E:\\Sounds|Sounds|0",
                                   "skip E:\\Images", "skip C:\\Data\\Images",
                                   "skip C:\\Data\\Videos"])
        finally:
            c.close()

    def test_adding_names_folders_and_skips_duplicates(self):
        c = ConfigDir(name="N82", folders=[("N82-Images", "E:\\Old", "twoway")])
        try:
            out = os.path.join(c.tmp, "out.txt")
            got = cli("add", c.path, out, "sendonly", "E:\\Images", "E:\\Videos",
                      "C:\\Data\\Images", "E:\\Videos", "E:\\Old\\x", "E:\\", "C:\\sys")
            self.assertEqual(got, ["added N82-Images-2|E:\\Images",
                                   "added N82-Videos|E:\\Videos",
                                   "added N82-Images-C|C:\\Data\\Images",
                                   "refused same", "refused inside", "refused root",
                                   "refused system"])
            # the Python app reads what native wrote, folder for folder
            d = pyengine.Config(out).load()
            self.assertEqual([(f.name, f.local, f.mode) for f in d.folders],
                             [("N82-Images", "E:\\Old", "twoway"),
                              ("N82-Images-2", "E:\\Images", "sendonly"),
                              ("N82-Videos", "E:\\Videos", "sendonly"),
                              ("N82-Images-C", "C:\\Data\\Images", "sendonly")])
            self.assertEqual((d.server, d.key, d.name), ("192.168.1.5", KEY, "N82"))
            # and native reads it back unchanged
            again = os.path.join(c.tmp, "again.txt")
            cli("add", out, again, "sendonly")
            with open(out) as a, open(again) as b:
                self.assertEqual(a.read(), b.read())
        finally:
            c.close()

    def test_default_phone_name_gives_plain_names(self):
        c = ConfigDir(name="phone")
        try:
            out = os.path.join(c.tmp, "out.txt")
            got = cli("add", c.path, out, "sendonly", "E:\\Images", "C:\\Data\\Videos")
            self.assertEqual(got, ["added Images|E:\\Images", "added Videos-C|C:\\Data\\Videos"])
        finally:
            c.close()


if __name__ == "__main__":
    unittest.main(verbosity=2)
