// RetroSync native: RsPlatform on Symbian S60 3rd Edition (9.2 / 9.3).
#include "rsplatform.h"

#include <utf.h>
#include <e32math.h>
#include <commdbconnpref.h>

static const TInt KSlice = 250000;          // 0.25 s between stop-flag checks

void RsToUnicode(const char* aUtf8, TDes16& aOut)
    {
    aOut.Zero();
    TPtrC8 p((const TUint8*)aUtf8, rs_strlen(aUtf8));
    if (CnvUtfConverter::ConvertToUnicodeFromUtf8(aOut, p) < 0)
        aOut.Copy(p.Left(aOut.MaxLength()));
    }

void RsToUtf8(const TDesC16& aIn, RsStr& aOut)
    {
    aOut.Clear();
    TBuf8<192> buf;
    TInt pos = 0;
    // in pieces, so long texts (log, file lists) need no big stack buffer
    while (pos < aIn.Length())
        {
        TInt n = aIn.Length() - pos;
        if (n > 60)
            n = 60;
        buf.Zero();
        CnvUtfConverter::ConvertFromUnicodeToUtf8(buf, aIn.Mid(pos, n));
        aOut.Add((const char*)buf.Ptr(), buf.Length());
        pos += n;
        }
    }

// --------------------------------------------------------------------------
// files

class CRsFile : public RsFile
    {
public:
    RFile iFile;
    ~CRsFile() { iFile.Close(); }
    int Read(void* buf, int n)
        {
        TPtr8 p((TUint8*)buf, 0, n);
        if (iFile.Read(p) != KErrNone)
            return -1;
        return p.Length();
        }
    int Write(const void* buf, int n)
        {
        TPtrC8 p((const TUint8*)buf, n);
        return iFile.Write(p) == KErrNone ? 0 : -1;
        }
    int Seek(rs_i64 off)
        {
        TInt pos = (TInt)off;
        return iFile.Seek(ESeekStart, pos) == KErrNone ? 0 : -1;
        }
    rs_i64 Size()
        {
        TInt s = 0;
        return iFile.Size(s) == KErrNone ? (rs_i64)s : -1;
        }
    };

// --------------------------------------------------------------------------
// sockets

class CRsSocket : public RsSocket
    {
public:
    CRsSocket(CRsSymbianPlatform& aPlat) : iPlat(aPlat), iOpen(EFalse) {}
    ~CRsSocket()
        {
        if (iOpen)
            iSock.Close();
        }
    int Send(const void* buf, int n)
        {
        TPtrC8 p((const TUint8*)buf, n);
        TRequestStatus st;
        iSock.Send(p, 0, st);
        TInt r = iPlat.Wait(st, 60000);
        if (r == KErrTimedOut && st == KRequestPending)
            {
            iSock.CancelSend();
            User::WaitForRequest(st);
            return -1;
            }
        return r == KErrNone ? 0 : -1;
        }
    int Recv(void* buf, int max)
        {
        TPtr8 p((TUint8*)buf, 0, max);
        TSockXfrLength len;
        TRequestStatus st;
        iSock.RecvOneOrMore(p, 0, st, len);
        TInt r = iPlat.Wait(st, 60000);
        if (r == KErrTimedOut && st == KRequestPending)
            {
            iSock.CancelRecv();
            User::WaitForRequest(st);
            return -1;
            }
        if (r == KErrEof)
            return p.Length() > 0 ? p.Length() : 0;
        if (r != KErrNone)
            return -1;
        return p.Length();
        }
    CRsSymbianPlatform& iPlat;
    RSocket iSock;
    TBool iOpen;
    };

