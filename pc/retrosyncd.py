#!/usr/bin/env python3
"""retrosyncd -- the computer side of RetroSync.

RetroSync keeps a folder on a Nokia S60 3rd Edition phone (N79, N82, N95, E71,
6120 ...) in sync with a folder on a PC, NAS or Raspberry Pi, over Wi-Fi. The
phone runs a small Python app; this daemon is the other half.

This file is the whole computer side: no dependencies, one Python 3 file, runs
on Linux, Windows and macOS.  See ../protocol/PROTOCOL.md for the wire protocol
and ../README.md for what it does and does not do.

    retrosyncd.py init                 write a starter config file
    retrosyncd.py key [--device n79]   make a key for a phone
    retrosyncd.py serve                run the server
    retrosyncd.py status               what each folder has, and what is pending
    retrosyncd.py discover             listen for phones looking for a server
"""

import argparse
import configparser
import fnmatch
import json
import os
import shutil
import socket
import socketserver
import subprocess
import sys
import threading
import time
import traceback

VERSION = "1.0.0"
PROTO = "RETROSYNC/1"
DEFAULT_PORT = 8388
DEFAULT_DISCOVERY_PORT = 8389
CHUNK = 32768
DEFAULT_IGNORES = (".retrosync", ".stfolder", ".stversions", ".stignore",
                   "Thumbs.db", "desktop.ini", ".DS_Store", "*.rssync-part")
NAME_MAX = 250

# --------------------------------------------------------------------------
# small helpers


def now_str():
    return time.strftime("%Y%m%d-%H%M%S")


def log_stamp():
    return time.strftime("%Y-%m-%d %H:%M:%S")


class Log(object):
    """Append-only log file, rotated at 1 MB. Also echoes to the console."""

    def __init__(self, path, echo=True):
        self.path = path
        self.echo = echo
        self.lock = threading.Lock()

    def __call__(self, msg):
        line = log_stamp() + " " + msg
        if self.echo:
            try:
                print(line, flush=True)
            except Exception:
                pass
        if not self.path:
            return
        with self.lock:
            try:
                d = os.path.dirname(self.path)
                if d:
                    os.makedirs(d, exist_ok=True)
                if os.path.exists(self.path) and os.path.getsize(self.path) > 1000000:
                    os.replace(self.path, self.path + ".1")
                with open(self.path, "a", encoding="utf-8") as f:
                    f.write(line + "\n")
            except OSError:
                pass


def human_size(n):
    if n is None:
        return "?"
    n = float(n)
    for unit in ("B", "KB", "MB", "GB", "TB"):
        if n < 1024 or unit == "TB":
            if unit == "B":
                return "%d B" % int(n)
            return "%.1f %s" % (n, unit)
        n = n / 1024.0
    return "%.1f TB" % n


def enc(path):
    """Percent-encode a folder-relative path for the wire (UTF-8 bytes)."""
    if isinstance(path, bytes):
        data = path
    else:
        data = path.encode("utf-8", "surrogateescape")
    out = []
    for b in data:
        c = chr(b)
        if (c.isalnum() and b < 128) or c in "-._~/":
            out.append(c)
        else:
            out.append("%%%02X" % b)
    return "".join(out)


def dec(text):
    """Reverse of enc(); returns a str with "/" separators."""
    data = bytearray()
    i = 0
    while i < len(text):
        c = text[i]
        if c == "%" and i + 2 < len(text) + 1:
            try:
                data.append(int(text[i + 1:i + 3], 16))
                i += 3
                continue
            except ValueError:
                raise ValueError("bad escape in path")
        data.extend(c.encode("utf-8", "surrogateescape"))
        i += 1
    return data.decode("utf-8", "surrogateescape")


def norm_rel(rel):
    """Validate a wire path and turn it into an OS path relative to the root.

    Raises ValueError for anything that could escape the folder.
    """
    rel = rel.replace("\\", "/")
    if not rel or rel.startswith("/"):
        raise ValueError("empty or absolute path")
    bits = []
    for part in rel.split("/"):
        if part in ("", "."):
            continue
        if part == "..":
            raise ValueError("parent path")
        if ":" in part or "\x00" in part:
            raise ValueError("illegal character")
        if len(part.encode("utf-8")) > NAME_MAX:
            raise ValueError("name too long")
        bits.append(part)
    if not bits:
        raise ValueError("empty path")
    return os.path.join(*bits)


