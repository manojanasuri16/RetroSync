# Notes for the Android server: "delete on this phone when deleted on Android"

From the native phone app (RetroSync Native 1.0.5, `native-app/`). This file
says what the phone now relies on and what the server could do better. **No
protocol change is needed and nothing in `android/` has to change for the
feature to work**: it was tested against the current
`engine/build/libs/engine-all.jar` (headless `Main.kt`), see
`native-app/tests/test_mirror.py` (class `MirrorKotlin`, 12 cases, all pass).

## What the phone does

A backup folder on the phone (`mode = sendonly`, "Phone to computer
(backup)") can have `mirror_delete = 1`. Then, on each sync, the phone still
only uploads (never `GET`), and it moves a phone file to its own trash when:

- the server's `INDEX` has an `X <path>` line for it (an explicit tombstone;
  a path merely absent from the list is never deleted);
- the phone's own state says it synced that path and the phone file has the
  same size and mtime as then (else it uploads the file again);
- the list ended with `END <count>` where count = the number of `F` + `X`
  lines it sent (else nothing is deleted);
- the list has at least one `F` line, or the phone knows 10 files or fewer
  (an index with no files at all while the phone has more than 10 synced
  ones deletes nothing: "Android folder looks empty");
- the first sync after the option is turned on, and any sync deleting more
  than max(10, 25 % of the phone's known files), first gets the user's Yes.

The phone uses only `INDEX`, `PUT`, `COMMIT`, `BYE` for such a folder.

## What the server must keep doing (it does today)

1. **Answer `INDEX` in every folder mode.** `Session.opIndex` has no mode
   check; `GET` is refused for `sendonly`, `PUT`/`DEL` for `receiveonly`.
   The Android app creates phone folders as `twoway` (`Store.autoCreate`),
   which works. Do not add a mode check to `INDEX`.
2. **List `X` for every path in the folder state that is not on disk any
   more** (`Folder.index`: entries of `files` missing from the scan, both
   live entries deleted since the last `COMMIT` and tombstones). The phone
   can only learn "deleted on Android" from this.
3. **Record uploads in the state** (`finishPut` -> `setState`), so a file
   the phone sent is known and its deletion becomes an `X`.
4. **`END <count>` = number of `F` + `X` lines**, exactly (it is
   `entries.size` today). The phone now checks it before deleting.
5. **Keep ignoring the MediaStore trash and pending files**
   (`.trashed-*`, `.pending-*`, `.thumbnails` in `ServerService.autoCreate`).
   Gallery / Google Photos "delete" and "Free up space" on Android 11+
   rename the file to `.trashed-<time>-<name>` in the same folder: with the
   ignore, the original path disappears from the scan and becomes an `X`,
   which is what the user means. Without it the phone would see the original
   as gone and a new `.trashed-...` file (never downloaded in backup mode,
   but listed). If the user restores the file from the Android trash it
   comes back as `F`; the phone copy is then already in the phone's trash
   (`native-data\trash\<folder>\<time>\`), from where it can be put back.
6. **Tombstones are kept `retainDays` (30) days** (`Folder.prune`). A phone
   that does not sync within that time never deletes those files (safe by
   design). A longer retention would only help phones that sync rarely.

## What would make it safer (recommended, not required)

These guard against the server announcing deletions that the user did not
make. The phone already protects against the obvious cases (empty folder,
incomplete list, big batches ask), but a partial scan of a large folder can
still look like "a few files deleted".

1. **Unreadable directories must not become deletions.** `Folder.walk`
   returns silently when `dir.listFiles()` is `null` (I/O error, storage
   permission revoked, SD card unmounted, scoped-storage access lost). Every
   known file under that directory is then listed as `X`. Suggested: track
   that a listing failed during `scan()`, and in `opIndex` answer
   `ERR io cannot read <dir>` instead of a list (the phone shows the error
   and deletes nothing). Same for `commit()`: do not `markDeleted` paths
   under a directory that could not be listed.
2. **A missing folder root should be an error, not an empty list.**
   `RsServer.handle` calls `fc.root.mkdirs()` before every session, so a root
   that vanished (folder deleted, card out) is silently recreated empty and
   every known file is announced as deleted. Suggested: if the root does not
   exist and the folder state is non-empty, answer `ERR nofolder folder
   missing on Android` (keep `mkdirs()` for folders that never synced, as
   the phone does for its own folders). `pc/retrosyncd.py` behaves the same
   (`os.walk` of a missing root is an empty scan); it is not part of this
   change.
3. **Save the state right after each stored file** (or at least when a
   session ends without `COMMIT`). Today `state.json` is written only in
   `commit()`. The `Folder` object stays in memory between sessions, so this
   only matters when the app process dies between a `PUT` and the next
   `COMMIT`: the server then forgets that the phone sent the file, a later
   delete on Android produces no `X`, and the phone keeps its copy (safe,
   but surprising).
4. Optional, UI: on the folder screen, the number of files deleted on Android
   since the phone's last sync ("will be removed from the phone if it has
   'Delete on this phone when deleted on Android' on"), so the user knows
   what the next sync will do.

## Compatibility

- Phones without the option (Python app, native 1.0.4 and older, native
  1.0.5 with it off) are not affected by any of the above.
- If 1 or 2 is implemented with an `ERR` line, use the existing codes (`io`,
  `nofolder`): the phone shows the message and stops that folder's sync; it
  never retries blindly.
- Please keep `Main.kt`'s headless config format and the `LISTENING <port>`
  line: `native-app/tests/test_mirror.py` and `tests/test_sync_android.py`
  start the jar that way.
