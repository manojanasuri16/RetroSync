// RetroSync native: runs the portable engine in its own thread (own heap,
// own file server and socket sessions, lower priority than the UI), so the
// screen and the keys never wait for the network or the memory card.
#ifndef RSWORKER_H
#define RSWORKER_H

#include <e32base.h>
#include "rs_config.h"

const TInt KRsMaxFolders = 32;
const TInt KRsMaxFound = 8;

enum TRsJob { ERsJobSync, ERsJobFind, ERsJobProbe };
enum TRsResult { ERsResNone = 0, ERsResOk, ERsResWarn, ERsResFail, ERsResStopped };

struct TRsFolderResult
    {
    TInt iState;               // TRsResult
    char iText[160];           // UTF-8 summary, as on the Python app's screen
    TInt iMirrorPending;       // deleted on Android, waiting for the user's OK
    TInt iMirrorDeleted;       // moved to the phone's trash in this sync
    };

struct TRsFound
    {
    char iName[64];
    char iHost[48];
    TInt iPort;
    };

// Everything the two threads share. The UI fills the job part before the
// thread starts and does not touch the config until it has finished; the
// progress part is guarded by iLock; results are read after the thread exits.
class TRsShared
    {
public:
    // job
    TInt iJob;
    const RsConfig* iCfg;
    TInt iFolders[KRsMaxFolders];
    TInt iFolderCount;
    TUint32 iIap;
    TInt iApprove[KRsMaxFolders];  // per position: mirrored deletions the user OK'd
    volatile TInt iCancel;
    // progress
    RCriticalSection iLock;
    TInt iCurrent;             // position in iFolders, -1 before the first
    TInt iDirection;           // RS_DIR_*
    rs_i64 iDone;
    rs_i64 iTotal;
    rs_i64 iFileDone;
    rs_i64 iFileTotal;
    char iFile[200];
    // results
    TRsFolderResult iRes[KRsMaxFolders];
    TInt iFoundCount;
    TRsFound iFound[KRsMaxFound];
    char iProbe[200];
    TInt iProbeOk;
    TUint32 iIapUsed;
    TInt iLeave;
    };

class TRsProgress
    {
public:
    TInt iCurrent;
    TInt iDirection;
    rs_i64 iDone;
    rs_i64 iTotal;
    rs_i64 iFileDone;
    rs_i64 iFileTotal;
    TBuf<100> iFile;
    };

class MRsWorkerObserver
    {
public:
    virtual void WorkerDoneL() = 0;
    };

class CRsWorker : public CActive
    {
public:
    static CRsWorker* NewL(MRsWorkerObserver& aObserver);
    ~CRsWorker();
    TBool Busy() const { return iRunning; }
    TRsShared& Shared() { return *iShared; }
    void StartL(TInt aJob);    // fill Shared() first
    void Stop();
    void ReadProgress(TRsProgress& aOut);
private:
    CRsWorker(MRsWorkerObserver& aObserver);
    void ConstructL();
    void RunL();
    void DoCancel();
    void Shutdown();
    MRsWorkerObserver& iObserver;
    RThread iThread;
    TBool iRunning;
    TRsShared* iShared;
    TInt iSerial;
    };

#endif
