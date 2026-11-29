// RetroSync native: the sync thread.
#include "rsworker.h"
#include "rsplatform.h"

static void copy_c(char* aDst, TInt aMax, const char* aSrc)
    {
    TInt i = 0;
    while (aSrc[i] && i < aMax - 1)
        {
        aDst[i] = aSrc[i];
        i++;
        }
    if (aSrc[i])
        {
        // cut short: do not leave half a UTF-8 character at the end
        TInt j = i;
        while (j > 0 && (((unsigned char)aDst[j - 1]) & 0xC0) == 0x80)
            j--;
        if (j > 0)
            {
            unsigned char lead = (unsigned char)aDst[j - 1];
            TInt need = lead >= 0xF0 ? 4 : (lead >= 0xE0 ? 3 : (lead >= 0xC0 ? 2 : 1));
            if (i - (j - 1) < need)
                i = j - 1;
            }
        }
    aDst[i] = 0;
    }

class TRsWorkerCallbacks : public RsCallbacks
    {
public:
    TRsWorkerCallbacks(TRsShared& aShared) : iShared(aShared) {}
    bool Cancelled() { return iShared.iCancel != 0; }
    void Progress(const char* rel, int direction, rs_i64 fileDone, rs_i64 fileTotal,
                  rs_i64 done, rs_i64 total)
        {
        iShared.iLock.Wait();
        if (rel)
            copy_c(iShared.iFile, sizeof(iShared.iFile), rel);
        iShared.iDirection = direction;
        iShared.iFileDone = fileDone;
        iShared.iFileTotal = fileTotal;
        iShared.iDone = done;
        iShared.iTotal = total;
        iShared.iLock.Signal();
        }
    TRsShared& iShared;
    };

static void RunSync(TRsShared& aSh, CRsSymbianPlatform& aPlat)
    {
    const RsConfig& cfg = *aSh.iCfg;
    RsStr stateDir;
    cfg.StateDir(stateDir);
    TRsWorkerCallbacks cb(aSh);
    for (TInt i = 0; i < aSh.iFolderCount; i++)
        {
        TRsFolderResult& res = aSh.iRes[i];
        if (aSh.iCancel)
            {
            res.iState = ERsResStopped;
            copy_c(res.iText, sizeof(res.iText), "Stopped");
            continue;
            }
        TInt fi = aSh.iFolders[i];
        if (fi < 0 || fi >= cfg.folders.Count())
            continue;
        const RsFolder& fol = *cfg.folders[fi];
        aSh.iLock.Wait();
        aSh.iCurrent = i;
        aSh.iDone = aSh.iTotal = aSh.iFileDone = aSh.iFileTotal = 0;
        aSh.iDirection = RS_DIR_NONE;
        copy_c(aSh.iFile, sizeof(aSh.iFile), "");
        aSh.iLock.Signal();
        aPlat.Log((RsStr("sync ").Add(fol.name).Add(" -> ").Add(cfg.server)).c());
        RsSession s(aPlat, cfg.server.c(), cfg.port, cfg.key.c(), cfg.device.c(), fol,
                    stateDir.c(), &cb, cfg.chunk, 3);
        s.mirrorApproved = aSh.iApprove[i];
        TInt r = s.Run();
        res.iMirrorPending = s.stats.mirrorPending;
        res.iMirrorDeleted = s.stats.mirrorDeleted;
        RsStr text;
        if (r == RS_ECANCEL)
            {
            res.iState = ERsResStopped;
            text = "Stopped";
            aPlat.Log((RsStr("sync ").Add(fol.name).Add(" cancelled")).c());
            }
        else if (r != RS_OK)
            {
            res.iState = ERsResFail;
            text = "Failed: ";
            text.Add(s.error);
            aPlat.Log((RsStr("sync ").Add(fol.name).Add(" failed: ").Add(s.error)).c());
            }
        else
            {
            s.stats.Summary(text);
            if (aSh.iCancel)
                {
                res.iState = ERsResStopped;
                text = "Stopped";
                }
            else
                res.iState = s.stats.errors.Count() ? ERsResWarn : ERsResOk;
            aPlat.Log((RsStr("sync ").Add(fol.name).Add(res.iState == ERsResOk ? " ok: " :
                        " with errors: ").Add(text)).c());
            for (TInt e = 0; e < s.stats.errors.Count() && e < 5; e++)
                aPlat.Log((RsStr("  ").Add(s.stats.errors[e]->rel).Add(": ")
                          .Add(s.stats.errors[e]->msg)).c());
            }
        copy_c(res.iText, sizeof(res.iText), text.c());
        }
    }

static void RunFind(TRsShared& aSh, CRsSymbianPlatform& aPlat)
    {
    RsVec<RsStr> extra;
    if (!aSh.iCfg->server.Empty())
        extra.Append(aSh.iCfg->server);
    RsVec<RsServerInfo*> found;
    TRsWorkerCallbacks cb(aSh);
    rs_discover(aPlat, RS_DISCOVERY_PORT, 4000, &extra, found, &cb);
    aSh.iFoundCount = 0;
    for (TInt i = 0; i < found.Count(); i++)
        {
        if (aSh.iFoundCount < KRsMaxFound && !found[i]->host.Eq("127.0.0.1"))
            {
            TRsFound& f = aSh.iFound[aSh.iFoundCount++];
            copy_c(f.iName, sizeof(f.iName), found[i]->name.c());
            copy_c(f.iHost, sizeof(f.iHost), found[i]->host.c());
            f.iPort = found[i]->port;
            }
        delete found[i];
        }
    aPlat.Log((RsStr("discovery: ").AddInt(aSh.iFoundCount).Add(" server(s)")).c());
    }