def is_ignored(rel, ignores):
    """True for a path that must never be transferred."""
    parts = rel.split("/")
    for p in parts:
        if p in (".retrosync", ".stfolder", ".stversions", ".stignore"):
            return True
    for p in parts:
        if ".rssync-part" in p:
            return True
        for pat in ignores:
            if fnmatch.fnmatchcase(p, pat):
                return True
    name = parts[-1]
    for pat in ignores:
        if fnmatch.fnmatchcase(name, pat):
            return True
        if fnmatch.fnmatchcase(rel, pat):
            return True
    return False


def safe_join(root, rel):
    path = os.path.join(root, norm_rel(rel))
    # belt and braces: the resolved path must stay inside the root
    real_root = os.path.realpath(root)
    real_path = os.path.realpath(os.path.dirname(path))
    if real_path != real_root and not real_path.startswith(real_root + os.sep):
        raise ValueError("path escapes the folder")
    return path


# --------------------------------------------------------------------------
# one synced folder


class Folder(object):
    def __init__(self, name, root, device, mode, ignores, state_dir, retain_days=30):
        self.name = name
        self.root = os.path.abspath(os.path.expanduser(root))
        self.device = device
        self.mode = mode if mode in ("twoway", "sendonly", "receiveonly") else "twoway"
        self.ignores = list(DEFAULT_IGNORES) + list(ignores)
        self.state_dir = state_dir
        self.retain_days = retain_days
        self.lock = threading.Lock()
        self.state_path = os.path.join(state_dir, "state.json")
        self.files = {}
        self.load()

    # ---- state

    def load(self):
        try:
            with open(self.state_path, "r", encoding="utf-8") as f:
                data = json.load(f)
            if isinstance(data.get("files"), dict):
                self.files = data["files"]
            else:
                self.files = {}
        except (OSError, ValueError):
            self.files = {}

    def save(self):
        os.makedirs(self.state_dir, exist_ok=True)
        tmp = self.state_path + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump({"version": 1, "files": self.files}, f, sort_keys=True)
        os.replace(tmp, self.state_path)

    def state_of(self, rel):
        return self.files.get(rel)

    def set_state(self, rel, size, mtime):
        self.files[rel] = {"size": int(size), "mtime": int(mtime)}

    def mark_deleted(self, rel, when=None):
        self.files[rel] = {"size": 0, "mtime": 0, "deleted": True,
                           "deleted_at": int(when or time.time())}

    def prune(self):
        """Forget tombstones older than retain_days (nothing to sync any more)."""
        cutoff = time.time() - self.retain_days * 86400
        gone = []
        for rel, st in self.files.items():
            if st.get("deleted") and int(st.get("deleted_at", 0)) < cutoff:
                gone.append(rel)
        for rel in gone:
            del self.files[rel]
        return len(gone)

    # ---- disk

    def scan(self):
        """{relpath: (size, mtime)} for every file in the folder."""
        out = {}
        root = self.root
        for dirpath, dirnames, filenames in os.walk(root, followlinks=False):
            keep = []
            for d in dirnames:
                rel = self.rel_of(os.path.join(dirpath, d))
                if d in (".retrosync", ".stfolder", ".stversions") or is_ignored(rel, self.ignores):
                    continue
                keep.append(d)
            dirnames[:] = keep
            for fn in filenames:
                full = os.path.join(dirpath, fn)
                rel = self.rel_of(full)
                if is_ignored(rel, self.ignores):
                    continue
                try:
                    st = os.lstat(full)
                except OSError:
                    continue
                if not os.path.isfile(full):
                    continue
                out[rel] = (int(st.st_size), int(st.st_mtime))
        return out

    def rel_of(self, full):
        rel = os.path.relpath(full, self.root)
        return rel.replace(os.sep, "/")

    def index(self, scanned=None):
        """The list to send the phone: files, plus deletions since last sync.

        A deletion is only announced for a path this daemon knew before, so a
        brand new phone can never wipe a folder it has not seen yet.
        """
        files = self.scan() if scanned is None else scanned
        entries = []
        for rel in files:
            size, mtime = files[rel]
            entries.append(("F", rel, size, mtime))
        for rel, st in self.files.items():
            if st.get("deleted"):
                if rel not in files:
                    entries.append(("X", rel, 0, 0))
            elif rel not in files:
                entries.append(("X", rel, 0, 0))
        entries.sort(key=lambda e: e[1])
        return entries

    # ---- keep what we replace or delete

    def backup(self, rel, path):
        """Copy a file that is about to be overwritten into versions/."""
        if not os.path.isfile(path):
            return
        dest = os.path.join(self.state_dir, "versions", now_str(), norm_rel(rel))
        try:
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            shutil.copy2(path, dest)
        except OSError as e:
            raise OSError("versioning %s: %s" % (rel, e))

    def trash(self, rel, path):
        dest = os.path.join(self.state_dir, "trash", now_str(), norm_rel(rel))
        try:
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            shutil.move(path, dest)
        except OSError as e:
            raise OSError("trashing %s: %s" % (rel, e))

    def part_path(self, rel):
        key = enc(rel).replace("/", "_")
        d = os.path.join(self.state_dir, "parts")
        os.makedirs(d, exist_ok=True)
        return os.path.join(d, key + ".part")

    def finish_put(self, rel, size, mtime, part):
        """Move a completed part file into place, keeping the old version."""
        final = safe_join(self.root, rel)
        os.makedirs(os.path.dirname(final) or self.root, exist_ok=True)
        if os.path.exists(final):
            old = os.stat(final)
            if (int(old.st_size), int(old.st_mtime)) != (int(size), int(mtime)):
                self.backup(rel, final)
        os.replace(part, final)
        try:
            os.utime(final, (int(mtime), int(mtime)))
        except OSError:
            pass
        st = os.stat(final)
        self.set_state(rel, st.st_size, st.st_mtime)
        return int(st.st_size)

    def commit(self):
        """Persist what happened in this session, and notice PC-side deletes."""
        files = self.scan()
        added = 0
        for rel in self.files.keys():
            st = self.files[rel]
            if st.get("deleted"):
                if rel in files:
                    # came back (pushed from the phone, or restored here)
                    self.set_state(rel, files[rel][0], files[rel][1])
                    added += 1
                continue
            if rel not in files:
                self.mark_deleted(rel)
                added += 1
        pruned = self.prune()
        self.save()
        return added, pruned


