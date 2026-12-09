# RetroSync

Keep folders on an **old Nokia phone** (S60 3rd Edition: N79, N82, N95, E71, 6120 and others) in sync with folders on your **computer**, over Wi-Fi — in both directions, automatically, without a cable.

It is the same idea as [Syncthing](https://syncthing.org): a folder on two machines is kept identical, changes go both ways, deletions propagate, and when both sides changed the same file **both versions are kept** instead of one being lost.

| | |
|---|---|
| **Phones** | Native app: Nokia N79, N82 (S60 3rd FP2/FP1) and Nokia 808 PureView (Belle, touch; **untested on a real 808**). Python app: S60 3rd Edition FP1 and FP2 (N79, N82, N95, E71, E63, 6120, 6220 …), no 808 work |
| **Computer** | Linux, macOS or Windows with Python 3 (`retrosyncd.py`, one file, no dependencies) |
| **Network** | Both on the same Wi-Fi. Server: TCP 8388, discovery: UDP 8389 |
| **Install** | Phone: the native `RetroSync-<version>.sis`, or the Python app `RetroSync-Python-<version>.sis` (needs Python for S60 1.4.5, [install it first](https://manojanasuri16.github.io/RetroArchive/sdks/pys60-runtime/)). Computer: copy one file |
| **Cost** | Nothing. No account, no cloud, no subscription |

![How it fits together](docs/diagram.svg)

## Contents

- [Status](#status)
- [Native app](#native-app-107)
- [What it does](#what-it-does)
- [What it does not do](#what-it-does-not-do)
- [Install on the phone](#install-on-the-phone)
- [Android app](#android-app-no-computer-needed)
- [Set up the computer](#set-up-the-computer)
- [Using RetroSync](#using-retrosync)
- [Syncthing](#syncthing)
- [How syncing decides](#how-syncing-decides)
- [Where your data is kept](#where-your-data-is-kept)
- [Building from source](#building-from-source)
- [Project layout](#project-layout)
- [Protocol](#protocol)
- [Credits](#credits)

---

## Status

- **Computer side:** the real daemon and the real phone engine are tested against each other, with real files and real sockets: `python3 tests/test_sync.py` → 29 tests, all passing (Python 3.14). They cover first sync, both-way changes, deletions on either side, conflicts, interrupted transfers resuming, wrong key/device refusal, path traversal, ignore rules and the three folder modes.
- **Phone side:** the app builds into `RetroSync.sis` (about 26 KB; Python for S60 1.4.5 is installed separately) and passes a Python 2.2 syntax/API checker, which is what Python for S60 1.4.5 runs. **It has not been run on a phone yet** (there was no device at hand while writing it). If something goes wrong it says so on screen and writes the reason to `E:\retrosync_log.txt`.

## Native app (1.0.7)

The native C++ app (`native-app/`, see [native-app/README.md](native-app/README.md)) needs no Python runtime. Built for S60 3rd FP1 and FP2 (N82, N79) and, new in 1.0.7, a touch UI for the Nokia 808: progress ring while syncing, folder tiles, a 3-step first-run wizard, a folder page, a pairing page and a delete card, with tap and drag as well as keys. "Add common folders" also offers the `F:` memory-card media folders and `DCIM`. **The 808 has not been tried on hardware, and the progress ring's arc direction has not been seen on a real screen.** The Python app (`pys60/`) has no 808 work.

## What it does

- **Two-way sync of whole folders**, including subfolders, with the folder structure kept on both sides.
- **Changes both ways**: a file added, edited or deleted on the phone arrives on the computer, and the other way round.
- **Conflicts keep both versions.** If a file changed on both sides between syncs, the phone keeps the computer's version under the normal name and renames its own to `name.sync-conflict-<phone>-<date>.ext`, then sends that copy over. Nothing is silently overwritten.
- **Deletions are safe.** The computer moves deleted files to its `trash/` folder and keeps every overwritten version in `versions/`; the phone moves deleted files to `E:\RetroSync\data\trash\`.
- **Interrupted transfers resume.** A 40 MB video that a lost connection cut in half continues from the half, not from the start (chunks are 32 KB, kept in `.rssync-part` files).
- **Direction per folder:** two-way, *phone → computer only* (backup), or *computer → phone only* (podcasts, maps, music).
- **Minor changes are ignored** with rules per folder (`*.tmp`, `Thumbs.db`, …).
- **Finds the computer by itself** on the Wi-Fi (UDP broadcast), or you type its address.
- **Automatic sync**: when the app opens, and optionally every N minutes while it is open.
- **Progress screen** with a bar, the file being moved, how much, the speed and the time left; stop any time — finished files stay finished.
- Small: about 60 KB of Python, one screen, works with the keypad, no permission pop-ups at sync time.

## What it does not do

Written down because these matter more than the feature list:

- **No encryption on the wire.** The key proves to the computer that it is your phone, but files travel unencrypted over your Wi-Fi. Use it on a network you trust (home, or a VPN). Syncthing does TLS; this phone's Python cannot.
- **No background service.** Python for S60 has no daemon; RetroSync syncs while the app is open (or when you tap Sync). Leave it open on the charger to let the timer do the work.
- **No block-level sync.** A changed file is sent whole. The change signal is size + modification time, not content hashes — hashing a folder of music on a 369 MHz ARM in Python would take minutes.
- **No versioning on the phone** beyond the trash folder, and no Syncthing-style versioner policies. The computer keeps the history.
- **One phone per folder.** The computer side pairs a folder with one phone; two phones syncing the same computer folder is not supported yet.
- **Names it cannot handle:** Symbian's filesystem limits names, so files with characters the phone cannot store are reported as errors instead of being renamed silently.

## Install on the phone

RetroSync is a normal Python for S60 app, signed with its own certificate. It asks for only the permissions a self-signed app may have (NetworkServices, LocalServices, ReadUserData, WriteUserData, UserEnvironment), so **it installs on a stock, unhacked phone**.

**Requirements (Python app): Python for S60 1.4.5. Install it first:** [PythonForS60_1_4_5_3rdEd.sis](https://github.com/manojanasuri16/RetroArchive-files/releases/download/pys60-1.4.5-runtime/PythonForS60_1_4_5_3rdEd.sis) ([details](https://manojanasuri16.github.io/RetroArchive/sdks/pys60-runtime/)). From 1.0.5 the Python app no longer bundles it.

**Upgrading from 1.0.3/1.0.4** (which embedded Python): if the installer refuses the new package (error -30478 / "Update error"), uninstall RetroSync first, keep or reinstall Python for S60 1.4.5, then install it.

Download from the **[latest release](https://github.com/manojanasuri16/RetroSync/releases/latest)**:

- **`RetroSync-Python-<version>.sis`** — the Python app (app only). Install it after [Python for S60 1.4.5](https://github.com/manojanasuri16/RetroArchive-files/releases/download/pys60-1.4.5-runtime/PythonForS60_1_4_5_3rdEd.sis).
- `retrosync.py` + `rssync.py` — the same app as scripts, for the Python Script Shell.
- `SHA256SUMS.txt` — checksums.

1. **Menu → Applications → App. mgr. → Options → Settings**
   - *Software installation*: **All**
   - *Online certificate check*: **Off**
2. Copy `PythonForS60_1_4_5_3rdEd.sis` and the RetroSync `.sis` to the phone (USB mass storage, Bluetooth, or a card reader) and open them in **File manager**.
3. Install **Python for S60** first. If it says *Certificate expired* (Nokia's certificate is old), set the phone's date to **2009**, install, then set the date back.
4. Install **RetroSync**. It is self-signed, so accept the one *untrusted supplier* warning.
5. **Install it on phone memory or the memory card.** A small helper (`retrosync_rscfix.exe`) runs once during install and puts Python's resource file on the app's drive, so the app starts from either. This needs an unlocked phone (Open4All); if the install says access not granted, that is why. The synced folders can live anywhere.

Releases also include `retrosync.py` + `rssync.py`, the same app as scripts, to run from the Python Script Shell (handy for watching an error directly).

## Android app (no computer needed)

An **Android phone can be the server** instead of a computer. Install `android/dist/RetroSync.apk`, tap *Start serving*, then tap *Pair a Nokia (QR)* and scan the code with RetroSync > Scan QR on each Nokia (N79, N82 ...), or type the address and pairing key (RetroSync > Add server). Several Nokias can sync with the one app, directly over the same Wi-Fi. Syncthing is not needed. As with the computer daemon, traffic is **not encrypted** (use a trusted Wi-Fi), and the Nokias only sync while their app is open. The computer daemon below stays as an alternative. See [android/README.md](android/README.md); tests: `python3 tests/test_sync_android.py`.

## Set up the computer

RetroSync on the computer is one Python 3 file with no dependencies.

```sh
mkdir ~/retrosync && cd ~/retrosync
curl -fsSLO https://raw.githubusercontent.com/manojanasuri16/RetroSync/main/pc/retrosyncd.py

python3 retrosyncd.py init          # writes retrosyncd.conf
python3 retrosyncd.py key           # prints a key for the phone
```

Edit `retrosyncd.conf` so a folder points at a real directory, and paste the key in:

```ini
[server]
name = studio-pc

[device:n79]
key = 5f2c...  (printed by `retrosyncd.py key`)

[folder:photos]
device = n79
path = ~/phone/photos
mode = twoway
```

Start it:

```sh
python3 retrosyncd.py serve
# 2026-11-28 19:31:02 folder photos -> /home/you/phone/photos (device n79, twoway)
# 2026-11-28 19:31:02 listening on 0.0.0.0:8388
# 2026-11-28 19:31:02 discovery on udp/8389
```

`python3 retrosyncd.py status` shows what each folder holds, what the computer still has to receive, and where its versions and trash are.

Keep it running on boot — a systemd unit on Linux:

```ini
# ~/.config/systemd/user/retrosyncd.service
[Unit]
Description=RetroSync server
[Service]
ExecStart=/usr/bin/python3 %h/retrosync/retrosyncd.py serve
Restart=on-failure
[Install]
WantedBy=default.target
```

```sh
systemctl --user enable --now retrosyncd
```

On Windows, make a shortcut to `pythonw.exe retrosyncd.py serve` in `shell:startup`; macOS: a `launchd` plist. Any of them work the same.

## Using RetroSync

1. Open RetroSync on the phone. **Servers → Find the computer on Wi-Fi** (or type the address), then paste the key from `retrosyncd.py key`.
2. **Options → Add folder**. Give it the *same name* as the computer's `[folder:...]` section, pick the phone folder (default `E:\RetroSync\<name>`), and the direction.
3. **Sync now**, or tap the folder to sync just that one.

The first sync copies what is missing on either side. After that only changes move.

| Where | Key | Does |
|---|---|---|
| Folder list | Up / Down | Move |
| Folder list | Centre | Sync this folder |
| Folder list | Left softkey | Options |
| Progress | Right softkey / Options → Stop | Stop; finished files stay |
| Progress | Options → Hide | Keep syncing in the background |

The folder list shows the last result under each folder (`12 sent (24.5 MB), 3 received`). Every run is also in `E:\retrosync_log.txt` (Options → Log).

## Syncthing

RetroSync does not speak Syncthing's protocol — a 369 MHz phone cannot do its TLS and block hashes. It does something simpler that gets the same result: **point RetroSync at a folder that Syncthing also syncs.** The phone then joins your Syncthing mesh through that computer; every other Syncthing device (laptop, NAS, Android) gets the photos and files too.

1. In Syncthing, share the folder `~/phone/photos` with your other devices as usual.
2. In `retrosyncd.conf`, use that same path for `[folder:photos]`.
3. Tell Syncthing to rescan after each phone sync, so the change goes out immediately rather than at its next periodic scan:

```ini
[server]
on_sync = curl -fsS -X POST "http://127.0.0.1:8384/rest/db/scan?folder=phone"
```

(That is the Syncthing REST API; create an API key in Syncthing → Actions → Settings → GUI and add `-H "X-API-Key: ..."`.) Syncthing's own `.stfolder` and `.stversions` are ignored by RetroSync.

The difference from a real Syncthing device: the phone only syncs while the app is open, and a changed file is sent whole rather than as changed blocks. With a Syncthing folder, though, only the phone's side is expensive — the rest of the mesh still gets block-level sync.

## How syncing decides

Three facts per file: what the phone has, what the computer has, and what both had after the last sync (kept in `state/`). Comparing them gives the decision:

| Phone | Computer | Result |
|---|---|---|
| unchanged | changed | copy from computer |
| changed | unchanged | copy to computer |
| deleted | unchanged | delete on computer (kept in its trash) |
| unchanged | deleted | delete on phone (kept in its trash) |
| changed | deleted | phone copy wins; it comes back on the computer |
| deleted | changed | computer copy wins; it comes back on the phone |
| changed | changed differently | **conflict**: computer's version under the name, phone's renamed `*.sync-conflict-…` and sent over |
| new | new, identical | nothing to do |

A modification time that differs by up to 2 seconds counts as unchanged, because the phone's FAT filesystem stores timestamps in 2-second steps and would otherwise report every file as new.

## Where your data is kept

Phone (`E:\RetroSync\`, or `C:\Data\RetroSync\` if there is no memory card):

```
config.txt                 settings (server, key, folders)
data\state\<folder>.txt    what was agreed after the last sync
data\trash\<folder>\<date>\ files deleted by a sync
retrosync_log.txt          log, at the root of the drive (E:\ or C:\)
```

Computer, under `state_dir` (default `~/.local/state/retrosyncd/`):

```
folders/<name>/state.json    what the computer knows
folders/<name>/versions/     every file a sync overwrote, by date
folders/<name>/trash/        files deleted by a sync, by date
folders/<name>/parts/        half-received uploads, for resuming
retrosyncd.log
```

Nothing is deleted from the computer by RetroSync; it is moved. Clean the versions and trash folders whenever you like.

## Building from source

```sh
./tools/setup.sh          # private Python 2.7 + Ensymble + the PyS60 runtime, into ./tools
cd pys60 && ./build_sis.sh
# -> pys60/dist/RetroSync.sis, retrosync.py, rssync.py, SHA256SUMS.txt
```

Nothing is installed system-wide. `build_sis.sh` checks every shipped module with `tools/check_py22.py` first (it reports anything Python for S60's Python 2.2 cannot run) and then packs and self-signs the `.sis` with Ensymble. The certificate in `pys60/cert/` is generated on first build and is your own.

The computer tests need nothing but Python 3:

```sh
python3 tests/test_sync.py
```

## Project layout

```
pc/retrosyncd.py        the computer side: server, index, versions, trash, discovery
pys60/retrosync.py      the app: screens, settings, folders (Python 2.2 / PyS60)
pys60/rssync.py         the engine: scan, plan, transfer, conflicts (Python 2.2, PC-testable)
pys60/launcher.py       tiny starter: shows any loading error instead of vanishing
pys60/build_sis.sh      packaging + self-signing
pys60/tools/check_py22.py  flags Python newer than 2.2
protocol/PROTOCOL.md    the wire protocol, RS/1
tests/test_sync.py      29 end-to-end tests, real daemon, real files
tools/setup.sh          downloads the packaging tools
```

## Protocol

`protocol/PROTOCOL.md` describes RS/1 in full. In short: one TCP connection per folder; the phone says hello with its folder, device id and key; the computer sends its file list; the phone asks for files in 32 KB pieces, uploads in the same pieces, and says `COMMIT` when done. Paths are percent-encoded UTF-8 and validated on the computer, which refuses anything that would land outside the folder.

## Reusable parts

The portable C++ sync engine with the QR scanner (quirc), the Kotlin server engine, the RS/1 protocol spec and the test suites are published on their own as [rs1-sync-engine](https://github.com/manojanasuri16/rs1-sync-engine) (MIT). RetroSync is also listed on [RetroArchive](https://manojanasuri16.github.io/RetroArchive/apps/retrosync/).

## Credits

- [Syncthing](https://github.com/syncthing/syncthing) for the model this follows, and [researchxxl/syncthing-android](https://github.com/researchxxl/syncthing-android) for showing what a phone sync client needs to feel like.
- [Python for S60](https://github.com/paulscott56/pys60) for keeping these phones programmable.
- [Ensymble](https://github.com/essaic/ensymble) for building `.sis` packages on Linux.
- RetroSend and RetroTorch, whose S60 packaging and logging habits this app shares.

MIT licence, see [LICENSE](LICENSE).
