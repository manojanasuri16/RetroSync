# RetroSync engine: folders, index, sync plan, and the RS/1 client.
#
# This module is the part of the phone app that does the real work. It is
# written for Python 2.2 as shipped in Python for S60 1.4.5 (no sets, no
# sorted(), no generators, no conditional expressions, no "with"), and it is
# also valid Python 3, so the same code can be exercised against the real
# retrosyncd on a PC (see ../tests/).
#
# It imports nothing from Symbian: the app passes in the folder paths and
# callbacks. That is what makes the PC tests possible.

import os
import socket
import sys
import time

VERSION = u"1.0.0"
PROTO = "RETROSYNC/1"
DEFAULT_PORT = 8388
DISCOVERY_PORT = 8389
CHUNK = 32768
MTIME_SLACK = 2          # FAT rounds timestamps; a second or two is not a change
PART_SUFFIX = u".rssync-part"
IGNORE_NAMES = (u".retrosync", u".stfolder", u".stversions", u".stignore",
                u"Thumbs.db", u"desktop.ini", u".DS_Store")

PY3 = sys.version_info[0] >= 3

if PY3:
    text_type = str
    binary_type = bytes
else:
    text_type = unicode
    binary_type = str

# byte-string constants: Python 2.2 has no b"" literal
if PY3:
    EMPTY = bytes()
    NL = "\n".encode("ascii")
    CR = "\r".encode("ascii")
else:
    EMPTY = ""
    NL = "\n"
    CR = "\r"


def to_bytes(s):
    if isinstance(s, binary_type):
        return s
    return s.encode("utf-8", "surrogateescape")


def to_text(s):
    if isinstance(s, text_type):
        return s
    return s.decode("utf-8", "surrogateescape")


def enc(path):
    """Percent-encode a path for the wire (same function as the daemon)."""
    data = to_bytes(path)
    out = []
    for i in range(len(data)):
        if PY3:
            b = data[i]
            c = chr(b)
        else:
            c = data[i]
            b = ord(c)
        if (b < 128 and (c.isalnum() or c in "-._~/")) or c == u"~":
            out.append(c)
        else:
            out.append("%%%02X" % b)
    return "".join(out)


def dec(text):
    """Reverse of enc()."""
    data = []
    i = 0
    n = len(text)
    while i < n:
        c = text[i]
        if c == "%" and i + 2 < n:
            try:
                data.append(int(text[i + 1:i + 3], 16))
                i = i + 3
                continue
            except ValueError:
                raise ValueError("bad escape")
        for b in to_bytes(c):
            if PY3:
                data.append(b)
            else:
                data.append(ord(b))
        i = i + 1
    if PY3:
        return bytes(data).decode("utf-8", "surrogateescape")
    return "".join([chr(b) for b in data]).decode("utf-8", "surrogateescape")


def human_size(n):
    n = float(n or 0)
    for unit in ("B", "KB", "MB", "GB"):
        if n < 1024 or unit == "GB":
            if unit == "B":
                return u"%d B" % int(n)
            return u"%.1f %s" % (n, unit)
        n = n / 1024.0
    return u"%.1f GB" % n


def human_duration(sec):
    sec = int(sec)
    if sec < 0:
        sec = 0
    if sec < 60:
        return u"%ds" % sec
    if sec < 3600:
        return u"%dm %02ds" % (sec / 60, sec % 60)
    return u"%dh %02dm" % (sec / 3600, (sec % 3600) / 60)


def err_text():
    try:
        import traceback
        e = sys.exc_info()[1]
        return u"%s: %s" % (e.__class__.__name__, e)
    except:
        return u"error"


# --------------------------------------------------------------------------
# a folder, as the app stores it


class Folder(object):
    def __init__(self, name, local, mode, ignores=None):
        self.name = to_text(name)
        self.local = to_text(local)
        self.mode = mode
        if self.mode not in ("twoway", "sendonly", "receiveonly"):
            self.mode = "twoway"
        self.ignores = ignores or []

    def ignores_name(self, rel):
        parts = rel.split(u"/")
        for p in parts:
            if p in IGNORE_NAMES:
                return 1
            if p.find(PART_SUFFIX) >= 0 or p.endswith(u"~"):
                return 1
            for pat in self.ignores:
                if _match(pat, p):
                    return 1
        name = parts[-1]
        for pat in self.ignores:
            if _match(pat, name) or _match(pat, rel):
                return 1
        return 0


