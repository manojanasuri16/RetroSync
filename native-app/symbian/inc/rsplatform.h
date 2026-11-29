// RetroSync native: the Symbian side of RsPlatform (RFs, RFile, RSocket,
// RConnection, RHostResolver). One instance per thread: the UI thread uses
// it for config files and the log, the worker thread for the sync itself.
#ifndef RSPLATFORM_H
#define RSPLATFORM_H

#include <e32base.h>
#include <f32file.h>
#include <es_sock.h>
#include <in_sock.h>
#include "rs_platform.h"

// UTF-8 <-> UTF-16 helpers (truncate silently when out is too small)
void RsToUnicode(const char* aUtf8, TDes16& aOut);
void RsToUtf8(const TDesC16& aIn, RsStr& aOut);

class CRsSymbianPlatform : public RsPlatform
    {
public:
    // aCancel: the worker's stop flag (0 in the UI thread). Network waits
    // poll it four times a second, so Stop takes effect mid-transfer.
    CRsSymbianPlatform(volatile TInt* aCancel);
    ~CRsSymbianPlatform();
    TInt Init();
    RFs& Fs() { return iFs; }

    // remembered access point: 0 = ask; after a sync iIap holds the one used
    TUint32 iIap;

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

    // wait for aStatus at most aTimeoutMs, giving up early when the stop flag
    // is raised; KErrTimedOut means the caller must cancel the request
    TInt Wait(TRequestStatus& aStatus, TInt aTimeoutMs);
    TInt EnsureNet(RsStr& aErr);
    RSocketServ& SockServ() { return iSs; }
    RConnection& Conn() { return iConn; }
    void CloseNet();
    static TTime FromUnix(rs_i64 aSecs);
    static rs_i64 ToUnix(const TTime& aTime);

private:
    TBool ToName(const char* aPath, TFileName& aOut);
    void OpenLog();
    RFs iFs;
    RTimer iTimer;
    RSocketServ iSs;
    RConnection iConn;
    TBool iFsOpen;
    TBool iTimerOpen;
    TBool iSsOpen;
    TBool iConnOpen;
    volatile TInt* iCancel;
    RFile iLog;
    TBool iLogOpen;
    TBool iLogTried;
    };

#endif