class CRsUdp : public RsUdp
    {
public:
    CRsUdp(CRsSymbianPlatform& aPlat) : iPlat(aPlat), iOpen(EFalse) {}
    ~CRsUdp()
        {
        if (iOpen)
            iSock.Close();
        }
    int SendTo(const char* host, int port, const void* buf, int n)
        {
        TBuf<64> h;
        RsToUnicode(host, h);
        TInetAddr a;
        if (a.Input(h) != KErrNone)
            return -1;
        a.SetPort(port);
        TPtrC8 p((const TUint8*)buf, n);
        TRequestStatus st;
        iSock.SendTo(p, a, 0, st);
        TInt r = iPlat.Wait(st, 5000);
        if (r == KErrTimedOut && st == KRequestPending)
            {
            iSock.CancelSend();
            User::WaitForRequest(st);
            }
        return r == KErrNone ? 0 : -1;
        }
    int RecvFrom(void* buf, int max, int timeoutMs, RsStr& fromHost)
        {
        TPtr8 p((TUint8*)buf, 0, max);
        TInetAddr from;
        TRequestStatus st;
        iSock.RecvFrom(p, from, 0, st);
        TInt r = iPlat.Wait(st, timeoutMs);
        if (r == KErrTimedOut && st == KRequestPending)
            {
            iSock.CancelRecv();
            User::WaitForRequest(st);
            return 0;
            }
        if (r != KErrNone)
            return -1;
        TBuf<64> h;
        from.Output(h);
        RsToUtf8(h, fromHost);
        return p.Length();
        }
    CRsSymbianPlatform& iPlat;
    RSocket iSock;
    TBool iOpen;
    };

// --------------------------------------------------------------------------
// platform

CRsSymbianPlatform::CRsSymbianPlatform(volatile TInt* aCancel)
    : iIap(0), iFsOpen(EFalse), iTimerOpen(EFalse), iSsOpen(EFalse), iConnOpen(EFalse),
      iCancel(aCancel), iLogOpen(EFalse), iLogTried(EFalse)
    {
    }

CRsSymbianPlatform::~CRsSymbianPlatform()
    {
    CloseNet();
    if (iLogOpen)
        iLog.Close();
    if (iTimerOpen)
        iTimer.Close();
    if (iFsOpen)
        iFs.Close();
    }

TInt CRsSymbianPlatform::Init()
    {
    TInt r = iFs.Connect();
    if (r != KErrNone)
        return r;
    iFsOpen = ETrue;
    r = iTimer.CreateLocal();
    if (r != KErrNone)
        return r;
    iTimerOpen = ETrue;
    return KErrNone;
    }

TBool CRsSymbianPlatform::ToName(const char* aPath, TFileName& aOut)
    {
    aOut.Zero();
    TPtrC8 p((const TUint8*)aPath, rs_strlen(aPath));
    if (p.Length() > 3 * KMaxFileName)
        return EFalse;
    return CnvUtfConverter::ConvertToUnicodeFromUtf8(aOut, p) == 0;
    }

TTime CRsSymbianPlatform::FromUnix(rs_i64 aSecs)
    {
    TTime epoch(TDateTime(1970, EJanuary, 0, 0, 0, 0, 0));
    return epoch + TTimeIntervalMicroSeconds((TInt64)aSecs * 1000000);
    }

rs_i64 CRsSymbianPlatform::ToUnix(const TTime& aTime)
    {
    TTime epoch(TDateTime(1970, EJanuary, 0, 0, 0, 0, 0));
    return (rs_i64)(aTime.MicroSecondsFrom(epoch).Int64() / 1000000);
    }

char CRsSymbianPlatform::Sep()
    {
    return '\\';
    }

int CRsSymbianPlatform::Stat(const char* path, rs_i64* size, rs_i64* mtime)
    {
    TFileName n;
    if (!ToName(path, n) || n.Length() == 0)
        return RS_NONE;
    while (n.Length() > 3 && n[n.Length() - 1] == '\\')
        n.SetLength(n.Length() - 1);
    if (n.Length() <= 3 && n.Length() >= 2 && n[1] == ':')
        {
        TInt drive;
        if (RFs::CharToDrive(n[0], drive) != KErrNone)
            return RS_NONE;
        TVolumeInfo vi;
        return iFs.Volume(vi, drive) == KErrNone ? RS_DIR : RS_NONE;
        }
    TEntry e;
    if (iFs.Entry(n, e) != KErrNone)
        return RS_NONE;
    if (size)
        *size = (rs_i64)e.iSize;
    if (mtime)
        *mtime = ToUnix(e.iModified);
    return e.IsDir() ? RS_DIR : RS_FILE;
    }

