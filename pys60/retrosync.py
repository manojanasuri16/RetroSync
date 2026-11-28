# RetroSync for Python for S60 (PyS60 1.4.5, Python 2.2).
# Keeps folders on the phone in sync with folders on a computer running
# retrosyncd (<- ../pc/retrosyncd.py), over Wi-Fi.
#
# Written for Python 2.2: no enumerate/sorted/sets/generators, no conditional
# expressions, no "with", no "except X as e". Everything checks with
# tools/check_py22.py before packaging.

import sys
import appuifw
import e32

# ---- startup diagnostics: a log file and an on-screen error, so a crash
# never just closes the app silently.
_LOGFILE = None
for _d in ["E:\\", "C:\\Data\\", "C:\\"]:
    try:
        _name = _d + "retrosync_log.txt"
        _mode = "a"
        try:
            import os as _os
            if _os.path.getsize(_name) > 60000:
                _mode = "w"
        except:
            pass
        _f = open(_name, _mode)
        _LOGFILE = _f
        break
    except:
        pass


def log(msg):
    if _LOGFILE is not None:
        try:
            try:
                import time as _t
                msg = _t.strftime("%H:%M:%S ") + msg
            except:
                pass
            _LOGFILE.write(msg + "\n")
            _LOGFILE.flush()
        except:
            pass


def err_text():
    try:
        import traceback
        e = sys.exc_info()[1]
        return u"%s: %s" % (e.__class__.__name__, e)
    except:
        return u"error"


def show_crash(where):
    try:
        import traceback
        text = "".join(traceback.format_exception(sys.exc_info()[0], sys.exc_info()[1],
                                                  sys.exc_info()[2]))
    except:
        text = str(sys.exc_info()[1])
    log("CRASH in " + where + ":\n" + text)
    try:
        appuifw.note(unicode("RetroSync error (" + where + "): " + str(sys.exc_info()[1]),
                             "latin-1"), "error")
        appuifw.query(u"Error details (also in retrosync_log.txt)", "text",
                      unicode(text, "latin-1"))
    except:
        pass


log("")
log("========== RetroSync started, python " + sys.version.split(" ")[0])
try:
    import os
    import time
    import thread
    import rssync
    log("imports ok")
except:
    show_crash("imports")
    raise

VERSION = u"1.0.0"
UID = "e7a3d5c2"

BLUE = 0x146EDC
LIGHT = 0xEEF3FA
TEXT = 0x202020
GREY = 0x7A8CA5
WHITE = 0xFFFFFF
GREEN = 0x1E9E4A
RED = 0xD03030


def to_u(s):
    if isinstance(s, unicode):
        return s
    try:
        return unicode(s, "utf-8")
    except:
        try:
            return unicode(s, "latin-1")
        except:
            return u"?"


def clip(s, n):
    s = to_u(s)
    if n < 3:
        n = 3
    if len(s) <= n:
        return s
    return s[:n - 2] + u".."


def wrap_text(s, n):
    s = to_u(s)
    n = int(n)
    if n < 4:
        n = 4
    lines = []
    for para in s.split(u"\n"):
        words = para.split(u" ")
        line = u""
        for w in words:
            while len(w) > n:
                if line:
                    lines.append(line)
                    line = u""
                lines.append(w[:n])
                w = w[n:]
            if not line:
                line = w
            elif len(line) + 1 + len(w) <= n:
                line = line + u" " + w
            else:
                lines.append(line)
                line = w
        lines.append(line)
    return lines


def human_size(n):
    return rssync.human_size(n)


def human_duration(n):
    return rssync.human_duration(n)


def mode_name(mode):
    if mode == "sendonly":
        return u"phone to computer"
    if mode == "receiveonly":
        return u"computer to phone"
    return u"two-way"


# --------------------------------------------------------------------------
# progress screen


