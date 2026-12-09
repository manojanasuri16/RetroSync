# RetroSync Native (C++ for S60 3rd Edition)

A native Symbian C++ (Avkon) build of the RetroSync phone app, next to the
Python one in `../pys60/`. Same job, same server (`../pc/retrosyncd.py`, or the
Android server), same RS/1 protocol (`../protocol/PROTOCOL.md`). It needs no
Python for S60 runtime, starts at once, and keeps the screen responsive while
it syncs.

Targets: Nokia N82 (S60 3rd FP1, Symbian 9.2), N79 (S60 3rd FP2, Symbian 9.3)
and the Nokia 808 PureView (Belle, 360x640 touch). One SIS: it is linked
against the FP1 SDK (the shipped binary) and also built against the FP2 SDK
as a check. Keypad and softkeys on N79/N82, touch on the 808. It can be
installed next to the Python RetroSync: different UID, different exe and
resource names, its own sync history.

**Nokia 808: UNTESTED on hardware.** It compiles and links, and the engine
is tested on the PC, but no 808 has run it. In particular the progress ring's
arc direction (it is drawn with `DrawPie`, whose direction was worked out
from the documentation) has not been seen on a real screen and may run the
wrong way. The Python app (`../pys60/`) has no 808 work.

**1.0.7 touch UI (not seen on a phone):** dark theme, drawn by hand.
- Home: status card, or a progress ring ("folder N of M", or percent for one
  folder) while syncing; folder tiles (state stripe, direction, last
  result); "+ Add folder"; a bottom Sync all now / Stop button.
- First run: a 3-step wizard (scan QR, choose folders, first sync).
- Folder page (tap a tile): status, Two-way / Backup / To phone segmented
  control, fields, switches, Remove / Sync this folder.
- "Computer and pairing" is one page, with the timed-sync settings.
- The Android-delete question is a card with "Delete N files" / "Keep them".
- Tap / drag: a tap highlights, a tap on the highlighted card, tile or row
  does what OK does (card and buttons act on one tap), a drag scrolls (pages
  and home). Keys still work: arrows move, OK acts. Menus, lists and
  softkeys are Avkon's own.
- "Add common folders" (and the first-run wizard) also offers the 808's
  `F:\` (memory card) media folders (`F:\Images`, `F:\Videos`, `F:\Music`,
  `F:\Sounds`) and `E:\DCIM` / `F:\DCIM`, only where they exist.

| | Python RetroSync | RetroSync Native |
|---|---|---|
| Package | `pys60/dist/RetroSync.sis` | `native-app/dist/RetroSync.sis` |
| UID / SID | `0xE7A3D5CA` | `0xE7A3D5CC` |
| Menu name | RetroSync | RetroSync (short caption "RetroSync N") |
| Settings | `E:\RetroSync\config.txt` | the same file (shared) |
| Sync history, trash | `E:\RetroSync\data\` | `E:\RetroSync\native-data\` |
| Log | `E:\retrosync_log.txt` | the same file, lines marked `N` |

(`C:\Data\RetroSync\` is used instead of `E:\RetroSync\` when there is no
memory card, as in the Python app.)

## Layout

```
engine/        portable C++ sync engine: no STL, no libc, builds with g++ and GCCE 3.4
  rs_core.*      strings, arrays, sorted file map, enc()/dec(), glob, sizes
  rs_engine.*    RS/1 client: scan, three-way plan, pull/push with resume, trash,
                 conflicts, discovery, probe (a port of pys60/rssync.py)
  rs_config.*    config.txt, same format as rssync.Config
  rs_folders.*   choosing phone folders: path checks (drive roots, system
                 folders, duplicates, nesting), automatic server folder
                 names, the "Add common folders" presets
  rs_platform.h  the thin OS layer the engine talks to (files, sockets, time, log)
  qr_scan.*      Scan QR to pair: QR decoding of a luminance frame, camera
                 bitmap -> luminance, the pairing payload parser
  qr_glue.*      a tiny C interface around quirc
  qr_libc/, qr_libc.cpp
                 the few C library calls quirc makes (User::Alloc / Mem:: on
                 the phone), so no Open C or estlib is needed