int CRsSymbianPlatform::ListDir(const char* path, RsDirSink& sink)
    {
    TFileName n;
    if (!ToName(path, n))
        return -1;
    if (n.Length() == 0 || n[n.Length() - 1] != '\\')
        {
        if (n.Length() >= KMaxFileName)
            return -1;
        n.Append('\\');
        }
    CDir* dir = 0;
    // one call returns names, sizes, dates and the directory flag: no stat
    // per file, which is what makes scanning a big Images folder quick
    if (iFs.GetDir(n, KEntryAttMaskSupported, ESortNone, dir) != KErrNone || !dir)
        return -1;
    RsStr name;
    for (TInt i = 0; i < dir->Count(); i++)
        {
        const TEntry& e = (*dir)[i];
        RsToUtf8(e.iName, name);
        sink.Entry(name.c(), e.IsDir() ? true : false, (rs_i64)e.iSize, ToUnix(e.iModified));
        }
    delete dir;
    return 0;
    }

RsFile* CRsSymbianPlatform::Open(const char* path, int mode)
    {
    TFileName n;
    if (!ToName(path, n))
        return 0;
    CRsFile* f = new CRsFile;
    if (!f)
        return 0;
    TInt r;
    if (mode == RS_READ)
        r = f->iFile.Open(iFs, n, EFileRead | EFileShareReadersOnly);
    else if (mode == RS_WRITE)
        r = f->iFile.Replace(iFs, n, EFileWrite | EFileShareExclusive);
    else
        {
        r = f->iFile.Open(iFs, n, EFileWrite | EFileShareExclusive);
        if (r == KErrNotFound)
            r = f->iFile.Create(iFs, n, EFileWrite | EFileShareExclusive);
        if (r == KErrNone)
            {
            TInt pos = 0;
            r = f->iFile.Seek(ESeekEnd, pos);
            }
        }
    if (r != KErrNone)
        {
        // RFile::Close on a handle that never opened is harmless
        delete f;
        return 0;
        }
    return f;
    }

int CRsSymbianPlatform::Remove(const char* path)
    {
    TFileName n;
    if (!ToName(path, n))
        return -1;
    return iFs.Delete(n) == KErrNone ? 0 : -1;
    }

int CRsSymbianPlatform::Rename(const char* from, const char* to)
    {
    TFileName a, b;
    if (!ToName(from, a) || !ToName(to, b))
        return -1;
    return iFs.Rename(a, b) == KErrNone ? 0 : -1;
    }

int CRsSymbianPlatform::MkDirs(const char* path)
    {
    TFileName n;
    if (!ToName(path, n))
        return -1;
    if (n.Length() == 0 || n[n.Length() - 1] != '\\')
        {
        if (n.Length() >= KMaxFileName)
            return -1;
        n.Append('\\');
        }
    TInt r = iFs.MkDirAll(n);
    return (r == KErrNone || r == KErrAlreadyExists) ? 0 : -1;
    }

int CRsSymbianPlatform::RmDir(const char* path)
    {
    TFileName n;
    if (!ToName(path, n))
        return -1;
    if (n.Length() == 0 || n[n.Length() - 1] != '\\')
        {
        if (n.Length() >= KMaxFileName)
            return -1;
        n.Append('\\');
        }
    return iFs.RmDir(n) == KErrNone ? 0 : -1;
    }

int CRsSymbianPlatform::SetMtime(const char* path, rs_i64 mtime)
    {
    TFileName n;
    if (!ToName(path, n))
        return -1;
    // file times are UTC on Symbian 9, like the Unix times on the wire
    return iFs.SetModified(n, FromUnix(mtime)) == KErrNone ? 0 : -1;
    }