# --------------------------------------------------------------------------
# config


class Config(object):
    def __init__(self, path):
        self.path = path
        self.name = socket.gethostname().split(".")[0] or "retrosync"
        self.bind = "0.0.0.0"
        self.port = DEFAULT_PORT
        self.discovery_port = DEFAULT_DISCOVERY_PORT
        self.state_dir = default_state_dir()
        self.log_path = ""
        self.on_sync = ""
        self.retain_days = 30
        self.devices = {}
        self.folders = []
        self.warnings = []
        if path and os.path.exists(path):
            self.read(path)

    def read(self, path):
        cp = configparser.ConfigParser(interpolation=None)
        try:
            cp.read(path, encoding="utf-8")
        except configparser.Error as e:
            raise SystemExit("config %s: %s" % (path, e))
        if cp.has_section("server"):
            s = cp["server"]
            self.name = s.get("name", self.name).strip()
            self.bind = s.get("bind", self.bind).strip()
            self.port = s.getint("port", self.port)
            self.discovery_port = s.getint("discovery_port", self.discovery_port)
            self.state_dir = os.path.expanduser(s.get("state_dir", self.state_dir).strip())
            self.log_path = os.path.expanduser(s.get("log", self.log_path).strip())
            self.on_sync = s.get("on_sync", "").strip()
            self.retain_days = s.getint("retain_days", self.retain_days)
        for section in cp.sections():
            if section.startswith("device:"):
                key = section.split(":", 1)[1].strip()
                self.devices[key] = cp[section].get("key", "").strip()
            elif section.startswith("folder:"):
                name = section.split(":", 1)[1].strip()
                s = cp[section]
                root = os.path.expanduser(s.get("path", "").strip())
                if not root:
                    self.warnings.append("folder %s: no path" % name)
                    continue
                device = s.get("device", "").strip()
                ignores = [p.strip() for p in s.get("ignores", "").split(",") if p.strip()]
                state = os.path.join(self.state_dir, "folders", name)
                self.folders.append(Folder(name, root, device,
                                           s.get("mode", "twoway").strip(),
                                           ignores, state, self.retain_days))
                if device and device not in self.devices:
                    self.warnings.append("folder %s: device %r has no key" % (name, device))
        if not self.folders:
            self.warnings.append("no [folder:...] sections: nothing to sync")

    def device_key(self, device):
        return self.devices.get(device, "")