class SyncView(object):
    def __init__(self, app):
        self.app = app
        self.canvas = None
        self.shown = 0
        self.state = "running"
        self.title = u"Sync"
        self.name = u""
        self.direction = u""
        self.file_done = 0
        self.file_total = 0
        self.done = 0
        self.total = 0
        self.samples = []
        self.tickcount = 0
        self.result = u""
        self.ok = 1
        self.timer = None
        self.last_draw = 0
        self.started = time.time()

    def show(self, title):
        self.title = to_u(title)
        self.state = "running"
        self.name = u"Connecting..."
        self.result = u""
        self.done = 0
        self.total = 0
        self.started = time.time()
        self.samples = [(time.time(), 0)]
        a = appuifw.app
        try:
            a.set_tabs([], None)
        except:
            pass
        self.canvas = appuifw.Canvas(redraw_callback=self.redraw)
        a.body = self.canvas
        a.title = u"RetroSync"
        a.exit_key_handler = self.cancel
        self.shown = 1
        self.set_menu()
        self.start_timer()
        self.draw_now()

    def set_menu(self):
        if self.state == "running":
            appuifw.app.menu = [(u"Stop", self.cancel),
                                (u"Hide (keep syncing)", self.hide)]
        else:
            appuifw.app.menu = [(u"OK", self.close)]

    def start_timer(self):
        if self.timer is not None:
            return
        try:
            self.timer = e32.Ao_timer()
            self.timer.after(0.4, self.tick)
        except:
            self.timer = None

    def tick(self):
        self.tickcount = self.tickcount + 1
        if self.state == "done":
            self.stop_timer()
            self.draw_now()
            try:
                t = e32.Ao_timer()
                t.after(30, self.auto_close)
            except:
                pass
            return
        self.draw_now()
        self.start_timer()

    def stop_timer(self):
        if self.timer is not None:
            try:
                self.timer.cancel()
            except:
                pass
            self.timer = None

    def progress(self, rel, direction, file_done, file_total, done, total):
        # called from the worker thread: only sets fields
        now = time.time()
        if rel:
            self.name = to_u(rel)
        self.direction = direction
        self.file_done = file_done
        self.file_total = file_total
        if total:
            self.total = total
        self.done = done
        self.samples.append((now, done))
        while len(self.samples) > 2 and now - self.samples[0][0] > 4:
            del self.samples[0]

    def finish(self, message, ok):
        self.result = to_u(message)
        self.ok = ok
        self.state = "done"
        self.set_menu()

    def hide(self):
        self.stop_timer()
        if not self.shown:
            return
        self.shown = 0
        self.canvas = None
        self.app.restore_main()

    def close(self):
        self.stop_timer()
        if self.state != "done":
            self.cancel()
            return
        if self.shown:
            self.shown = 0
            self.canvas = None
        self.app.restore_main()

    def auto_close(self):
        if self.state == "done" and self.shown:
            self.close()

    def cancel(self):
        if self.state == "running":
            self.app.want_cancel = 1
            self.name = u"Stopping..."
            self.draw_now()
        else:
            self.close()

    # ---- drawing

    def rate(self):
        if len(self.samples) < 2:
            return 0
        t0, b0 = self.samples[0]
        t1, b1 = self.samples[-1]
        if t1 - t0 < 0.4 or b1 <= b0:
            return 0
        return (b1 - b0) / (t1 - t0)

    def speed_text(self):
        r = self.rate()
        if r <= 0:
            return u""
        s = human_size(r) + u"/s"
        if self.total and self.done < self.total:
            s = s + u"  " + human_duration((self.total - self.done) / r) + u" left"
        return s

    def draw_now(self):
        self.last_draw = time.time()
        self.redraw(None)

    def redraw(self, rect):
        c = self.canvas
        if c is None or not self.shown:
            return
        try:
            self.draw(c)
        except:
            log("view draw: " + err_text())

    def size(self):
        try:
            return self.canvas.size
        except:
            return (240, 234)

    def draw(self, c):
        w, h = self.size()
        cols = (w - 16) / 6
        c.clear(WHITE)
        c.rectangle((0, 0, w, 34), fill=BLUE)
        c.text((8, 23), clip(u"RetroSync: " + self.title, (w - 16) / 7), fill=WHITE,
               font="title")
        if self.state == "done":
            self.draw_result(c, w, h, cols)
            return
        y = 52
        if self.direction == u"push":
            dirline = u"Sending"
        elif self.direction == u"pull":
            dirline = u"Receiving"
        else:
            dirline = u"Connecting"
        c.text((8, y), clip(dirline + u": " + self.name, cols), fill=TEXT, font="dense")
        y = y + 18
        bx1 = 8
        bx2 = w - 8
        by1 = y
        by2 = y + 22
        c.rectangle((bx1, by1, bx2, by2), outline=BLUE, fill=LIGHT)
        if self.total:
            pct = int(self.done * 100 / self.total)
            if pct > 100:
                pct = 100
            fw = int((bx2 - bx1 - 4) * pct / 100)
            if fw > 0:
                c.rectangle((bx1 + 2, by1 + 2, bx1 + 2 + fw, by2 - 2), fill=BLUE)
            col = TEXT
            if pct >= 50:
                col = WHITE
            c.text(((bx1 + bx2) / 2 - 10, by2 - 6), u"%d%%" % pct, fill=col, font="dense")
        else:
            sw = (bx2 - bx1) / 4
            pos = (bx2 - bx1 - sw - 4)
            sx = bx1 + 2 + (pos * (self.tickcount % 8)) / 7
            c.rectangle((sx, by1 + 2, sx + sw, by2 - 2), fill=BLUE)
        y = by2 + 18
        if self.total:
            c.text((8, y), human_size(self.done) + u" of " + human_size(self.total),
                   fill=TEXT, font="dense")
        elif self.file_total:
            c.text((8, y), human_size(self.file_done) + u" of " +
                   human_size(self.file_total), fill=TEXT, font="dense")
        else:
            c.text((8, y), u"Checking what is new...", fill=GREY, font="dense")
        y = y + 16
        sp = self.speed_text()
        if sp:
            c.text((8, y), clip(sp, cols), fill=TEXT, font="dense")
        c.rectangle((0, h - 18, w, h), fill=LIGHT)
        c.text((6, h - 5), u"Options: Stop   keep syncing", fill=GREY, font="dense")

    def draw_result(self, c, w, h, cols):
        cx = w / 2
        cy = 66
        if self.ok:
            c.ellipse((cx - 22, cy - 22, cx + 22, cy + 22), fill=GREEN)
            c.line([(cx - 11, cy), (cx - 3, cy + 9), (cx + 12, cy - 9)],
                   outline=WHITE, width=5)
        else:
            c.ellipse((cx - 22, cy - 22, cx + 22, cy + 22), fill=RED)
            c.line([(cx - 9, cy - 9), (cx + 9, cy + 9)], outline=WHITE, width=5)
            c.line([(cx - 9, cy + 9), (cx + 9, cy - 9)], outline=WHITE, width=5)
        y = cy + 38
        for line in wrap_text(self.result, cols)[:7]:
            c.text((8, y), line, fill=TEXT, font="dense")
            y = y + 15
        c.rectangle((0, h - 18, w, h), fill=LIGHT)
        c.text((6, h - 5), u"Centre: OK", fill=GREY, font="dense")