rs_i64 CRsSymbianPlatform::Now()
    {
    TTime t;
    t.UniversalTime();
    return ToUnix(t);
    }

rs_i64 CRsSymbianPlatform::NowMs()
    {
    TTime t;
    t.UniversalTime();
    return (rs_i64)(t.Int64() / 1000);
    }

static void add2(RsStr& s, TInt v)
    {
    s.AddC((char)('0' + (v / 10) % 10));
    s.AddC((char)('0' + v % 10));
    }

void CRsSymbianPlatform::Stamp(RsStr& out)
    {
    TTime t;
    t.HomeTime();
    TDateTime d = t.DateTime();
    out.Clear();
    out.AddInt(d.Year());
    add2(out, d.Month() + 1);
    add2(out, d.Day() + 1);
    out.AddC('-');
    add2(out, d.Hour());
    add2(out, d.Minute());
    add2(out, d.Second());
    }

unsigned CRsSymbianPlatform::Random()
    {
    return (unsigned)Math::Random();
    }

TInt CRsSymbianPlatform::Wait(TRequestStatus& aStatus, TInt aTimeoutMs)
    {
    TInt waited = 0;
    for (;;)
        {
        if (aStatus != KRequestPending)
            return aStatus.Int();
        TRequestStatus ts;
        iTimer.After(ts, KSlice);
        User::WaitForRequest(aStatus, ts);
        if (ts == KRequestPending)
            {
            iTimer.Cancel();
            User::WaitForRequest(ts);
            }
        if (aStatus != KRequestPending)
            return aStatus.Int();
        waited += KSlice / 1000;
        if ((iCancel && *iCancel) || waited >= aTimeoutMs)
            return KErrTimedOut;
        }
    }

void CRsSymbianPlatform::CloseNet()
    {
    if (iConnOpen)
        {
        iConn.Close();
        iConnOpen = EFalse;
        }
    if (iSsOpen)
        {
        iSs.Close();
        iSsOpen = EFalse;
        }
    }

TInt CRsSymbianPlatform::EnsureNet(RsStr& aErr)
    {
    if (iConnOpen)
        return KErrNone;
    TInt r;
    if (!iSsOpen)
        {
        r = iSs.Connect();
        if (r != KErrNone)
            {
            aErr = "no network service";
            return r;
            }
        iSsOpen = ETrue;
        }
    r = iConn.Open(iSs);
    if (r != KErrNone)
        {
        aErr = "no network service";
        return r;
        }
    iConnOpen = ETrue;
    r = KErrNotFound;
    if (iIap)
        {
        // the access point picked last time, without asking again
        TCommDbConnPref pref;
        pref.SetIapId(iIap);
        pref.SetDialogPreference(ECommDbDialogPrefDoNotPrompt);
        r = iConn.Start(pref);
        if (r != KErrNone)
            {
            iConn.Close();
            r = iConn.Open(iSs);
            if (r != KErrNone)
                {
                iConnOpen = EFalse;
                aErr = "no network service";
                return r;
                }
            r = KErrNotFound;
            }
        }
    if (r != KErrNone)
        {
        TCommDbConnPref pref;
        pref.SetDialogPreference(ECommDbDialogPrefPrompt);
        r = iConn.Start(pref);
        }
    if (r != KErrNone)
        {
        iConn.Close();
        iConnOpen = EFalse;
        if (r == KErrCancel)
            aErr = "no access point chosen";
        else
            {
            aErr = "no Wi-Fi connection, error ";
            aErr.AddInt(r);
            }
        return r;
        }
    TUint32 id = 0;
    _LIT(KIapId, "IAP\\Id");
    if (iConn.GetIntSetting(KIapId, id) == KErrNone && id)
        iIap = id;
    return KErrNone;
    }