def _match(pat, name):
    """Tiny glob: * and ? only. Avoids needing fnmatch on the phone."""
    if pat == name:
        return 1
    pi = 0
    ni = 0
    star = -1
    mark = 0
    while ni < len(name):
        if pi < len(pat) and (pat[pi] == u"?" or pat[pi] == name[ni]):
            pi = pi + 1
            ni = ni + 1
        elif pi < len(pat) and pat[pi] == u"*":
            star = pi
            mark = ni
            pi = pi + 1
        elif star >= 0:
            pi = star + 1
            mark = mark + 1
            ni = mark
        else:
            return 0
    while pi < len(pat) and pat[pi] == u"*":
        pi = pi + 1
    if pi == len(pat):
        return 1
    return 0


# --------------------------------------------------------------------------
# scanning the phone


def scan(root, folder, out=None, rel=u""):
    """{relpath: (size, mtime)} for every file under root."""
    if out is None:
        out = {}
    path = root
    if rel:
        path = os.path.join(root, rel.replace(u"/", os.sep))
    try:
        names = os.listdir(path)
    except (OSError, NotImplementedError):
        return out
    names.sort()
    for name in names:
        name = to_text(name)
        r = name
        if rel:
            r = rel + u"/" + name
        if folder.ignores_name(r):
            continue
        full = os.path.join(root, r.replace(u"/", os.sep))
        try:
            if os.path.isdir(full):
                scan(root, folder, out, r)
                continue
            st = os.stat(full)
        except OSError:
            continue
        out[r] = (int(st.st_size), int(st.st_mtime))
    return out


def local_path(root, rel):
    return os.path.join(root, rel.replace(u"/", os.sep))


def same(a, b):
    """Equal enough: size equal, mtime within the filesystem's slack."""
    if a is None or b is None:
        return 0
    if int(a[0]) != int(b[0]):
        return 0
    d = int(a[1]) - int(b[1])
    if d < 0:
        d = -d
    if d <= MTIME_SLACK:
        return 1
    return 0


# --------------------------------------------------------------------------
# what both sides agreed on last time


class State(object):
    def __init__(self, path):
        self.path = path
        self.files = {}

    def load(self):
        self.files = {}
        try:
            f = open(self.path, "r")
        except (IOError, OSError):
            return self.files
        try:
            for line in f:
                line = line.rstrip("\r\n")
                if not line:
                    continue
                bits = line.split("\t")
                if len(bits) != 3:
                    continue
                try:
                    self.files[dec(bits[0])] = (int(bits[1]), int(bits[2]))
                except (ValueError, UnicodeError):
                    pass
        finally:
            f.close()
        return self.files

    def save(self):
        d = os.path.dirname(self.path)
        if d and not os.path.isdir(d):
            try:
                os.makedirs(d)
            except OSError:
                pass
        tmp = self.path + ".tmp"
        f = open(tmp, "w")
        try:
            keys = list(self.files.keys())
            keys.sort()
            for rel in keys:
                size, mtime = self.files[rel]
                f.write("%s\t%d\t%d\n" % (enc(rel), size, mtime))
        finally:
            f.close()
        try:
            os.remove(self.path)
        except OSError:
            pass
        os.rename(tmp, self.path)


# --------------------------------------------------------------------------
# socket helpers


class Conn(object):
    def __init__(self, sock, timeout=60):
        self.sock = sock
        self.buf = EMPTY
        try:
            sock.settimeout(timeout)
        except (AttributeError, socket.error):
            pass

    def readline(self):
        while 1:
            i = self.buf.find(NL)
            if i >= 0:
                line = self.buf[:i]
                self.buf = self.buf[i + 1:]
                return to_text(line.rstrip(CR))
            data = self.sock.recv(4096)
            if not data:
                if not self.buf:
                    return None
                raise ConnectionError("closed mid-line")
            self.buf = self.buf + data

    def read_exact(self, n):
        while len(self.buf) < n:
            data = self.sock.recv(max(4096, min(n - len(self.buf), 65536)))
            if not data:
                raise ConnectionError("closed mid-file")
            self.buf = self.buf + data
        out = self.buf[:n]
        self.buf = self.buf[n:]
        return out

    def send(self, data):
        self.sock.sendall(data)

    def line(self, text):
        self.send(to_bytes(text + "\n"))

    def close(self):
        try:
            self.sock.close()
        except:
            pass


