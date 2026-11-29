# RetroSync for Android

The server side of RetroSync on an Android phone. Your Nokia N79, N82 and other S60 phones sync photos, videos and folders **directly** with this Android phone over the same Wi-Fi. No computer and no Syncthing needed. It speaks the same RS/1 protocol as `pc/retrosyncd.py` ([protocol/PROTOCOL.md](../protocol/PROTOCOL.md)), so the Nokia app is unchanged.

## Use it

1. Install `dist/RetroSync.apk` (Android 7.0 or newer).
2. First run: allow **All files access** (files are stored as ordinary folders), notifications, and unrestricted battery.
3. Tap **Start serving**. The status card shows `IP:8388` and the app shows the **pairing key** (copy it).
4. Tap **Pair a Nokia (QR)** (also shown in first-run setup, step 3) and, on each Nokia, open RetroSync > Scan QR and point the camera at the code. Or type it: RetroSync > Add server, enter the address and the key (or let it discover the server, UDP 8389). Add a folder and sync.

### QR pairing

The QR holds plain ASCII, no newline: `RETROSYNC1;h=<ipv4>;p=<port>;k=<32 hex key>;n=<name>` (name only `A-Za-z0-9 ._-`, max 24 chars), e.g. `RETROSYNC1;h=192.168.1.23;p=8388;k=0123456789abcdef0123456789abcdef;n=Pixel`. It is made for an old 5 MP camera: error correction L (version 4, 33 modules), 4-module white quiet zone, black on white even in dark mode, about 80% of the screen width, crisp integer-pixel modules, and the screen goes to full brightness while it is shown. It uses the live IP from the running server and refreshes when the IP changes; if the server is stopped or there is no Wi-Fi address it says so and offers **Start serving**. **Big QR (1.0.2):** tap the code or **Fill screen** for a full-screen, immersive, pure white page with the largest square code (whole-pixel modules, 4-module quiet zone, no rounding or animation), max brightness and screen kept on; tap or Back closes. The switch **Match Nokia camera (high contrast, larger code)** is on by default (error correction L, code as large as the card allows); when off, error correction M and a **QR size** Smaller/Larger stepper appear. The name in the QR is cut to 12 chars (format unchanged). Sizing logic: `engine/.../QrLayout.kt` (unit tested). Tip for the Nokia: hold it 15-25 cm away, keep the code filling the view and still; step back if it cannot focus. `dist/pairing-sample.png` is a sample code for the example payload above, for testing the Nokia scanner. The payload encoder/parser is `engine/.../Pairing.kt` (unit tested).

Every Nokia has its own device id, so any number of phones (N82, N79 ...) can pair with the one key. When a paired phone syncs a folder the app does not have yet, the app creates it under `Pictures/RetroSync/<folder name>` (or `Pictures/RetroSync/<device id>/<folder name>` if another phone already uses that name). **Add** lets you choose the directory, the mode and a device yourself. A folder with no device is shared by every paired phone.

Modes (as in `retrosyncd.py`): *Two-way*; *Phones upload only* (`sendonly`: downloads are refused); *Phones download only* (`receiveonly`: uploads and deletes are refused).

## Behaviour