RsSocket* CRsSymbianPlatform::Connect(const char* host, int port, int timeoutSec, RsStr& err)
    {
    if (EnsureNet(err) != KErrNone)
        return 0;
    TBuf<128> h;
    RsToUnicode(host, h);
    TInetAddr addr;
    if (addr.Input(h) != KErrNone)
        {
        RHostResolver res;
        if (res.Open(iSs, KAfInet, KProtocolInetUdp, iConn) != KErrNone)
            {
            err = "no name service";
            return 0;
            }
        TNameEntry ne;
        TRequestStatus st;
        res.GetByName(h, ne, st);
        TInt r = Wait(st, 20000);
        if (r == KErrTimedOut && st == KRequestPending)
            {
            res.Cancel();
            User::WaitForRequest(st);
            }
        res.Close();
        if (r != KErrNone)
            {
            err = "unknown host";
            return 0;
            }
        addr = TInetAddr::Cast(ne().iAddr);
        }
    addr.SetPort(port);
    CRsSocket* s = new CRsSocket(*this);
    if (!s)
        {
        err = "out of memory";
        return 0;
        }
    if (s->iSock.Open(iSs, KAfInet, KSockStream, KProtocolInetTcp, iConn) != KErrNone)
        {
        delete s;
        err = "no socket";
        return 0;
        }
    s->iOpen = ETrue;
    TRequestStatus st;
    s->iSock.Connect(addr, st);
    TInt r = Wait(st, timeoutSec * 1000);
    if (r == KErrTimedOut && st == KRequestPending)
        {
        s->iSock.CancelConnect();
        User::WaitForRequest(st);
        }
    if (r != KErrNone)
        {
        delete s;
        if (r == KErrTimedOut)
            err = (iCancel && *iCancel) ? "stopped" : "no answer";
        else if (r == KErrCouldNotConnect)
            err = "refused, is retrosyncd running?";
        else
            {
            err = "error ";
            err.AddInt(r);
            }
        return 0;
        }
    s->iSock.SetOpt(KSoTcpNoDelay, KSolInetTcp, 1);
    return s;
    }

RsUdp* CRsSymbianPlatform::OpenUdp()
    {
    RsStr err;
    if (EnsureNet(err) != KErrNone)
        return 0;
    CRsUdp* u = new CRsUdp(*this);
    if (!u)
        return 0;
    if (u->iSock.Open(iSs, KAfInet, KSockDatagram, KProtocolInetUdp, iConn) != KErrNone)
        {
        delete u;
        return 0;
        }
    u->iOpen = ETrue;
    TInetAddr any(KInetAddrAny, 0);
    u->iSock.Bind(any);
    return u;
    }

// --------------------------------------------------------------------------
// log: E:\retrosync_log.txt (shared with the Python app), lines marked "N"

void CRsSymbianPlatform::OpenLog()
    {
    iLogTried = ETrue;
    _LIT(KLogE, "E:\\retrosync_log.txt");
    _LIT(KLogC, "C:\\Data\\retrosync_log.txt");
    const TDesC* names[2] = { &KLogE, &KLogC };
    for (TInt i = 0; i < 2; i++)
        {
        TInt r = iLog.Open(iFs, *names[i], EFileWrite | EFileShareAny);
        if (r == KErrNotFound)
            r = iLog.Create(iFs, *names[i], EFileWrite | EFileShareAny);
        if (r == KErrNone)
            {
            iLogOpen = ETrue;
            return;
            }
        }
    }

void CRsSymbianPlatform::Log(const char* msg)
    {
    if (!iLogTried)
        OpenLog();
    if (!iLogOpen)
        return;
    TTime t;
    t.HomeTime();
    TDateTime d = t.DateTime();
    RsStr line;
    add2(line, d.Hour());
    line.AddC(':');
    add2(line, d.Minute());
    line.AddC(':');
    add2(line, d.Second());
    line.Add(" N ").Add(msg).AddC('\n');
    TInt pos = 0;
    iLog.Seek(ESeekEnd, pos);
    iLog.Write(TPtrC8((const TUint8*)line.c(), line.Len()));
    }