def default_state_dir():
    base = os.environ.get("XDG_STATE_HOME") or os.path.join(os.path.expanduser("~"),
                                                           ".local", "state")
    return os.path.join(base, "retrosyncd")


TEMPLATE = """\
# retrosyncd.conf -- RetroSync on the computer
#
# 1. Pick a folder below, and the phone it belongs to.
# 2. Run:  retrosyncd.py key --device n79
#    and paste the printed key into the app on the phone (Servers > Add server).
# 3. Run:  retrosyncd.py serve

[server]
name = my-pc
bind = 0.0.0.0
port = 8388
discovery_port = 8389
state_dir = ~/.local/state/retrosyncd
log = ~/.local/state/retrosyncd/retrosyncd.log
retain_days = 30
# Run a command after a session that changed something (optional).
# Handy with Syncthing, which then rescans the folder straight away:
# on_sync = curl -fsS -X POST "http://127.0.0.1:8384/rest/db/scan?folder=phone"
on_sync =

[device:n79]
key = PASTE_KEY_HERE

[folder:photos]
device = n79
path = ~/retrosync/photos
mode = twoway
ignores = *.tmp, ~$*
"""


# --------------------------------------------------------------------------
# session


class Line(object):
    """Buffered line + exact-byte I/O on a socket. Same class on the phone."""

    def __init__(self, sock, timeout=60):
        self.sock = sock
        self.buf = b""
        self.sock.settimeout(timeout)

    def readline(self, limit=65536):
        while True:
            i = self.buf.find(b"\n")
            if i >= 0:
                line = self.buf[:i]
                self.buf = self.buf[i + 1:]
                return line.rstrip(b"\r").decode("utf-8", "surrogateescape")
            if len(self.buf) > limit:
                raise ValueError("line too long")
            data = self.sock.recv(4096)
            if not data:
                if not self.buf:
                    return None
                raise ConnectionError("connection closed mid-line")
            self.buf += data

    def read_exact(self, n):
        while len(self.buf) < n:
            data = self.sock.recv(max(4096, min(n - len(self.buf), 65536)))
            if not data:
                raise ConnectionError("connection closed mid-file")
            self.buf += data
        out = self.buf[:n]
        self.buf = self.buf[n:]
        return out

    def send(self, data):
        self.sock.sendall(data)

    def line(self, text):
        self.send((text + "\n").encode("utf-8", "surrogateescape"))