third_party/quirc/  the QR decoder (ISC licence, pinned commit, one patch;
                 see THIRD-PARTY.md)
pc/            POSIX platform + rssync_cli, to run the engine on a PC;
               rsqr_cli for the QR tests
tests/         test_native.py (tests/test_sync.py against the C++ engine),
               test_mirror.py (deleted on Android -> phone trash),
               test_folders.py, test_qr.py + qr/ (QR fixtures), run.sh
symbian/       the Avkon app
  group/         bld.inf, retrosync_native.mmp
  data/          .rss (menus, softkeys, setting pages, queries), _reg.rss
  inc/, src/     app/document/app UI, rsdashboard (the hand-drawn home),
                 rspage (the hand-drawn folder and pairing pages),
                 rscard (the card dialog with verb buttons), rssettings
                 (the setting lists that hold the values behind the pages),
                 worker thread,
                 Symbian platform (RFs/RFile/RSocket/RConnection/RHostResolver),
                 rsqrscan (camera viewfinder + decoder thread),
                 rsbrowser (the phone folder browser)
  gfx/           icon (SVG-T)
build.sh       builds both SDKs, the icon and the signed SIS
```

## The app

- **Main screen** (1.0.7; drawn by hand into an off-screen bitmap, so a key
  press or tap is one quick repaint): a status card at the top, then the
  folders as two-column tiles, then "+ Add folder", with a Sync all now / Stop
  button along the bottom.
  - The card shows the state. While syncing it becomes a progress ring ("folder
    N of M", or percent for one folder) with the folder, the file being sent or
    received, bytes done of total, speed and time left. Afterwards it shows the
    result (green up to date / synced, amber some files failed or stopped, red
    failed).
  - Each folder tile shows the direction (blue two-way, teal phone to
    computer, violet computer to phone), a state stripe and the last sync time
    and result. **OK on a tile opens that folder's page** (direction, fields,
    Sync this folder, Remove).
  - **OK on the card** (or on the bottom button) syncs all folders. While the
    app is not paired, OK on the card starts Scan QR to pair; with no folders
    yet it offers Add common folders.
  - Keys: the arrow keys move the highlight between the card, the tiles, "+ Add
    folder" and the bottom button; OK acts on the highlighted one. Softkeys:
    Options / Exit; while syncing Options / **Stop**.
  - Touch: see the 1.0.7 notes above.
- **Options**: Scan QR to pair, Sync all now, Sync this folder, Stop
  syncing, Add common folders, Add folder, Edit folder, Remove folder,
  Computer and pairing, Settings (opens the same page), Log, About, Exit.
- **Scan QR to pair** (first in Options, in the pairing screen's Options,
  and what OK does on the main screen while the app is not paired): the
  camera's viewfinder fills the screen with aiming marks; point it at the
  pairing QR code the server shows (Android RetroSync server). Under the
  picture: a status line ("Seeing image, no code yet (n frames)", "Code
  found, hold steady...", "Hold steady, focusing...") and "Hold the code
  15-25 cm away, fill the frame, keep still" with the seconds left. The payload
  is `RETROSYNC1;h=<IPv4>;p=<port>;k=<32 hex key>;n=<server name>`; anything
  else is ignored (a note says why) and scanning goes on. On success a note
  shows the server's name and address, the address, port and key (and the
  name, as `server_name =`) are saved in config.txt, the device ID and
  phone name stay as they are, and "Test connection" runs and shows its
  result. Cancel (right softkey), leaving the app, or 60 s without a code
  stop the camera and release it; "camera in use" and "no camera" get their
  own messages. Typing the address in (Computer and pairing) works as
  before. The camera code only runs while this screen is open.

  How a frame is read (1.0.3): viewfinder frames (VGA when the camera
  gives it at 6 frames/s or more, else QVGA) go to a decoder thread with
  its own heap at the same priority as the UI; the preview is drawn at most
  ~11 times a second. Each frame gets at most 3 quirc passes: the plain
  picture, one variant that changes from frame to frame (contrast
  stretched with a local-mean threshold, a 5x5 unsharp mask for defocus,
  the centre half upscaled 2x for small codes, inverted), and when a
  candidate grid is seen but does not decode, the sharpened and adaptive
  variants on the same frame. All of that is integer arithmetic; quirc's
  grid fit runs in fixed point (see THIRD-PARTY.md) and at most 8 candidate
  grids are fitted per pass. Every 3 s while nothing decodes the app also
  takes a still picture (a raw bitmap of up to 1280 px wide, or an
  EXIF/JPEG up to 1600 px decoded at half size), averaged down to at most
  800 px wide, which goes to the decoder before the next viewfinder frame.
  **Focus:** when the phone has the ECam advanced settings (FP2 phones;
  maybe some FP1 ones), autofocus is set to auto mode, macro range if
  offered, continuous AF (or single-shot AF re-triggered every 3 s). The
  DLL (`ecamadvsettings.dll`) is loaded with `RLibrary` and its exports
  called by ordinal (64 NewL, 26/28/42 SetFocusMode/SetFocusRange/
  SetAutoFocusType, 120/125/139 the Supported* queries, from the FP2 SDK's
  `.dso`), after checking its UID3 `0x1020E76B` and that every ordinal
  exists; `NewL` leaves with `KErrNotSupported` when the camera plug-in
  has no advanced settings, and then only the stills are used. The exe
  does not link ecamadvsettings, so it loads on phones without it.

  The log (`E:\retrosync_log.txt`, lines marked `N`) gets what the camera
  supports (options, still formats and sizes, the viewfinder size asked
  and given, the first frame's size and display mode, the focus API and
  its modes/ranges/AF types), the decoder thread start (and its exit type,
  category and reason if it ever ends on its own), per decode the time in
  ms, the result (no code found / code found but decode error, with
  quirc's error / ok), passes, finder patterns and grids, for the first 5,
  every 20th, every still, the first 20 with a code candidate and the one
  that decodes; frames/s and frames dropped while the decoder was busy;
  a watchdog line for any decode running over 1.5 s (a new decoder thread
  after 20 s); and a summary when the camera is released.
- **Computer and pairing** (one page; the setting list is behind it):
  a status card (paired or not), action rows Scan QR to pair, Find computer
  on Wi-Fi (UDP 8389 discovery, pick from a list), Test connection, Forget
  access point; fields computer address, port, pairing key
  (`retrosyncd.py key`), device ID (must match `device =` of the folder in
  `retrosyncd.conf`), phone name; then the timed-sync settings: sync when
  the app opens, sync every N minutes (0 = off), transfer chunk size
  (16/32/64 KB), and Forget sync history. Options > Settings opens this
  same page.
- **Add common folders** (new in 1.0.4; also what OK on the main screen
  does while no folder is set up, and offered as "Choose folders to sync
  now?" right after pairing, by QR after the connection test, or by typing
  the address in): a list with check boxes of the media folders that exist
  on this phone, out of `E:\Images`, `E:\Videos`, `E:\Music`, `E:\Sounds`,
  `C:\Data\Images`, `C:\Data\Videos`, `C:\Data\Sounds` and, for the 808,
  `E:\DCIM`, `F:\DCIM`, `F:\Images`, `F:\Videos`, `F:\Music`, `F:\Sounds`
  (photos, videos and DCIM ticked). Folders already synced (or inside / around one that is) are left
  out. The ticked ones are added in one go, phone to computer, named
  `<phone name>-Images`, `<phone name>-Videos` (`-C` added for phone
  memory, `-2` if the name is taken; without a phone name, or with the
  default "phone", just `Images`), saved to config.txt, and the main
  screen shows them.
- **Folder** (add/edit; the folder page: status, the Two-way / Backup / To
  phone control, then the fields; Add folder opens the folder browser first):
  "Folder on this phone" opens the
  **folder browser** (Add folder opens it straight away): the drives that
  are there (C: Phone memory, E: Memory card; D:, Z: and missing drives are
  left out), then the folders of one (folders only, sorted by name, hidden
  and system ones and `sys`, `private`, `resource`, `system` at a drive root
  left out), with "Use this folder" and ".. Up one level" on top. OK opens a
  folder (or picks, on "Use this folder"); right softkey, left arrow or C
  go up; right arrow opens; Options: Use this folder, Open, Up one level,
  Type the path, Cancel. C: opens at `C:\Data`. One `RFs::GetDir` per
  folder opened, directories only, so a camera folder with thousands of
  photos is one directory walk; no file counts or sizes are shown (that
  would walk every subfolder). Then "Folder name on the computer/Android"
  is filled in from the folder (rules as above) while it is empty or still
  the automatic name; typing a name of your own keeps it. Direction
  defaults to phone to computer (backup) for a new folder; ignore patterns
  (`*.tmp, cache`, the same rules as the Python app). Refused with a note:
  a drive root (`C:\`, `E:\`), the system folders `\sys`, `\private`,
  `\resource`, `\system` on any drive, RetroSync's own settings folder and
  its `native-data` / `data` history, a folder that is already synced, one
  inside a synced folder, or one that holds a synced folder (the note names
  the folder it clashes with). A folder name typed with no phone folder
  still gets `E:\RetroSync\<name>` as before. Last item, shown only for
  "Phone to computer (backup)" (hidden as soon as the direction is changed
  to anything else, and ignored by the engine for other directions): **Delete
  on this phone when deleted on Android**, On/Off, off by default (1.0.5, see
  below). Turning it on shows a note that explains it and is saved with the
  folder.
- The access point is asked for on the first sync and then remembered
  (`iap =` in config.txt; Python ignores that line). "Forget access point"
  asks again next time.

The sync runs in its own thread (own heap, lower priority than the UI). Stop
takes effect within a quarter of a second, also in the middle of a transfer;
on Exit the thread gets three seconds to save its state.

## What the native engine does differently (all inside RS/1)

- **Downloads keep 3 GET requests in flight** instead of one, so the Wi-Fi
  round trip is not paid for every 32 KB. Short answers, errors and a stop in
  the middle are handled (the remaining answers are read and dropped).
- **Uploads send each chunk with its `CHUNK n` header in one write**, and
  respect the server's `GO <maxchunk>` (the Python client ignores it, so its
  64 KB setting fails against a 32 KB server).
- Files are streamed in chunks (16/32/64 KB, one buffer); nothing is read
  whole into memory. The phone scan uses one `GetDir` per directory (names,
  sizes and dates in one call), not a stat per file.
- **Paths from the server are checked** (no `..`, `:`, `\`, absolute paths,
  control or FAT-illegal characters) before they touch the card; PROTOCOL.md
  asks both sides to do this, the Python client does not.
- **A missing phone folder is an error**, not "everything was deleted": with
  the memory card out the Python engine would delete the files on the
  computer (to the trash) on the next sync. A folder that never synced is
  still created.
- If the connection drops in the middle, the rest of the plan waits for the
  next sync instead of failing file by file.

Everything else follows `pys60/rssync.py` decision for decision (the tests
check this): mtime slack of 2 s, `.sync-conflict-<device>-<stamp>` copies kept
on the phone and sent on, deletions moved to `native-data\trash\`, partial
downloads kept as `.rssync-part` + `.meta` and resumed, the same state file
format, the same ignore list.

## Deleted on Android: mirrored to the phone (1.0.5)

For backup folders: photos and videos go from the phone to Android; once
they are in Google Photos you delete them on Android, and the next sync
removes them from the phone too. Per folder, `mirror_delete = 1` in
config.txt (only written when on; the Python app and native 1.0.4 skip keys
they do not know, the Python app drops the line when it saves, checked by
`test_mirror.py`), off by default. With it off, or for a two-way or
"computer to phone" folder, the engine does exactly what 1.0.4 did.

How 1.0.4 behaves (unchanged with the option off): in a backup folder a file
deleted on the server is simply left alone. The server lists it as `X <path>`
(its record knows the phone sent it), the three-way plan sees "unchanged on
the phone, gone on the server" and does nothing, because a phone-to-computer
folder never deletes on the phone; the phone keeps the file and its record,
so it is *not* uploaded again (only if it changes on the phone, or if this
phone's sync history is forgotten). Two-way folders do delete on the phone,
but also download everything new from Android.

With the option on, in a backup folder, nothing new is ever downloaded, and a
phone file is moved to the trash only when **all** of these hold:

1. the server's file list has an explicit `X <path>` line (deleted since
   it last knew the file); a file that is merely absent is never deleted
   (a tombstone forgotten after the server's 30 days, a server that lost its
   record: nothing happens);
2. this phone's sync history (`native-data\state\<folder>.txt`) has the
   path, i.e. this phone sent it (or found it identical on both sides), and
   the phone file still has the size and time (2 s slack) it had then. If it
   changed since, it is **sent again instead** (log: "deleted on Android but
   changed on this phone since it was sent, sending it again instead"). A
   file this phone never synced is never deleted (it is backed up as usual);
3. the file list was complete: `END <count>` matches the number of lines
   received (a connection lost in the middle fails the sync as before);
4. the Android folder does not look wrong: if it lists **no files at all**
   while this phone knows more than 10 synced files, nothing is deleted and
   the result says "Android folder looks empty: nothing deleted here" (a
   folder that was removed, an unmounted card, a permission problem all look
   like that; both servers then list every known file as deleted). With 10
   or fewer known files an empty folder is treated like a big batch (asked).
   Once any file is in the folder again (the next photo you take) the normal
   rules apply;
5. no OK is needed, or the user gave it: the **first sync after turning the
   option on** asks before deleting anything, even one file (this is the
   rule chosen for "first sync": files deleted on Android before you turned
   it on are not removed silently, but you can still have them removed with
   one Yes); so does any sync that would delete **more than max(10, 25 % of
   the files this phone knows as synced)**. Turning the option off forgets
   that the first sync happened (`native-data\state\<folder>.mirror`).

How the OK works: the engine never waits on a question in the middle of a
sync. It leaves those deletions out (the files stay, so does their record),
reports them as waiting, and finishes the sync. When the sync was started by
hand (or when the app opened), the app then asks per folder with a card
("Deleted on Android", "<folder>: Delete N files on this phone because they
were deleted on Android? They go to the trash folder.") and the buttons
"Delete N files" / "Keep them". Delete runs that folder again with an OK for exactly N (if
the count has grown since, it asks again); Keep them keeps them and asks again at
the next sync. After a sync started by the "Sync every N minutes" timer
nobody is asked: a log line, the folder row shows "N deleted on Android wait
for your OK (sync by hand)", and the card "Deleted on Android: waiting".

Deleted files always go to `native-data\trash\<folder>\<time>\<path>`,
never erased: a rename, or when the trash is on another drive (photos in
`C:\Data\Images`, settings on `E:`) a copy that is checked for size before
the original is removed; if neither works the file stays and the sync
reports an error. The file is checked once more right before the move (a
file changed during the sync is kept). Every removal is logged in
`E:\retrosync_log.txt` with its path and trash path ("removed here because
deleted on Android: DCIM/a.jpg (moved to ...)"), and the result says "N files
removed because deleted on Android".

Server side nothing had to change: both `pc/retrosyncd.py` and the Android
server answer `INDEX` in every folder mode and list `X` for every path they
knew that is gone, so it also works with the PC daemon (files deleted on the
computer). What the Android server should keep doing, and could do better,
is in `../android/ADD-MIRROR-DELETE-NOTES.md`.

## Build and test

PC tests (g++ and Python 3 only; builds `build/rssync_cli` and runs it
against the real `pc/retrosyncd.py`):

```sh
sh native-app/tests/run.sh             # 40 engine + 31 mirror + 16 folder + 46 QR tests
sh native-app/tests/run.sh -k Conflicts
QR_ONLY=1 sh native-app/tests/run.sh   # only the QR tests
SAN="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all" \
  sh native-app/tests/run.sh           # the same under ASan + UBSan