if PY3:
    ConnectionError = ConnectionError
else:
    class ConnectionError(Exception):
        pass


class SyncError(Exception):
    pass


class Cancelled(Exception):
    pass


# --------------------------------------------------------------------------
# one sync


class Stats(object):
    def __init__(self):
        self.sent = 0
        self.got = 0
        self.bytes_sent = 0
        self.bytes_got = 0
        self.deleted_local = 0
        self.deleted_remote = 0
        self.conflicts = 0
        self.skipped = 0
        self.errors = []
        self.server = u""
        self.folder = u""

    def summary(self):
        bits = []
        if self.sent:
            bits.append(u"%d sent (%s)" % (self.sent, human_size(self.bytes_sent)))
        if self.got:
            bits.append(u"%d received (%s)" % (self.got, human_size(self.bytes_got)))
        if self.deleted_local:
            bits.append(u"%d deleted here" % self.deleted_local)
        if self.deleted_remote:
            bits.append(u"%d deleted there" % self.deleted_remote)
        if self.conflicts:
            bits.append(u"%d conflict(s) kept" % self.conflicts)
        if self.errors:
            bits.append(u"%d error(s)" % len(self.errors))
        if not bits:
            return u"Already in sync"
        return u", ".join(bits)


class Session(object):
    """Syncs one folder. Run it in a worker thread; call cancelled() to stop."""

    def __init__(self, host, port, key, device, folder, state_dir,
                 log=None, progress=None, cancelled=None, mode_override=None,
                 chunk=CHUNK):
        self.host = to_text(host)
        self.port = int(port or DEFAULT_PORT)
        self.key = to_text(key)
        self.device = to_text(device)
        self.folder = folder
        self.state_dir = to_text(state_dir)
        self.log = log
        self.progress = progress
        self.is_cancelled = cancelled
        self.chunk = int(chunk or CHUNK)
        self.stats = Stats()
        self.stats.folder = folder.name
        self.conn = None
        self.state = State(os.path.join(self.state_dir, "state",
                                        _safe_name(folder.name) + u".txt"))
        self.mode = mode_override or folder.mode
        self.remote_mode = u"twoway"
        self.server_name = u""
        self.total = 0
        self.done = 0

    # ---- small utilities

    def say(self, msg):
        if self.log is not None:
            try:
                self.log(msg)
            except:
                pass

    def tick(self, rel, direction, file_done, file_total):
        if self.progress is not None:
            try:
                self.progress(rel, direction, file_done, file_total,
                              self.done, self.total)
            except:
                pass

    def check_cancel(self):
        if self.is_cancelled is not None and self.is_cancelled():
            raise Cancelled("cancelled")

    def add_done(self, n):
        self.done = self.done + n

    # ---- the whole thing

    def run(self):
        local = scan(self.folder.local, self.folder)
        self.state.load()
        self.say(u"local: %d file(s)" % len(local))
        self.connect()
        try:
            remote, tombstones = self.read_index()
            self.say(u"remote: %d file(s), %d deletion(s)"
                     % (len(remote), len(tombstones)))
            plan = self.plan(local, remote, tombstones)
            self.plan_total(plan, local, remote)
            self.execute(plan, local, remote)
            self.commit()
        finally:
            try:
                self.close()
            finally:
                try:
                    self.state.save()
                except (OSError, IOError):
                    self.say(u"could not save state: %s" % err_text())
        return self.stats

    def connect(self):
        sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        try:
            sock.connect((self.host, self.port))
        except socket.error:
            try:
                sock.close()
            except:
                pass
            raise SyncError(u"cannot reach %s:%d" % (self.host, self.port))
        self.conn = Conn(sock)
        self.conn.line(u"%s %s %s %s" % (PROTO, enc(self.folder.name),
                                         self.device, self.key))
        line = self.conn.readline()
        if line is None:
            raise SyncError(u"server closed the connection")
        if not line.startswith("OK "):
            msg = line
            if line.startswith("ERR "):
                bits = line.split(" ", 2)
                if len(bits) == 3:
                    msg = _friendly(bits[1], bits[2])
            raise SyncError(msg)
        bits = line.split(" ")
        self.remote_mode = u"twoway"
        if len(bits) > 2:
            self.remote_mode = bits[2]
        self.server_name = self.host
        if len(bits) > 3:
            self.server_name = u" ".join(bits[3:])
        self.stats.server = self.server_name
        self.say(u"connected to %s (%s)" % (self.server_name, self.remote_mode))

    def read_index(self):
        self.conn.line(u"INDEX")
        remote = {}
        tombstones = {}
        while 1:
            line = self.conn.readline()
            if line is None:
                raise SyncError(u"server closed while sending the file list")
            if line.startswith("END"):
                break
            bits = line.split(" ")
            if len(bits) != 4:
                raise SyncError(u"bad file list line: %s" % line)
            rel = dec(bits[1])
            if self.folder.ignores_name(rel):
                continue
            if bits[0] == "F":
                remote[rel] = (int(bits[2]), int(bits[3]))
            elif bits[0] == "X":
                tombstones[rel] = 1
        return remote, tombstones

    # ---- decide what to do

    def plan(self, local, remote, tombstones):
        """Three-way compare: phone, computer, and what they agreed last time."""
        plan = []
        paths = {}
        for rel in local.keys():
            paths[rel] = 1
        for rel in remote.keys():
            paths[rel] = 1
        for rel in tombstones.keys():
            paths[rel] = 1
        for rel in self.state.files.keys():
            paths[rel] = 1
        keys = list(paths.keys())
        keys.sort()
        send_only = self.mode == "sendonly" or self.remote_mode == "receiveonly"
        recv_only = self.mode == "receiveonly" or self.remote_mode == "sendonly"
        for rel in keys:
            self.check_cancel()
            l = local.get(rel)
            if rel in tombstones:
                r = None
            else:
                r = remote.get(rel)
            b = self.state.files.get(rel)
            l_changed = not same(l, b)
            r_changed = not same(r, b)
            if not l_changed and not r_changed:
                continue
            if not l_changed and r_changed:
                # only the computer moved
                if r is None:
                    if not send_only:
                        plan.append(("del_local", rel, None, None))
                elif not send_only:
                    plan.append(("pull", rel, r[0], r[1]))
                continue
            if l_changed and not r_changed:
                if l is None:
                    if not recv_only:
                        plan.append(("del_remote", rel, None, None))
                elif not recv_only:
                    plan.append(("push", rel, l[0], l[1]))
                continue
            # both sides moved
            if l is None and r is None:
                forget(self.state.files, rel)
                continue
            if l is None:
                if not send_only:
                    plan.append(("pull", rel, r[0], r[1]))
                continue
            if r is None:
                if not recv_only:
                    plan.append(("push", rel, l[0], l[1]))
                continue
            if same(l, r):
                self.state.files[rel] = l
                continue
            if send_only:
                plan.append(("push", rel, l[0], l[1]))
                continue
            if recv_only:
                plan.append(("pull", rel, r[0], r[1]))
                continue
            plan.append(("conflict", rel, r[0], r[1]))
        if len(plan) == 0:
            self.say(u"nothing to do")
        else:
            self.say(u"plan: %d operation(s)" % len(plan))
        return plan

    def plan_total(self, plan, local, remote):
        total = 0
        for op in plan:
            kind, rel = op[0], op[1]
            if kind == "push" and rel in local:
                total = total + local[rel][0]
            elif kind == "pull" and rel in remote:
                total = total + remote[rel][0]
            elif kind == "conflict" and rel in remote:
                total = total + remote[rel][0]
        self.total = total
        self.done = 0

    # ---- do it

    def execute(self, plan, local, remote):
        pulls = []
        pushes = []
        for op in plan:
            if op[0] == "pull" or op[0] == "conflict":
                pulls.append(op)
            elif op[0] == "push":
                pushes.append(op)
        # What the computer has first (so the folder fills up), then ours.
        for op in pulls:
            self.check_cancel()
            kind, rel, size, mtime = op
            try:
                if kind == "conflict":
                    crel = self.rename_conflict(rel)
                    if crel is not None:
                        st = os.stat(local_path(self.folder.local, crel))
                        self.state.files[crel] = (int(st.st_size), int(st.st_mtime))
                        pushes.append(("push", crel, int(st.st_size), int(st.st_mtime)))
                        self.stats.conflicts = self.stats.conflicts + 1
                        self.say(u"conflict: kept phone copy as %s" % crel)
                    self.pull(rel, size, mtime)
                else:
                    self.pull(rel, size, mtime)
            except Cancelled:
                raise
            except (SyncError, OSError, IOError, ValueError):
                self.fail(rel, u"receive")
        for op in plan:
            if op[0] != "del_local":
                continue
            self.check_cancel()
            rel = op[1]
            try:
                self.delete_local(rel)
                self.stats.deleted_local = self.stats.deleted_local + 1
            except Cancelled:
                raise
            except (SyncError, OSError, IOError):
                self.fail(rel, u"delete here")
        for op in pushes:
            self.check_cancel()
            kind, rel, size, mtime = op
            try:
                self.push(rel, size, mtime)
            except Cancelled:
                raise
            except (SyncError, OSError, IOError):
                self.fail(rel, u"send")
        for op in plan:
            if op[0] != "del_remote":
                continue
            self.check_cancel()
            rel = op[1]
            try:
                self.delete_remote(rel)
                self.stats.deleted_remote = self.stats.deleted_remote + 1
            except Cancelled:
                raise
            except (SyncError, OSError, IOError):
                self.fail(rel, u"delete there")

    def fail(self, rel, what):
        msg = err_text()
        self.say(u"failed to %s %s: %s" % (what, rel, msg))
        self.stats.errors.append((rel, msg))

    def rename_conflict(self, rel):
        root = self.folder.local
        src = local_path(root, rel)
        if not os.path.exists(src):
            return None
        stamp = time.strftime("%Y%m%d-%H%M%S")
        dev = self.device
        if len(dev) > 12:
            dev = dev[:12]
        stem, ext = split_ext(rel)
        name = stemming(stem) + u".sync-conflict-" + dev + u"-" + stamp + ext
        n = 2
        while os.path.exists(local_path(root, name)):
            name = stemming(stem) + u".sync-conflict-" + dev + u"-" + stamp + \
                u"-%d" % n + ext
            n = n + 1
        os.rename(src, local_path(root, name))
        return name

    # ---- file operations

    def pull(self, rel, size, mtime):
        root = self.folder.local
        target = local_path(root, rel)
        d = os.path.dirname(target)
        if d and not os.path.isdir(d):
            make_dirs(d)
        part = target + PART_SUFFIX
        meta = part + u".meta"
        offset = 0
        if os.path.exists(part):
            try:
                f = open(meta, "r")
                try:
                    want = f.read().strip().split(" ")
                finally:
                    f.close()
                if len(want) == 2 and int(want[0]) == int(size) and int(want[1]) == int(mtime):
                    offset = os.path.getsize(part)
                    if offset >= size:
                        offset = 0
            except (OSError, IOError, ValueError):
                offset = 0
        if offset == 0:
            try:
                if os.path.exists(part):
                    os.remove(part)
            except OSError:
                pass
            open(part, "wb").close()
            f = open(meta, "w")
            try:
                f.write("%d %d" % (size, mtime))
            finally:
                f.close()
            self.tick(rel, u"pull", 0, size)
        else:
            self.say(u"resuming %s at %s" % (rel, human_size(offset)))
            self.tick(rel, u"pull", offset, size)
        f = open(part, "ab")
        try:
            while offset < size:
                self.check_cancel()
                want = size - offset
                if want > self.chunk:
                    want = self.chunk
                self.conn.line(u"GET %s %d %d" % (enc(rel), offset, want))
                line = self.conn.readline()
                if line is None:
                    raise SyncError(u"connection lost")
                if not line.startswith("DATA "):
                    raise SyncError(_server_msg(line))
                n = int(line.split(" ")[1])
                if n <= 0:
                    raise SyncError(u"empty chunk")
                data = self.conn.read_exact(n)
                f.write(data)
                offset = offset + n
                self.add_done(n)
                self.tick(rel, u"pull", offset, size)
        finally:
            f.close()
        if offset != size:
            raise SyncError(u"got %d of %d bytes" % (offset, size))
        try:
            os.utime(part, (int(mtime), int(mtime)))
        except (OSError, AttributeError):
            pass
        replace_file(part, target)
        try:
            os.remove(meta)
        except OSError:
            pass
        st = os.stat(target)
        self.state.files[rel] = (int(st.st_size), int(st.st_mtime))
        self.stats.got = self.stats.got + 1
        self.stats.bytes_got = self.stats.bytes_got + size
        self.say(u"got %s (%s)" % (rel, human_size(size)))

    def push(self, rel, size, mtime):
        src = local_path(self.folder.local, rel)
        f = open(src, "rb")
        try:
            self.conn.line(u"PUT %s %d %d" % (enc(rel), size, mtime))
            line = self.conn.readline()
            if line is None:
                raise SyncError(u"connection lost")
            if not line.startswith("GO "):
                raise SyncError(_server_msg(line))
            bits = line.split(" ")
            offset = 0
            if len(bits) > 2:
                offset = int(bits[2])
            if offset > size:
                offset = 0
            f.seek(offset)
            sent = offset
            self.tick(rel, u"push", sent, size)
            while sent < size:
                self.check_cancel()
                want = size - sent
                if want > self.chunk:
                    want = self.chunk
                data = f.read(want)
                if not data:
                    raise SyncError(u"file got shorter while sending")
                self.conn.line(u"CHUNK %d" % len(data))
                self.conn.send(data)
                sent = sent + len(data)
                self.add_done(len(data))
                self.tick(rel, u"push", sent, size)
            self.conn.line(u"CHUNK 0")
            line = self.conn.readline()
            if line is None or not line.startswith("STORED"):
                raise SyncError(_server_msg(line))
        finally:
            f.close()
        try:
            st = os.stat(src)
        except OSError:
            st = None
        if st is not None:
            self.state.files[rel] = (int(st.st_size), int(st.st_mtime))
        else:
            self.state.files[rel] = (size, mtime)
        self.stats.sent = self.stats.sent + 1
        self.stats.bytes_sent = self.stats.bytes_sent + size
        self.say(u"sent %s (%s)" % (rel, human_size(size)))

    def delete_local(self, rel):
        target = local_path(self.folder.local, rel)
        if os.path.exists(target):
            trash_root = os.path.join(self.state_dir, "trash",
                                      _safe_name(self.folder.name))
            stamp = time.strftime("%Y%m%d-%H%M%S")
            dest = os.path.join(trash_root, stamp, rel.replace(u"/", os.sep))
            moved = 0
            try:
                make_dirs(os.path.dirname(dest))
                os.rename(target, dest)
                moved = 1
            except OSError:
                moved = 0
            if not moved:
                try:
                    os.remove(target)
                except OSError:
                    raise SyncError(u"cannot delete %s" % rel)
            prune_empty(os.path.dirname(target), self.folder.local)
            self.say(u"deleted here %s" % rel)
        forget(self.state.files, rel)

    def delete_remote(self, rel):
        self.conn.line(u"DEL %s" % enc(rel))
        line = self.conn.readline()
        if line is None:
            raise SyncError(u"connection lost")
        if not line.startswith("DELETED"):
            raise SyncError(_server_msg(line))
        forget(self.state.files, rel)
        self.say(u"deleted there %s" % rel)

    def commit(self):
        self.conn.line(u"COMMIT")
        line = self.conn.readline()
        if line is None or not line.startswith("OK "):
            self.say(u"commit: %s" % _server_msg(line))
        else:
            self.say(u"commit ok: %s" % line[3:])

    def close(self):
        if self.conn is not None:
            try:
                self.conn.line(u"BYE")
                self.conn.readline()
            except:
                pass
            self.conn.close()
            self.conn = None