- Same as the daemon: deletions go to `trash/`, replaced files to `versions/`, tombstones stop a new phone from deleting anything, interrupted uploads resume (`parts/`), paths with `..`, `:` or leading `/` are refused. The state lives in `/sdcard/RetroSync/.state/` (same storage as the photos, so moving files into place is a rename).
- Conditions (Settings): serve only on Wi-Fi (default on) and only while charging (default off). When one stops being met the server pauses, the notification says why, and it resumes by itself.
- Foreground service (type `specialUse`, so Android 14/15 does not time it out), Wi-Fi lock, multicast lock and a partial wake lock while serving.
- New files are announced to the gallery.
- The phones only sync while their own app is open.
- **Devices (1.0.3).** One Android phone can serve several Nokias. **Devices** (from Home) lists each device with the name you gave it, status (syncing / idle / never connected), last sync, folders and files received; the detail page shows its folders (name, actual directory, mode, last sync) and Rename, Show QR, Revoke access, Reset pairing and Remove (files stay on disk). **Add device** asks for a name, makes a per-device key and shows its QR (same `RETROSYNC1;h=;p=;k=;n=` payload, Fill screen works per device). The first deviceid to use a device's key is bound to it; another deviceid with that key gets `ERR denied` until you use Reset pairing. The app-wide shared key keeps working (setting *Allow phones that use the shared key*, default on): such a phone appears as `New device (<deviceid>)` and can be renamed. Upgrade migration: every deviceid seen before (sync history, existing folders) becomes a shared-key device, existing folders and their directories are untouched, so the paired N82 keeps working without re-pairing. New auto-created folders go to `Pictures/RetroSync/<device name>/<folder>` (a redundant device prefix such as `N82-` is dropped only if that cannot collide; two devices never share a directory); the directory is stored with the folder, so renaming a device moves nothing. Logic: `engine/.../Devices.kt` (unit tested), engine hooks `Host.onBind/onSharedDevice/onSessionStart/onSessionEnd`.
- **Safety (1.0.3).** Because a phone can be set to delete its own copy of anything the server lists as deleted (`X` lines), the server never guesses: a directory it cannot read makes `INDEX`/`COMMIT` answer `ERR io cannot read <dir>`; a folder whose directory is missing (card out, permission revoked, folder deleted) but that has a history answers `ERR nofolder folder missing on Android` instead of being recreated empty (a brand-new folder is still created); without all-files access no folder is served (`ERR nofolder All files access is not granted ...`, also shown in the app). `state.json` is written atomically (temp + fsync + rename) after every stored or deleted file. `.trashed-*`, `.pending-*` and `.thumbnails` are ignored by the engine itself: Google Photos / gallery "move to trash" (rename to `.trashed-<ts>-<name>`) makes the original an `X`, once. **Tombstones are kept 180 days** (`Folder.DEFAULT_RETAIN_DAYS`, never less than `MIN_RETAIN_DAYS`), and a tombstone older than that is only dropped once every device that syncs the folder has fetched an `INDEX` after the deletion (`seen` in `state.json`), or after a hard cap of 2 years (`MAX_RETAIN_DAYS`).
- **Traffic is not encrypted.** The key authenticates the phone; use a Wi-Fi you trust. Syncthing is not involved.

## Build

```
cd android
./gradlew :engine:fatJar :app:assembleRelease     # APK: app/build/outputs/apk/release/
```

Needs JDK 17+ and the Android SDK (`local.properties` -> `sdk.dir`). The release is signed with the key named by `RETROSYNC_STORE_FILE`, `RETROSYNC_STORE_PASSWORD`, `RETROSYNC_KEY_ALIAS`, `RETROSYNC_KEY_PASSWORD` in `~/.gradle/gradle.properties` (never in the repo); without it, debug signing is used. Version: `retrosync.versionName` / `retrosync.versionCode` in `gradle.properties`.

## Code

- `engine/`: the protocol and state logic in plain Kotlin, no Android imports (`Wire`, `Folder`, `Server`, `Main`).
- `app/`: Compose UI, `ServerService`, settings.

## Tests

The Kotlin engine is run headless (`engine-all.jar`) against the real phone engine `pys60/rssync.py`, using the same 29 tests as the daemon plus extras (large resumed upload, traversal variants, discovery, two phones with one key, server safety: unreadable dir, missing root, trashed files, state saved per file):

```
cd android && ./gradlew :engine:fatJar && cd ..
python3 tests/test_sync_android.py
```

Engine unit tests (pairing, QR layout, `SafetyTest`): `cd android && ./gradlew :engine:test`.

Not covered by tests: the Compose UI, the QR rendering, the service and conditions, permissions. Those need a device.