```

`test_native.py` is `tests/test_sync.py` with the phone side replaced by the
C++ engine (the same 29 scenarios: first sync, both-way changes, deletions,
conflicts, cancel + resume of downloads and uploads, wrong key / device /
folder, server down, path traversal, ignore rules, the three modes,
encoding, discovery), plus 11 native ones: chunk bigger than the server
allows, pipelined downloads of edge sizes, stop in the middle of a pipeline
then resume, missing phone folder, new phone folder, Unicode names both
ways, same counts as the Python engine on a mixed scenario, config.txt
written by Python read by native and back, ignore rules identical to the
Python engine, a hostile server trying `../` paths, and (new in 1.0.1) the
`server_name` line kept by native and ignored by Python.

`test_mirror.py` (new in 1.0.5) covers "delete on this phone when deleted on
Android": 12 cases run against `pc/retrosyncd.py` and again against the
Android app's Kotlin server engine (`android/engine/build/libs/engine-all.jar`
run headless; skipped when it is not built): option off = 1.0.4 behaviour
(file kept, not uploaded again, no trash), ignored for two-way folders,
deleted on Android -> phone trash (content kept, record dropped, nothing sent
or received, quiet afterwards), new phone files still backed up, changed
since upload -> sent again, never uploaded by this phone -> never deleted,
first sync after turning it on asks (and off/on asks again), more than
max(10, 25 %) asks (Yes deletes, no answer / No keeps, an OK for fewer is not
an OK), a quarter goes without asking, Android folder emptied or removed ->
nothing deleted even with an OK, small folder emptied -> asks. Against
retrosyncd only: no tombstone -> no delete, trash on another drive (a
checked copy), trash unusable -> file kept and an error. With a scripted
server: wrong `END` count and a connection lost mid-list delete nothing (and
the same list with the right count does). Plus the config.txt round trip
with the Python `Config` class.

`test_folders.py` (new in 1.0.4) runs `rs_folders` through `rssync_cli
folders ...`: phone path normalising and bad paths, safe names (only
`[A-Za-z0-9 ._-]`, the Android server's rule, at most 40 bytes), automatic
names, drive roots, system folders, RetroSync's own folders, duplicates
and nesting (case-insensitive, the folder being edited excepted), which
presets are offered and skipped, adding presets with `-2` for taken names,
and the resulting config.txt read by the Python app and read back by
native unchanged.

`test_qr.py` (needs Pillow and numpy) runs the QR decoder exactly as built
for the phone (C99 quirc + the `qr_libc` shims) through `build/rsqr_cli`:
the PNG fixtures in `tests/qr/` (versions 3 to 6, error correction L and M,
made by `tests/qr/make_fixtures.py` with segno) turned into camera-like
frames at 320x240 and 640x480: module sizes 2 to 10 px (also fractional),
blur, noise, rotation (including every 1.5 degrees from -20 to +20),
perspective tilt, low contrast, uneven light, mirrored, all at once; frames
with no or half a code; the viewfinder pixel formats (RGB565, 4444, BGR24
with padded rows, BGRx32) and the 2x2 downscale; the Android sample QR when
`android/dist/pairing-sample.png` exists; and the payload parser with valid,
malformed and hostile payloads (bad or special IPv4s, ports, keys, names,
control/NUL/non-ASCII bytes, duplicates, missing fields, 100 KB input).
New in 1.0.3, 12 tests of the path the phone runs (`DecodeRobust`) on
frames like the N82's: Gaussian and box defocus blur of 1-2 px at
320x240, a screen's pixel grid beating into moire, low contrast with
blur, all at once, cases plain quirc misses that a variant rescues
(adaptive, sharpened, centre 2x, inverted), each variant on its own, the
cost cap (2 passes per frame without a code, 3 with an unreadable one),
a 1600x1200 still averaged 3x3, and a benchmark of the fixed-point fit
(per fitted grid ~153 000 fixed-point and ~1 100 float maps; upstream does
all ~154 000 in float). Blur of 2.5 px and more at 4 px per module does
not decode (the code is found, the modules are gone); that is what the
stills and autofocus are for.

Phone build (needs `../../symbian-sdk`, `../../symbian-s60v3-toolchain` and
Ensymble from `../../retrosend/tools`):

```sh
sh native-app/build.sh
```

This first compiles quirc + glue into `rsqrdecode.lib` (C99, with
`arm-none-symbianelf-gcc` directly: abld would compile `.c` files with C++
warning flags), then compiles and links the app with the **FP1 SDK** (that binary ships: what
links against 9.2 also loads on 9.3) and again with the **FP2 SDK** as a
check, each in a scratch copy under `build/`, makes the MIF icon with the
native `mifconv` (SVG-T stored as is), and packs `dist/RetroSync.sis`
with `ensymble simplesis`: one SIS, any drive, platform dependency
S60 3rd Edition (`0x101F7961`), signed with a self-signed certificate made in
`cert/` on first use (valid 2008-2037, git-ignored). Capabilities:
NetworkServices, LocalServices, ReadUserData, WriteUserData, UserEnvironment
(all user-grantable, same as the Python app; the camera needs
UserEnvironment, nothing new). Libraries: `ecam.lib` (the camera),
`hal.lib` (tick period for the decode timing), `imageconversion.lib`
(JPEG stills), `aknskins.lib` and `aknicon.lib` (skinned icons in the
folder lists) and the soft-float runtime `dfpaeabi.dll`, all in ROM on
every S60 3rd phone; `ecamadvsettings.dll` is only loaded at run time; no
new binaries or UIDs.

The version is `RS_VERSION` in `engine/rs_engine.h`.

## What is verified and what is not

Verified on the PC:

- the engine against the real daemon: 40/40 tests pass (also with
  AddressSanitizer + UBSan: no memory errors, no leaks);
- deleted on Android, mirrored to the phone (1.0.5): 31/31 (12 cases
  against retrosyncd and the same 12 against the Kotlin server jar, 3 more
  against retrosyncd only, 3 with a scripted server, the config round trip),
  also with AddressSanitizer + UBSan;
- choosing folders (path checks, names, presets, config.txt shared with the
  Python app): 16/16 (also with AddressSanitizer + UBSan);
- the existing Python tests still pass (`tests/test_sync.py`, 29/29);
- Scan QR to pair, decoder and parser: 46/46 QR tests (also with
  AddressSanitizer + UBSan); a decode on the phone path is 1-3 ms on a PC
  (up to ~20 ms for 5 frames of an unreadable code);
- the Symbian app compiles and links without warnings for GCCE urel with the
  FP1 SDK (S60 3.1) and the FP2 SDK (S60 3.2), resources compile, the exe
  carries UID3/SID `0xE7A3D5CC` and the five capabilities, the SIS holds the
  four files at the expected paths.

Seen on a real N82 (1.0.2, owner's test, QR on an Android screen): the app
installs and starts, the camera reserves and powers on (2 cameras, options
`0x6e`: bitmap viewfinder, image and video capture, contrast, brightness;
no direct viewfinder, no mirror), the bitmap viewfinder runs at 320x240,
~16 frames/s, the preview shows (soft: the lens is not focused that
close), and the camera is released on timeout and Cancel. **But only one
frame ever reached the decoder**: the decoder thread ran at
`EPriorityLess`, below the UI thread, and Symbian schedules strictly by
priority; with the camera server, the window server and the UI drawing
every frame, a lower thread gets next to no CPU, so its first decode (with
quirc's fit in software floating point, about a second of CPU per
candidate grid on that ARM11) never finished, and `Feed()` skipped every
later frame as "busy". 1.0.3 runs the decoder at the UI's priority, draws
the preview at most ~11 times a second, fits grids in fixed point (an
estimated ~0.2 s per grid on the phone instead of ~1.3 s), caps the work
per frame, and logs enough to see what happens.

**Not verified on a phone (1.0.3, 1.0.4 and 1.0.5 are untested there):**

- 1.0.5, all of its UI: the new setting item (its long title on a 240 px
  screen, that it hides and shows when the direction changes, that its
  value is stored), the explanation note, the Yes/No query after a sync and
  the second sync it starts, the "waiting" card after a timer sync; on the
  device, the rename into the trash on the same drive and the copy fallback
  across drives (`RFs::Rename` from C: to E: is expected to fail and fall
  back to the copy; only simulated on the PC), and the real Android app with
  Google Photos (the tests use its server engine headless, not the app with
  MediaStore and scoped storage);

- 1.0.4, all of it: the folder browser (drive detection, which drive type
  C: reports, `C:\Data` as the start, GetDir speed on a card folder with
  thousands of photos, the icons, keys and softkeys), the check box list
  of "Add common folders" (icons, the pre-ticked rows, the Mark softkey),
  "Choose folders to sync now?" after pairing (with the connection test's
  notes around it), the refusal notes, the automatic names reaching the
  Android server (which makes unknown folders itself; read from its
  source, not tried), and which of the preset folders exist on an N82 or
  N79;

- that the decoder now keeps up (decode times on the phone: the estimates
  above come from operation counts with assumed costs of ~8 us per
  soft-float map and ~1 us per fixed-point map, and ~30x the PC time for
  the integer work; the log will give the real numbers);
- whether the N82 exposes the ECam advanced settings at all (most likely
  not on FP1; the N79 likely does), whether the ordinals used match its
  `ecamadvsettings.dll` (they match the FP2 SDK; for FP1 that is inferred
  from the emulator DLL's export count), and whether the AF calls focus
  without `MCameraObserver2` events;
- the stills: which formats and sizes the N82 offers (logged), whether
  `CaptureImage` focuses on its own, whether the viewfinder keeps running
  after a capture (it is restarted if frames stop for 3 s), how long a
  capture and a JPEG decode take, whether a capture makes a sound;
- the VGA viewfinder request (what the N82 gives, and its frame rate);
- the decoder-thread restart and the watchdog paths (never triggered);
- the preview orientation (shown as delivered, not rotated: ECam reports
  no sensor rotation);
- the app UI (dashboard drawing, fonts and layout on a real 240x320 screen,
  setting lists, menus, softkeys, notes, list and message queries);
- the Symbian platform layer: RFs paths and UTC file times, RSocket /
  RConnection / RHostResolver, the access point prompt and remembering it,
  UDP broadcast discovery, the stop flag and timeouts, the worker thread and
  its heap;
- installing on the N79 and side by side with the Python RetroSync;
- start-up time and transfer speed on the phone (no measurements);
- the Android app itself (the mirror tests run its server engine headless
  from the jar; everything else only against the PC daemon).

If it misbehaves on the phone, `E:\retrosync_log.txt` has the native app's
lines marked `N`.
