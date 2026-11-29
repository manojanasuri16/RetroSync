#ifndef RS_POSIX_H
#define RS_POSIX_H

#include "../engine/rs_platform.h"

class PosixPlatform : public RsPlatform
    {
public:
    PosixPlatform(bool echo);
    char Sep();
    int Stat(const char* path, rs_i64* size, rs_i64* mtime);
    int ListDir(const char* path, RsDirSink& sink);
    RsFile* Open(const char* path, int mode);
    int Remove(const char* path);
    int Rename(const char* from, const char* to);
    int MkDirs(const char* path);
    int RmDir(const char* path);
    int SetMtime(const char* path, rs_i64 mtime);
    rs_i64 Now();
    rs_i64 NowMs();
    void Stamp(RsStr& out);
    unsigned Random();
    RsSocket* Connect(const char* host, int port, int timeoutSec, RsStr& err);
    RsUdp* OpenUdp();
    void Log(const char* msg);
private:
    bool iEcho;
    };

#endif