static void RunProbe(TRsShared& aSh, CRsSymbianPlatform& aPlat)
    {
    const RsConfig& cfg = *aSh.iCfg;
    const char* folder = cfg.folders.Count() ? cfg.folders[0]->name.c() : "test";
    RsStr out;
    TInt r = rs_probe(aPlat, cfg.server.c(), cfg.port, cfg.key.c(), cfg.device.c(), folder, out);
    aSh.iProbeOk = r == RS_OK;
    copy_c(aSh.iProbe, sizeof(aSh.iProbe), out.c());
    aPlat.Log((RsStr("probe: ").Add(out)).c());
    }

static void WorkL(TRsShared& aSh)
    {
    // the engine never leaves; only the set-up here can
    CRsSymbianPlatform* plat = new CRsSymbianPlatform(&aSh.iCancel);
    if (!plat)
        User::Leave(KErrNoMemory);
    TInt r = plat->Init();
    if (r != KErrNone)
        {
        delete plat;
        User::Leave(r);
        }
    plat->iIap = aSh.iIap;
    if (aSh.iJob == ERsJobSync)
        RunSync(aSh, *plat);
    else if (aSh.iJob == ERsJobFind)
        RunFind(aSh, *plat);
    else
        RunProbe(aSh, *plat);
    aSh.iIapUsed = plat->iIap;
    delete plat;
    }

static TInt WorkerMain(TAny* aPtr)
    {
    TRsShared& sh = *(TRsShared*)aPtr;
    CTrapCleanup* tc = CTrapCleanup::New();
    if (!tc)
        return KErrNoMemory;
    TRAPD(err, WorkL(sh));
    sh.iLeave = err;
    delete tc;
    return KErrNone;
    }

// --------------------------------------------------------------------------

CRsWorker* CRsWorker::NewL(MRsWorkerObserver& aObserver)
    {
    CRsWorker* self = new (ELeave) CRsWorker(aObserver);
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
    }

CRsWorker::CRsWorker(MRsWorkerObserver& aObserver)
    : CActive(EPriorityStandard), iObserver(aObserver), iRunning(EFalse), iShared(0), iSerial(0)
    {
    CActiveScheduler::Add(this);
    }

void CRsWorker::ConstructL()
    {
    // zeroed memory first, then the constructors (RCriticalSection's sets
    // its own state, so it must run after the fill, not before)
    TAny* mem = User::AllocZL(sizeof(TRsShared));
    iShared = new (mem) TRsShared;
    User::LeaveIfError(iShared->iLock.CreateLocal());
    }

CRsWorker::~CRsWorker()
    {
    Shutdown();
    if (iShared)
        {
        iShared->iLock.Close();
        iShared->~TRsShared();
        User::Free(iShared);
        }
    }

void CRsWorker::StartL(TInt aJob)
    {
    if (iRunning)
        User::Leave(KErrInUse);
    TRsShared& sh = *iShared;
    sh.iJob = aJob;
    sh.iCancel = 0;
    sh.iCurrent = -1;
    sh.iDirection = RS_DIR_NONE;
    sh.iDone = sh.iTotal = sh.iFileDone = sh.iFileTotal = 0;
    sh.iFile[0] = 0;
    sh.iFoundCount = 0;
    sh.iProbe[0] = 0;
    sh.iProbeOk = 0;
    sh.iLeave = 0;
    sh.iIapUsed = sh.iIap;
    for (TInt i = 0; i < KRsMaxFolders; i++)
        {
        sh.iRes[i].iState = ERsResNone;
        sh.iRes[i].iText[0] = 0;
        sh.iRes[i].iMirrorPending = 0;
        sh.iRes[i].iMirrorDeleted = 0;
        }
    TBuf<24> name;
    name.Format(_L("RsWorker%d"), ++iSerial);
    // own heap (up to 8 MB for big file lists), 32 KB stack
    User::LeaveIfError(iThread.Create(name, WorkerMain, 0x8000, 0x10000, 0x800000, iShared));
    iThread.SetPriority(EPriorityLess);
    iThread.Logon(iStatus);
    SetActive();
    iRunning = ETrue;
    iThread.Resume();
    }

void CRsWorker::Stop()
    {
    if (iRunning)
        iShared->iCancel = 1;
    }

void CRsWorker::ReadProgress(TRsProgress& aOut)
    {
    TRsShared& sh = *iShared;
    sh.iLock.Wait();
    aOut.iCurrent = sh.iCurrent;
    aOut.iDirection = sh.iDirection;
    aOut.iDone = sh.iDone;
    aOut.iTotal = sh.iTotal;
    aOut.iFileDone = sh.iFileDone;
    aOut.iFileTotal = sh.iFileTotal;
    RsToUnicode(sh.iFile, aOut.iFile);
    sh.iLock.Signal();
    }

void CRsWorker::RunL()
    {
    iRunning = EFalse;
    iThread.Close();
    iObserver.WorkerDoneL();
    }

void CRsWorker::DoCancel()
    {
    iThread.LogonCancel(iStatus);
    }

void CRsWorker::Shutdown()
    {
    if (!iRunning)
        return;
    // on exit: ask the thread to stop and give it three seconds to save its
    // sync state, then end it
    iShared->iCancel = 1;
    Cancel();
    TRequestStatus st;
    iThread.Logon(st);
    RTimer t;
    if (t.CreateLocal() == KErrNone)
        {
        TRequestStatus ts;
        t.After(ts, 3000000);
        User::WaitForRequest(st, ts);
        if (ts == KRequestPending)
            {
            t.Cancel();
            User::WaitForRequest(ts);
            }
        t.Close();
        }
    if (st == KRequestPending)
        {
        iThread.Kill(KErrCancel);
        User::WaitForRequest(st);
        }
    iThread.Close();
    iRunning = EFalse;
    }