class Session(object):
    def __init__(self, folder, conn, log):
        self.f = folder
        self.c = conn
        self.log = log
        self.files_in = 0
        self.files_out = 0
        self.deleted = 0
        self.bytes_in = 0
        self.bytes_out = 0
        self.changed = False

    def err(self, code, msg):
        self.c.line("ERR %s %s" % (code, msg.replace("\n", " ")))

    def run(self):
        while True:
            line = self.c.readline()
            if line is None:
                break
            if not line:
                continue
            op = line.split(" ", 1)[0]
            if op == "INDEX":
                self.op_index()
            elif op == "GET":
                self.op_get(line)
            elif op == "PUT":
                self.op_put(line)
            elif op == "DEL":
                self.op_del(line)
            elif op == "COMMIT":
                self.op_commit()
            elif op == "PING":
                self.c.line("PONG")
            elif op == "BYE":
                self.c.line("BYE")
                break
            else:
                self.err("proto", "unknown command")
                break

    def op_index(self):
        scanned = self.f.scan()
        entries = self.f.index(scanned)
        for e in entries:
            self.c.line("%s %s %d %d" % (e[0], enc(e[1]), e[2], e[3]))
        self.c.line("END %d" % len(entries))

    def op_get(self, line):
        bits = line.split(" ")
        if len(bits) != 4:
            return self.err("proto", "GET needs path offset length")
        rel = dec(bits[1])
        try:
            offset = int(bits[2])
            length = int(bits[3])
        except ValueError:
            return self.err("proto", "bad numbers")
        if self.f.mode == "sendonly":
            return self.err("denied", "folder is send-only")
        try:
            path = safe_join(self.f.root, rel)
            size = os.path.getsize(path)
            st = os.stat(path)
        except (ValueError, OSError):
            return self.err("notfound", "no such file")
        if offset >= size:
            return self.err("notfound", "offset past end")
        n = min(length, size - offset, 1 << 20)
        with open(path, "rb") as fh:
            fh.seek(offset)
            data = fh.read(n)
        self.c.line("DATA %d" % len(data))
        self.c.send(data)
        self.bytes_out += len(data)
        self.files_out += 1
        self.log("  get %s %s @%d +%d" % (rel, human_size(size), offset, len(data)))

    def op_put(self, line):
        bits = line.split(" ")
        if len(bits) != 4:
            return self.err("proto", "PUT needs path size mtime")
        rel = dec(bits[1])
        try:
            size = int(bits[2])
            mtime = int(bits[3])
        except ValueError:
            return self.err("proto", "bad numbers")
        if self.f.mode == "receiveonly":
            return self.err("denied", "folder is receive-only")
        try:
            safe_join(self.f.root, rel)
        except ValueError as e:
            return self.err("badpath", str(e))
        if is_ignored(rel, self.f.ignores):
            return self.err("denied", "ignored path")
        part = self.f.part_path(rel)
        offset = 0
        meta = part + ".meta"
        try:
            if os.path.getsize(part) > 0:
                with open(meta, "r", encoding="utf-8") as fh:
                    want = fh.read().split(" ")
                if int(want[0]) == size and int(want[1]) == mtime:
                    offset = os.path.getsize(part)
        except (OSError, ValueError, IndexError):
            offset = 0
        if offset == 0:
            with open(part, "wb"):
                pass
            with open(meta, "w", encoding="utf-8") as fh:
                fh.write("%d %d" % (size, mtime))
        self.c.line("GO %d %d" % (CHUNK, offset))
        got = offset
        fh = open(part, "ab")
        try:
            while True:
                head = self.c.readline()
                if head is None:
                    raise ConnectionError("phone went away")
                if not head.startswith("CHUNK"):
                    raise ValueError("expected CHUNK")
                n = int(head.split(" ")[1])
                if n == 0:
                    break
                if n > CHUNK:
                    raise ValueError("chunk too big")
                if got + n > size:
                    raise ValueError("more data than announced")
                data = self.c.read_exact(n)
                fh.write(data)
                got += n
        finally:
            fh.close()
        if got != size:
            # keep the part file: the next session resumes from here
            return self.err("short", "got %d of %d bytes" % (got, size))
        try:
            self.f.finish_put(rel, size, mtime, part)
            try:
                os.remove(meta)
            except OSError:
                pass
        except OSError as e:
            return self.err("io", str(e))
        self.files_in += 1
        self.bytes_in += size
        self.changed = True
        self.log("  put %s %s" % (rel, human_size(size)))
        self.c.line("STORED %d" % size)

    def op_del(self, line):
        bits = line.split(" ")
        if len(bits) != 2:
            return self.err("proto", "DEL needs path")
        rel = dec(bits[1])
        if self.f.mode == "receiveonly":
            return self.err("denied", "folder is receive-only")
        try:
            path = safe_join(self.f.root, rel)
        except ValueError as e:
            return self.err("badpath", str(e))
        if os.path.exists(path):
            try:
                self.f.trash(rel, path)
            except OSError as e:
                return self.err("io", str(e))
            d = os.path.dirname(path)
            while d and os.path.realpath(d) != os.path.realpath(self.f.root):
                try:
                    os.rmdir(d)
                except OSError:
                    break
                d = os.path.dirname(d)
        self.f.mark_deleted(rel)
        self.deleted += 1
        self.changed = True
        self.log("  del %s (kept in trash)" % rel)
        self.c.line("DELETED")

    def op_commit(self):
        added, pruned = self.f.commit()
        self.c.line("OK %d %d %d %d %d" % (self.files_in, self.files_out,
                                           self.deleted, self.bytes_in, self.bytes_out))
        if pruned:
            self.log("  forgot %d old deletions" % pruned)


