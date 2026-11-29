// RetroSync native: the thin layer between the portable engine and the OS.
// pc/rs_posix.cpp implements it with POSIX calls (for the PC tests),
// symbian/src/rsplatform.cpp with RFs/RFile/RSocket/RHostResolver.
//
// Paths handed to the platform are UTF-8, in the platform's own form
// (root + Sep() + relative path with '/' turned into Sep()).
#ifndef RS_PLATFORM_H
#define RS_PLATFORM_H

#include "rs_core.h"

enum { RS_NONE = 0, RS_FILE = 1, RS_DIR = 2 };
enum { RS_READ = 0, RS_WRITE = 1, RS_APPEND = 2 };

class RsFile
    {
public:
    virtual ~RsFile() {}
    virtual int Read(void* buf, int n) = 0;          // bytes read, 0 at end, <0 error
    virtual int Write(const void* buf, int n) = 0;   // 0 ok, <0 error
    virtual int Seek(rs_i64 offset) = 0;             // 0 ok
    virtual rs_i64 Size() = 0;                       // <0 error
    };

class RsSocket
    {
public:
    virtual ~RsSocket() {}
    virtual int Send(const void* buf, int n) = 0;    // all of it: 0 ok, <0 error
    virtual int Recv(void* buf, int max) = 0;        // >0 bytes, 0 closed, <0 error/timeout
    };

class RsUdp
    {
public:
    virtual ~RsUdp() {}
    virtual int SendTo(const char* host, int port, const void* buf, int n) = 0;
    // waits at most timeoutMs; >0 bytes (fromHost filled), 0 timeout, <0 error
    virtual int RecvFrom(void* buf, int max, int timeoutMs, RsStr& fromHost) = 0;
    };

class RsDirSink
    {
public:
    virtual ~RsDirSink() {}
    virtual void Entry(const char* name, bool isDir, rs_i64 size, rs_i64 mtime) = 0;
    };

class RsPlatform
    {
public:
    virtual ~RsPlatform() {}
    virtual char Sep() = 0;

    // files: mtime is whole seconds since 1970-01-01 UTC
    virtual int Stat(const char* path, rs_i64* size, rs_i64* mtime) = 0;  // RS_NONE/FILE/DIR
    virtual int ListDir(const char* path, RsDirSink& sink) = 0;          // 0 ok
    virtual RsFile* Open(const char* path, int mode) = 0;                // 0 on failure
    virtual int Remove(const char* path) = 0;                            // 0 ok
    virtual int Rename(const char* from, const char* to) = 0;            // 0 ok (fails if 'to' exists)
    virtual int MkDirs(const char* path) = 0;                            // 0 ok, also if it exists
    virtual int RmDir(const char* path) = 0;                             // 0 ok (only when empty)
    virtual int SetMtime(const char* path, rs_i64 mtime) = 0;

    // time
    virtual rs_i64 Now() = 0;                                  // seconds since 1970 UTC
    virtual rs_i64 NowMs() = 0;                                // any monotonic-ish ms clock
    virtual void Stamp(RsStr& out) = 0;                        // local "YYYYmmdd-HHMMSS"
    virtual unsigned Random() = 0;

    // network: 0 on failure, with a message for the user in err
    virtual RsSocket* Connect(const char* host, int port, int timeoutSec, RsStr& err) = 0;
    virtual RsUdp* OpenUdp() = 0;

    virtual void Log(const char* msg) = 0;
    };

#endif