# --------------------------------------------------------------------------
# small filesystem helpers


def forget(mapping, key):
    """dict.pop(key, None) for Python 2.2, which has no dict.pop."""
    try:
        del mapping[key]
    except KeyError:
        pass


def split_ext(rel):
    d = u""
    i = rel.rfind(u"/")
    name = rel
    if i >= 0:
        d = rel[:i + 1]
        name = rel[i + 1:]
    j = name.rfind(u".")
    if j <= 0:
        return d + name, u""
    return d + name[:j], name[j:]


def stemming(stem_with_dir):
    # split_ext() already removed the extension; nothing else to do
    return stem_with_dir


def make_dirs(path):
    if not path:
        return
    path = os.path.normpath(path)
    if os.path.isdir(path):
        return
    parent = os.path.dirname(path)
    if parent and parent != path:
        make_dirs(parent)
    try:
        os.mkdir(path)
    except OSError:
        if not os.path.isdir(path):
            raise


def replace_file(src, dest):
    """Rename src over dest, working on Symbian where rename does not replace."""
    try:
        os.rename(src, dest)
        return
    except OSError:
        pass
    try:
        os.remove(dest)
    except OSError:
        pass
    os.rename(src, dest)


def prune_empty(path, stop):
    try:
        stop = os.path.abspath(stop)
    except AttributeError:
        pass
    while path and os.path.abspath(path) != stop:
        try:
            os.rmdir(path)
        except OSError:
            return
        path = os.path.dirname(path)


