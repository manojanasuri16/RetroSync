# RetroSync wire protocol, RS/1

The phone is always the client; `retrosyncd` is the server. One TCP connection
per folder per sync. The phone decides what to move; the server only serves and
stores files and keeps a record of what it has.

Plain text lines, UTF-8, `\n` terminated. Paths are folder-relative, `/`
separated and percent-encoded (`enc()` in both implementations); they never
contain `..`, `:` or control characters, and both sides reject those.

Default port **8388**. Discovery uses UDP **8389**.

## Greeting

```
phone  -> RETROSYNC/1 <folder> <deviceid> <key>
server -> OK <folder> <mode> <server-name>
server -> ERR <code> <message>
```

`mode` is `twoway`, `sendonly` or `receiveonly` (the server's view: a
`sendonly` server folder is only read from). `deviceid` is stable per phone
(`n79-3f9c1a`), `key` is the 32-hex-character key printed by
`retrosyncd.py key`. The server checks the key and that the folder belongs to
that device, then locks the folder for the session (`ERR busy` if another
phone is already syncing it).

Error codes: `proto`, `denied`, `nofolder`, `badpath`, `notfound`, `busy`,
`io`, `short`, `unknown`. The client shows the message; it never retries
blindly.

## List the world

```
phone  -> INDEX
server -> F <path> <size> <mtime>      (0..n times: a file that exists)
server -> X <path>                     (0..n times: deleted since last sync)
server -> END <count>
```

`mtime` is whole seconds (Unix epoch). The server only announces a deletion
(`X`) for a path it knew about before, so a phone that has never synced cannot
be told to delete anything.

## Download a file, in pieces

```
phone  -> GET <path> <offset> <length>
server -> DATA <n>                     followed by exactly n raw bytes
```

At most 1 MiB per request. `n` may be shorter than `length` at the end of a
file. The phone asks again from `offset + n` until it has the whole file, so an
interrupted download continues where it stopped.

## Upload a file, in pieces

```
phone  -> PUT <path> <size> <mtime>
server -> GO <maxchunk> <offset>       offset > 0 means "resume after this many bytes"
phone  -> CHUNK <n>                    followed by exactly n raw bytes (n <= maxchunk)
phone  -> ...                          repeated
phone  -> CHUNK 0
server -> STORED <size>
```

The server keeps the partly received file in its state directory under
`parts/`, keyed by path, size and mtime, so a dropped connection resumes on the
next `PUT` with the same size and mtime. When the last chunk arrives the part
file is renamed into place, the previous version of the file is copied to
`versions/`, and the file's mtime is set to the one the phone sent.

## Delete

```
phone  -> DEL <path>
server -> DELETED
```

The file is moved to `trash/` first, never removed outright.

## Finish

```
phone  -> COMMIT
server -> OK <files_in> <files_out> <deleted> <bytes_in> <bytes_out>
phone  -> BYE
server -> BYE
```

`COMMIT` is where the server writes its record of the folder (and so notices
files deleted on the computer itself), and where it runs the optional
`on_sync` hook.

## Discovery

Broadcast or unicast UDP to port 8389:

```
phone  -> RETROSYNC/1 DISCOVER
server -> RETROSYNC/1 <server-name> <port>
```

The reply carries the server's TCP port, so a second daemon can run on another
port. Discovery is optional; the app also takes a host name or IP.

## Why not Syncthing's protocol

Syncthing's BEP runs over TLS with protobuf messages and block hashes. That is
the right design for always-on hardware; a 369 MHz ARM phone with Python 2.2
cannot do the TLS handshake, the protobuf parsing or SHA-256 of a folder in
reasonable time. RS/1 trades that for: an unencrypted, authenticated-by-key
session on your own network, mtime+size as the change signal, and 32 KB chunks
that fit the phone's memory. The computer side can sit in a folder that
Syncthing also syncs, which is how the phone's files reach the rest of a
Syncthing mesh (see README, "Syncthing").