class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        srv = self.server
        cfg = srv.cfg
        conn = Line(self.request)
        self.request.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        peer = "%s" % (self.client_address[0],)
        try:
            line = conn.readline()
            if not line:
                return
            bits = line.split(" ")
            if len(bits) != 4 or bits[0] != PROTO:
                conn.line("ERR proto bad greeting")
                return
            try:
                folder_name = dec(bits[1])
            except ValueError:
                conn.line("ERR proto bad folder name")
                return
            device = bits[2]
            key = bits[3]
            folder = srv.folder_named(folder_name)
            if folder is None:
                conn.line("ERR nofolder no such folder")
                srv.log("REFUSED %s: no folder %r (have: %s)"
                        % (peer, folder_name, ", ".join([f.name for f in cfg.folders])))
                return
            want = cfg.device_key(folder.device)
            if not want or not hmac_equal(key, want):
                conn.line("ERR denied wrong key")
                srv.log("REFUSED %s for %s from %s: wrong key (device %r)"
                        % (peer, folder_name, device, folder.device))
                return
            if folder.device and device != folder.device:
                conn.line("ERR denied wrong device")
                srv.log("REFUSED %s for %s: folder belongs to %r, phone said %r"
                        % (peer, folder_name, folder.device, device))
                return
            if not folder.lock.acquire(False):
                conn.line("ERR busy already syncing")
                srv.log("BUSY %s for %s" % (peer, folder_name))
                return
            try:
                conn.line("OK %s %s %s" % (enc(folder.name), folder.mode, cfg.name))
                srv.log("session %s device=%s folder=%s mode=%s"
                        % (peer, device, folder.name, folder.mode))
                s = Session(folder, conn, srv.log)
                s.run()
                srv.log("session %s folder=%s done: %d in, %d out, %d deleted"
                        % (peer, folder.name, s.files_in, s.files_out, s.deleted))
                if s.changed:
                    srv.run_hook(folder)
            finally:
                folder.lock.release()
        except (ConnectionError, socket.timeout, ValueError, OSError) as e:
            srv.log("session %s error: %s" % (peer, e))
        except Exception:
            srv.log("session %s crashed:\n%s" % (peer, traceback.format_exc()))
        finally:
            try:
                self.request.close()
            except Exception:
                pass


def hmac_equal(a, b):
    """Constant-time string compare that also works if lengths differ."""
    if len(a) != len(b):
        return False
    diff = 0
    for i in range(len(a)):
        diff |= ord(a[i]) ^ ord(b[i])
    return diff == 0


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True

    def __init__(self, addr, cfg, log):
        self.cfg = cfg
        self.log = log
        self.folder_locks = {}
        socketserver.ThreadingTCPServer.__init__(self, addr, Handler)

    def folder_named(self, name):
        for f in self.cfg.folders:
            if f.name == name:
                return f
        return None

    def run_hook(self, folder):
        cmd = self.cfg.on_sync
        if not cmd:
            return
        self.log("running on_sync: %s" % cmd)
        try:
            subprocess.Popen(cmd, shell=True)
        except OSError as e:
            self.log("on_sync failed: %s" % e)


class Discovery(threading.Thread):
    daemon = True

    def __init__(self, cfg, log):
        threading.Thread.__init__(self)
        self.cfg = cfg
        self.log = log
        self.stop = False

    def run(self):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            s.bind((self.cfg.bind if self.cfg.bind != "0.0.0.0" else "", self.cfg.discovery_port))
        except OSError as e:
            self.log("discovery disabled: %s" % e)
            return
        s.settimeout(1.0)
        self.log("discovery on udp/%d" % self.cfg.discovery_port)
        while not self.stop:
            try:
                data, addr = s.recvfrom(512)
            except socket.timeout:
                continue
            except OSError:
                break
            msg = data.decode("utf-8", "replace").strip()
            if msg.startswith(PROTO + " DISCOVER"):
                reply = "%s %s %d" % (PROTO, enc(self.cfg.name), self.cfg.port)
                try:
                    s.sendto(reply.encode("utf-8"), addr)
                    self.log("discovery: answered %s" % (addr[0],))
                except OSError:
                    pass
        s.close()


# --------------------------------------------------------------------------
# commands