def _safe_name(name):
    out = []
    for i in range(len(name)):
        c = name[i]
        if c.isalnum() or c in u"-_. ":
            out.append(c)
        else:
            out.append(u"_")
    return u"".join(out)


def _server_msg(line):
    if line is None:
        return u"connection lost"
    if line.startswith("ERR "):
        bits = line.split(" ", 2)
        if len(bits) == 3:
            return _friendly(bits[1], bits[2])
        if len(bits) == 2:
            return to_text(bits[1])
    return u"unexpected answer: %s" % line


def _friendly(code, msg):
    if code == "denied":
        return u"refused: %s" % msg
    if code == "nofolder":
        return u"the server has no folder with this name"
    if code == "busy":
        return u"the server is already syncing this folder"
    if code == "notfound":
        return u"file disappeared on the computer"
    if code == "badpath":
        return u"the server refused the path: %s" % msg
    return msg


# --------------------------------------------------------------------------
# finding the computer


def discover(port=DISCOVERY_PORT, timeout=2.0, extra_hosts=None):
    """Ask the LAN for RetroSync servers. Returns [(name, host, port), ...]."""
    found = []
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        try:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        except (AttributeError, socket.error):
            pass
        try:
            sock.settimeout(0.5)
        except (AttributeError, socket.error):
            pass
        targets = ["255.255.255.255", "127.0.0.1"]
        if extra_hosts:
            for h in extra_hosts:
                targets.append(h)
        msg = to_bytes(PROTO + " DISCOVER\n")
        for host in targets:
            try:
                sock.sendto(msg, (host, port))
            except socket.error:
                pass
        end = time.time() + float(timeout)
        while time.time() < end:
            try:
                data, addr = sock.recvfrom(512)
            except socket.error:
                continue
            text = to_text(data).strip()
            bits = text.split(" ")
            if len(bits) >= 3 and bits[0] == PROTO:
                host = addr[0]
                try:
                    sport = int(bits[2])
                except ValueError:
                    sport = DEFAULT_PORT
                entry = (dec(bits[1]), host, sport)
                dup = 0
                for e in found:
                    if e[1] == entry[1] and e[2] == entry[2]:
                        dup = 1
                if not dup:
                    found.append(entry)
    finally:
        try:
            sock.close()
        except:
            pass
    return found