# --------------------------------------------------------------------------
# the app


class App(object):
    def __init__(self):
        self.cfg = None
        self.lb = None
        self.view = None
        self.want_cancel = 0
        self.busy = 0
        self.worker_done = 0
        self.worker_result = None
        self.last = {}
        self.timer = None
        self.pending = []
        try:
            self.cfg = rssync.Config().load()
            log("config " + self.cfg.path + " device " + self.cfg.device)
        except:
            show_crash("config")
            self.cfg = rssync.Config()
        self.build()

    # ---- main list

    def build(self):
        a = appuifw.app
        a.screen = "normal"
        a.title = u"RetroSync"
        self.lb = appuifw.Listbox(self.items(), self.select)
        a.body = self.lb
        a.exit_key_handler = self.quit
        self.menu()
        log("main screen ready, %d folder(s)" % len(self.cfg.folders))

    def items(self):
        rows = []
        for fol in self.cfg.folders:
            sub = self.last.get(fol.name)
            if sub:
                rows.append((fol.name, to_u(sub)))
            else:
                rows.append((fol.name, mode_name(fol.mode) + u"  " + clip(fol.local, 24)))
        if not rows:
            rows.append((u"No folders yet", u"Press Options > Add folder"))
        return rows

    def refresh(self):
        if self.lb is None:
            return
        cur = 0
        try:
            cur = self.lb.current()
        except:
            pass
        items = self.items()
        if cur >= len(items):
            cur = 0
        try:
            self.lb.set_list(items, cur)
        except:
            log("set_list: " + err_text())

    def menu(self):
        appuifw.app.menu = [
            (u"Sync now", self.sync_all),
            (u"Add folder", self.add_folder),
            (u"Remove folder", self.remove_folder),
            (u"Servers", self.servers),
            (u"Settings", self.settings),
            (u"Log", self.show_log),
            (u"About", self.about),
        ]

    def restore_main(self):
        self.view = None
        appuifw.app.body = self.lb
        appuifw.app.title = u"RetroSync"
        appuifw.app.exit_key_handler = self.quit
        self.menu()
        self.refresh()

    def quit(self):
        try:
            if self.view is not None and self.view.state == "running":
                self.want_cancel = 1
        except:
            pass
        try:
            self.cfg.save()
        except:
            log("quit save: " + err_text())
        log("exit")
        try:
            appuifw.app.set_exit()
        except:
            pass

    def select(self):
        try:
            i = self.lb.current()
        except:
            return
        if not self.cfg.folders:
            self.add_folder()
            return
        if 0 <= i < len(self.cfg.folders):
            self.start_sync([self.cfg.folders[i]])

    # ---- folders

    def add_folder(self):
        name = appuifw.query(u"Folder name on the computer", "text")
        if not name:
            return
        name = to_u(name).strip()
        if self.cfg.folder(name) is not None:
            appuifw.note(u"There is already a folder called " + name, "info")
            return
        default = u"E:\\RetroSync\\" + name
        path = appuifw.query(u"Folder on this phone", "text", default)
        if path is None:
            return
        path = to_u(path).strip()
        if not path:
            return
        i = appuifw.popup_menu([u"Two-way (both sides change)",
                                u"Phone to computer only",
                                u"Computer to phone only"],
                               u"Sync direction")
        mode = "twoway"
        if i == 1:
            mode = "sendonly"
        elif i == 2:
            mode = "receiveonly"
        try:
            rssync.make_dirs(path)
        except:
            appuifw.note(u"Could not create " + path, "error")
            log("mkdir " + path + ": " + err_text())
            return
        self.cfg.add_folder(rssync.Folder(name, path, mode))
        self.save_cfg()
        self.refresh()
        appuifw.note(u"Added " + name + u". Add the same folder name on the computer "
                     u"(retrosyncd.conf) and sync.", "info")

    def remove_folder(self):
        fol = self.choose_folder(u"Remove which folder?")
        if fol is None:
            return
        if appuifw.query(u"Remove " + fol.name + u" from RetroSync? (the files stay "
                         u"on the phone)", "query") != 0:
            return
        self.cfg.remove_folder(fol.name)
        self.save_cfg()
        self.refresh()

    def choose_folder(self, title):
        labels = []
        for fol in self.cfg.folders:
            labels.append(fol.name)
        if not labels:
            appuifw.note(u"No folders yet: Options > Add folder", "info")
            return None
        i = appuifw.popup_menu(labels, title)
        if i is None:
            return None
        if i < 0 or i >= len(self.cfg.folders):
            return None
        return self.cfg.folders[i]

    def save_cfg(self):
        try:
            self.cfg.save()
        except:
            log("save config: " + err_text())
            appuifw.note(u"Could not save settings: " + err_text(), "error")

    # ---- servers and settings

    def servers(self):
        while 1:
            who = self.cfg.server
            if not who:
                who = u"not set"
            keystate = u"not set"
            if self.cfg.key:
                keystate = u"set"
            labels = [u"Address: " + who,
                      u"Port: %d" % self.cfg.port,
                      u"Key: " + keystate,
                      u"Phone name: " + self.cfg.name,
                      u"Find the computer on Wi-Fi",
                      u"Test connection"]
            i = appuifw.popup_menu(labels, u"Servers")
            if i is None:
                return
            if i == 0:
                v = appuifw.query(u"Computer address (IP or name)", "text",
                                  self.cfg.server or u"192.168.1.2")
                if v is not None:
                    self.cfg.server = to_u(v).strip()
                    self.save_cfg()
            elif i == 1:
                v = appuifw.query(u"Port", "number", self.cfg.port)
                if v:
                    self.cfg.port = int(v)
                    self.save_cfg()
            elif i == 2:
                v = appuifw.query(u"Key from retrosyncd.py key", "text", self.cfg.key)
                if v is not None:
                    self.cfg.key = to_u(v).strip().lower()
                    self.save_cfg()
            elif i == 3:
                v = appuifw.query(u"This phone's name", "text", self.cfg.name)
                if v:
                    self.cfg.name = to_u(v).strip()
                    self.save_cfg()
            elif i == 4:
                self.find_server()
            elif i == 5:
                self.test_server()

    def find_server(self):
        appuifw.note(u"Looking for RetroSync on the Wi-Fi network...", "info")
        result = []

        def work():
            try:
                found = rssync.discover(timeout=4.0)
            except:
                log("discover: " + err_text())
                found = []
            for f in found:
                result.append(f)
            self.pending = result

        thread.start_new_thread(work, ())
        waited = 0
        while waited < 12 and not result:
            e32.ao_sleep(0.5)
            waited = waited + 1
        if not result:
            appuifw.note(u"No computer found. Check that retrosyncd is running, that "
                         u"both are on the same Wi-Fi, and type the address by hand "
                         u"if needed.", "error")
            return
        labels = []
        for f in result:
            labels.append(to_u(f[0]) + u" (" + to_u(f[1]) + u")")
        i = appuifw.popup_menu(labels, u"Use which computer?")
        if i is None:
            return
        self.cfg.server = to_u(result[i][1])
        self.cfg.port = int(result[i][2])
        self.save_cfg()
        appuifw.note(u"Using " + to_u(result[i][0]), "info")

    def test_server(self):
        if not self.cfg.server:
            appuifw.note(u"Set the computer address first", "info")
            return
        if not self.cfg.folders:
            appuifw.note(u"Add a folder first", "info")
            return
        if not self.cfg.key:
            appuifw.note(u"Set the key from retrosyncd.py key", "info")
            return
        fol = self.cfg.folders[0]
        try:
            name = rssync.probe(self.cfg.server, self.cfg.port, self.cfg.key,
                                self.cfg.device, fol.name)
            appuifw.note(u"Connected to " + to_u(name) + u" as " + fol.name, "info")
        except:
            log("probe: " + err_text())
            appuifw.note(u"Could not connect: " + err_text(), "error")

    def settings(self):
        while 1:
            auto = u"off"
            if self.cfg.auto_sync:
                auto = u"on"
            every = u"off"
            if self.cfg.interval:
                every = u"%d min" % self.cfg.interval
            labels = [u"Auto sync when opened: " + auto,
                      u"Auto sync every: " + every,
                      u"Chunk size: %s" % human_size(self.cfg.chunk),
                      u"Forget sync history",
                      u"About"]
            i = appuifw.popup_menu(labels, u"Settings")
            if i is None:
                return
            if i == 0:
                self.cfg.auto_sync = 1 - self.cfg.auto_sync
                self.save_cfg()
            elif i == 1:
                v = appuifw.query(u"Sync every this many minutes (0 = off)", "number",
                                  self.cfg.interval or 0)
                if v is not None:
                    self.cfg.interval = int(v)
                    self.save_cfg()
                    self.arm_timer()
            elif i == 2:
                j = appuifw.popup_menu([u"16 KB", u"32 KB", u"64 KB"], u"Chunk size")
                if j == 0:
                    self.cfg.chunk = 16384
                elif j == 1:
                    self.cfg.chunk = 32768
                elif j == 2:
                    self.cfg.chunk = 65536
                if j is not None:
                    self.save_cfg()
            elif i == 3:
                if appuifw.query(u"Forget what was synced? The next sync compares "
                                 u"every file again. Nothing is deleted.", "query") == 0:
                    self.forget_history()
            elif i == 4:
                self.about()

    def forget_history(self):
        d = os.path.join(self.cfg.state_dir(), "state")
        n = 0
        try:
            names = os.listdir(d)
        except:
            names = []
        for name in names:
            try:
                os.remove(os.path.join(d, name))
                n = n + 1
            except:
                pass
        self.last = {}
        self.refresh()
        appuifw.note(u"Forgot %d folder(s). Next sync compares everything." % n, "info")

    def about(self):
        appuifw.note(u"RetroSync " + VERSION + u"\nKeeps phone folders in sync with a "
                     u"computer running retrosyncd, over Wi-Fi.\n\nS60 3rd Edition "
                     u"(N79, N82, N95, E71, 6120...).", "info")

    def show_log(self):
        text = u""
        try:
            f = open("E:\\retrosync_log.txt", "r")
            try:
                text = to_u(f.read())
            finally:
                f.close()
        except:
            try:
                f = open("C:\\Data\\retrosync_log.txt", "r")
                try:
                    text = to_u(f.read())
                finally:
                    f.close()
            except:
                text = u"(no log)"
        if len(text) > 3000:
            text = text[-3000:]
        old = appuifw.app.body
        box = appuifw.Text()
        box.set(text)
        appuifw.app.body = box
        appuifw.app.menu = [(u"Back", lambda: self.back_to(old, box))]
        appuifw.app.exit_key_handler = lambda: self.back_to(old, box)

    def back_to(self, old, box):
        appuifw.app.body = old
        self.menu()
        appuifw.app.exit_key_handler = self.quit

    # ---- syncing

    def sync_all(self):
        if not self.cfg.folders:
            appuifw.note(u"No folders yet: Options > Add folder", "info")
            return
        self.start_sync(self.cfg.folders)

    def start_sync(self, folders):
        if self.busy:
            appuifw.note(u"Already syncing", "info")
            return
        if not self.cfg.server:
            appuifw.note(u"Set the computer address in Servers first", "info")
            self.servers()
            return
        if not self.cfg.key:
            appuifw.note(u"Set the key from retrosyncd.py key (Servers)", "info")
            self.servers()
            return
        self.want_cancel = 0
        self.busy = 1
        self.worker_done = 0
        self.worker_result = None
        self.view = SyncView(self)
        what = u"%d folders" % len(folders)
        if len(folders) == 1:
            what = folders[0].name
        self.view.show(what)
        thread.start_new_thread(self.work, (folders,))
        self.poll()

    def is_cancelled(self):
        return self.want_cancel

    def work(self, folders):
        results = []
        ok = 1
        for fol in folders:
            if self.want_cancel:
                break
            log("sync " + fol.name + " -> " + self.cfg.server)
            s = rssync.Session(self.cfg.server, self.cfg.port, self.cfg.key,
                               self.cfg.device, fol, self.cfg.state_dir(),
                               log=log, progress=self.on_progress,
                               cancelled=self.is_cancelled, chunk=self.cfg.chunk)
            try:
                stats = s.run()
                results.append((fol.name, stats.summary(), len(stats.errors) == 0))
                if len(stats.errors) == 0:
                    log("sync %s ok: %s" % (fol.name, stats.summary()))
                else:
                    log("sync %s with errors: %s" % (fol.name, stats.summary()))
                    for e in stats.errors[:5]:
                        log("  " + e[0] + ": " + e[1])
                    ok = 0
            except rssync.Cancelled:
                log("sync " + fol.name + " cancelled")
                results.append((fol.name, u"Stopped", 0))
                ok = 0
                break
            except:
                log("sync " + fol.name + " failed: " + err_text())
                results.append((fol.name, u"Failed: " + err_text(), 0))
                ok = 0
        self.worker_result = (results, ok)
        self.worker_done = 1

    def on_progress(self, rel, direction, fdone, ftotal, done, total):
        if self.view is not None:
            self.view.progress(rel, direction, fdone, ftotal, done, total)

    def poll(self):
        if not self.worker_done:
            try:
                self.timer = e32.Ao_timer()
                self.timer.after(0.5, self.poll)
            except:
                pass
            return
        results, ok = self.worker_result
        msg = u""
        for r in results:
            if msg:
                msg = msg + u"\n"
            if len(results) > 1:
                msg = msg + r[0] + u": "
            msg = msg + to_u(r[1])
        if not results:
            msg = u"Nothing to do"
        self.busy = 0
        for r in results:
            self.last[r[0]] = to_u(r[1])
        if self.view is not None:
            self.view.finish(msg, ok)
        else:
            self.refresh()
            kind = "error"
            if ok:
                kind = "info"
            appuifw.note(msg, kind)
        self.refresh()
        self.arm_timer()

    # ---- timers

    def arm_timer(self):
        try:
            if self.timer is not None:
                self.timer.cancel()
        except:
            pass
        self.timer = None
        if not self.cfg.interval:
            return
        try:
            self.timer = e32.Ao_timer()
            self.timer.after(self.cfg.interval * 60, self.auto_tick)
        except:
            self.timer = None

    def auto_tick(self):
        self.timer = None
        if self.busy or self.view is not None:
            self.arm_timer()
            return
        if self.cfg.server and self.cfg.folders:
            log("auto sync")
            self.start_sync(self.cfg.folders)


def main():
    try:
        app = App()
    except:
        show_crash("main")
        return
    try:
        app.arm_timer()
        if app.cfg.auto_sync and app.cfg.server and app.cfg.key and app.cfg.folders:
            e32.Ao_timer().after(2, app.sync_all)
    except:
        log("auto start: " + err_text())
    try:
        e32.Ao_lock().wait()
    except:
        pass


main()