def cmd_init(args):
    path = os.path.expanduser(args.config)
    if os.path.exists(path) and not args.force:
        raise SystemExit("%s exists (use --force to overwrite)" % path)
    d = os.path.dirname(path)
    if d:
        os.makedirs(d, exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(TEMPLATE)
    print("wrote %s" % path)
    print("next: retrosyncd.py key --device n79")


def cmd_key(args):
    import secrets
    key = secrets.token_hex(16)
    print("# paste into RetroSync on the phone (Servers > this server > key)")
    print("[device:%s]" % (args.device or "n79"))
    print("key = %s" % key)


def cmd_serve(args):
    cfg_path = os.path.expanduser(args.config)
    cfg = Config(cfg_path)
    log = Log(cfg.log_path, echo=True)
    log("retrosyncd %s, %d folder(s), state in %s" % (VERSION, len(cfg.folders), cfg.state_dir))
    for w in cfg.warnings:
        log("warning: " + w)
    for f in cfg.folders:
        if not os.path.isdir(f.root):
            log("warning: folder %s: %s does not exist yet" % (f.name, f.root))
            os.makedirs(f.root, exist_ok=True)
        log("folder %s -> %s (device %s, %s)" % (f.name, f.root, f.device, f.mode))
    log("listening on %s:%d" % (cfg.bind, cfg.port))
    if cfg.discovery_port:
        Discovery(cfg, log).start()
    srv = Server((cfg.bind, cfg.port), cfg, log)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        log("stopped")
    finally:
        srv.server_close()


def cmd_status(args):
    cfg = Config(os.path.expanduser(args.config))
    print("retrosyncd %s on %s" % (VERSION, socket.gethostname()))
    if not cfg.folders:
        print("no folders configured (%s)" % cfg.path)
        return
    for f in cfg.folders:
        files = f.scan()
        total = 0
        for rel in files:
            total += files[rel][0]
        gone = 0
        for rel, st in f.files.items():
            if not st.get("deleted") and rel not in files:
                gone += 1
        print("\n%s" % f.name)
        print("  path      %s" % f.root)
        print("  device    %s (%s)" % (f.device, f.mode))
        print("  files     %d, %s" % (len(files), human_size(total)))
        print("  known     %d in state" % len(f.files))
        if gone:
            print("  deleted   %d known file(s) missing: the phone will delete them" % gone)
        print("  state     %s" % f.state_dir)
        vers = os.path.join(f.state_dir, "versions")
        if os.path.isdir(vers):
            n = 0
            for d in os.listdir(vers):
                for _, _, fs in os.walk(os.path.join(vers, d)):
                    n += len(fs)
            if n:
                print("  versions  %d file(s) in %s" % (n, vers))
        tr = os.path.join(f.state_dir, "trash")
        if os.path.isdir(tr):
            n = 0
            for d in os.listdir(tr):
                for _, _, fs in os.walk(os.path.join(tr, d)):
                    n += len(fs)
            if n:
                print("  trash     %d file(s) in %s" % (n, tr))


def cmd_discover(args):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("", args.port or DEFAULT_DISCOVERY_PORT))
    s.settimeout(1.0)
    print("listening on udp/%d for phones (Ctrl+C to stop)" % s.getsockname()[1])
    while True:
        try:
            data, addr = s.recvfrom(512)
        except socket.timeout:
            continue
        except KeyboardInterrupt:
            break
        print("%s: %s" % (addr[0], data.decode("utf-8", "replace").strip()))


def main(argv=None):
    p = argparse.ArgumentParser(prog="retrosyncd", description="RetroSync on the computer")
    p.add_argument("--version", action="version", version="retrosyncd " + VERSION)
    sub = p.add_subparsers(dest="cmd")

    def add_config(sp):
        sp.add_argument("-c", "--config", default="retrosyncd.conf",
                        help="config file (default: ./retrosyncd.conf)")

    sp = sub.add_parser("init", help="write a starter config file")
    add_config(sp)
    sp.add_argument("--force", action="store_true")
    sp.set_defaults(func=cmd_init)

    sp = sub.add_parser("key", help="print a key for a phone")
    sp.add_argument("--device", default="n79")
    sp.set_defaults(func=cmd_key)

    sp = sub.add_parser("serve", help="run the server")
    add_config(sp)
    sp.set_defaults(func=cmd_serve)

    sp = sub.add_parser("status", help="show what each folder holds")
    add_config(sp)
    sp.set_defaults(func=cmd_status)

    sp = sub.add_parser("discover", help="watch for phones looking for a server")
    sp.add_argument("--port", type=int, default=0)
    sp.set_defaults(func=cmd_discover)

    args = p.parse_args(argv)
    if not getattr(args, "func", None):
        p.print_help()
        return 2
    args.func(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