def probe(host, port, key, device, folder_name, timeout=10):
    """Log in without syncing. Returns the server's name, raises SyncError."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        sock.connect((to_text(host), int(port)))
        conn = Conn(sock, timeout)
        conn.line(u"%s %s %s %s" % (PROTO, enc(folder_name), device, key))
        line = conn.readline()
        if line is None:
            raise SyncError(u"no answer")
        if not line.startswith("OK "):
            raise SyncError(_server_msg(line))
        bits = line.split(" ")
        name = to_text(host)
        if len(bits) > 3:
            name = u" ".join(bits[3:])
        try:
            conn.line(u"BYE")
        except:
            pass
        conn.close()
        return name
    finally:
        try:
            sock.close()
        except:
            pass


# --------------------------------------------------------------------------
# the app's settings file

CONFIG_NAME = u"config.txt"
CONFIG_DIRS = (u"E:\\RetroSync", u"C:\\Data\\RetroSync", u"C:\\RetroSync")


def config_path():
    """Where the app keeps config.txt: memory card if there is one."""
    for d in CONFIG_DIRS:
        if os.path.isdir(d):
            return os.path.join(d, CONFIG_NAME)
    d = CONFIG_DIRS[0]
    try:
        make_dirs(d)
    except (OSError, IOError):
        d = CONFIG_DIRS[1]
        try:
            make_dirs(d)
        except (OSError, IOError):
            d = u"C:\\"
    return os.path.join(d, CONFIG_NAME)


class Config(object):
    def __init__(self, path=None):
        self.path = to_text(path or config_path())
        self.server = u""
        self.port = DEFAULT_PORT
        self.device = u""
        self.name = u"phone"
        self.key = u""
        self.auto_sync = 1
        self.interval = 0
        self.chunk = CHUNK
        self.folders = []

    def state_dir(self):
        return os.path.join(os.path.dirname(self.path), u"data")

    def load(self):
        try:
            f = open(self.path, "r")
        except (IOError, OSError):
            return self
        current = None
        try:
            for line in f:
                line = to_text(line).strip()
                if not line or line.startswith(u"#"):
                    continue
                if line.startswith(u"[") and line.endswith(u"]"):
                    head = line[1:-1]
                    current = None
                    if head.startswith(u"folder:"):
                        current = Folder(head[7:], u"", u"twoway")
                        self.folders.append(current)
                    continue
                i = line.find(u"=")
                if i < 0:
                    continue
                k = line[:i].strip()
                v = line[i + 1:].strip()
                if current is None:
                    self.set(k, v)
                elif k == u"local":
                    current.local = v
                elif k == u"mode":
                    current.mode = v
                elif k == u"ignores":
                    parts = v.split(u",")
                    ign = []
                    for p in parts:
                        p = p.strip()
                        if p:
                            ign.append(p)
                    current.ignores = ign
        finally:
            f.close()
        keep = []
        for fol in self.folders:
            if fol.local:
                keep.append(fol)
        self.folders = keep
        if not self.device:
            self.device = self.make_device()
        return self

    def set(self, k, v):
        if k == u"server":
            self.server = v
        elif k == u"port":
            try:
                self.port = int(v)
            except ValueError:
                pass
        elif k == u"key":
            self.key = v
        elif k == u"device":
            self.device = v
        elif k == u"name":
            self.name = v
        elif k == u"auto_sync":
            if v in (u"0", u"no", u"off"):
                self.auto_sync = 0
            else:
                self.auto_sync = 1
        elif k == u"interval":
            try:
                self.interval = int(v)
            except ValueError:
                pass
        elif k == u"chunk":
            try:
                self.chunk = int(v)
            except ValueError:
                pass

    def make_device(self):
        import random
        base = self.name or u"phone"
        out = []
        for i in range(len(base)):
            c = base[i].lower()
            if c.isalnum() or c == u"-":
                out.append(c)
            elif c == u" ":
                out.append(u"-")
        base = u"".join(out) or u"phone"
        return u"%s-%04x%04x" % (base, random.randint(0, 65535),
                                  random.randint(0, 65535))

    def save(self):
        d = os.path.dirname(self.path)
        if d and not os.path.isdir(d):
            make_dirs(d)
        tmp = self.path + u".tmp"
        f = open(tmp, "w")
        try:
            f.write(u"# RetroSync settings. Written by the app, safe to edit.\n")
            f.write(u"server = %s\n" % self.server)
            f.write(u"port = %d\n" % self.port)
            f.write(u"device = %s\n" % self.device)
            f.write(u"name = %s\n" % self.name)
            f.write(u"key = %s\n" % self.key)
            f.write(u"auto_sync = %d\n" % self.auto_sync)
            f.write(u"interval = %d\n" % self.interval)
            f.write(u"chunk = %d\n" % self.chunk)
            for fol in self.folders:
                f.write(u"\n[folder:%s]\n" % fol.name)
                f.write(u"local = %s\n" % fol.local)
                f.write(u"mode = %s\n" % fol.mode)
                f.write(u"ignores = %s\n" % u", ".join(fol.ignores))
        finally:
            f.close()
        replace_file(tmp, self.path)

    def folder(self, name):
        for fol in self.folders:
            if fol.name == name:
                return fol
        return None

    def add_folder(self, fol):
        self.folders.append(fol)

    def remove_folder(self, name):
        keep = []
        for fol in self.folders:
            if fol.name != name:
                keep.append(fol)
        self.folders = keep
