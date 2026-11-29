// RetroSync native: "Scan QR to pair" (see rsqrscan.h).
#include "rsqrscan.h"

#include <aknutils.h>
#include <bitdev.h>
#include <bitstd.h>
#include <eikenv.h>
#include <fbs.h>
#include <hal.h>
#include <imageconversion.h>

#include "rsplatform.h"

const TInt KScanSeconds = 60;          // then give up politely
const TInt KNoPictureSeconds = 15;     // camera reserved but no frame by then
const TInt KDecoderStack = 0x10000;    // quirc keeps ~10 KB on the stack in decode
const TInt KDecoderHeapMax = 0x600000; // 800x600 still: quirc ~1 MB + variant 0.5 MB
const TInt KMaxAttempts = 3;           // quirc passes per frame (see DecodeRobust)
const TInt KSlowMs = 1500;             // a decode longer than this is reported
const TInt KStuckMs = 20000;           // ... and one this long gets a new thread
const TInt KMaxRestarts = 2;
const TInt KDrawEveryMs = 90;          // preview at most ~11 times a second
const TInt KStillEveryMs = 3000;       // a still picture this often while nothing decodes
const TInt KStillMaxW = 800;           // stills are averaged down to this width at most

static void AddHex(RsStr& aStr, TUint32 aValue)
    {
    static const char hex[] = "0123456789abcdef";
    aStr.Add("0x");
    for (TInt s = 28; s >= 0; s -= 4)
        aStr.AddC(hex[(aValue >> s) & 15]);
    }

// --------------------------------------------------------------------------
// the decoder thread

struct TShared
    {
    RSemaphore iGo;            // UI -> thread: a frame is ready (or quit)
    TThreadId iUi;
    TRequestStatus* iStatus;   // thread -> UI: completed when decoded
    volatile TInt iQuit;
    TUint8* iGray;             // allocated by the UI thread, same process
    TInt iCap;
    TInt iW;
    TInt iH;
    TUint iJob;
    TInt iTickUs;
    char iOut[224];
    TInt iLen;
    TInt iMs;
    RsQrStats iStats;
    TInt iInitErr;             // set by the thread before its first decode
    };

static TInt DecoderMain(TAny* aPtr)
    {
    TShared& sh = *(TShared*)aPtr;
    CTrapCleanup* tc = CTrapCleanup::New();
    RThread ui;
    TInt uiErr = ui.Open(sh.iUi);
    if (uiErr != KErrNone)
        {
        // nobody could be told about a decode: end, the UI's logon sees it
        delete tc;
        return uiErr;
        }
    // own heap (RThread::Create below), so quirc's buffers never fragment
    // or exhaust the UI's heap
    RsQrDecoder* dec = new RsQrDecoder;
    sh.iInitErr = !tc ? KErrNoMemory : (!dec || !dec->Ok()) ? KErrNoMemory : KErrNone;
    for (;;)
        {
        sh.iGo.Wait();
        if (sh.iQuit)
            break;
        TInt len = KErrNoMemory;
        TUint32 t0 = User::NTickCount();
        if (dec && dec->Ok())
            len = dec->DecodeRobust(sh.iGray, sh.iW, sh.iH, sh.iW, sh.iOut, sizeof(sh.iOut),
                                    sh.iJob, KMaxAttempts, &sh.iStats);
        else
            Mem::FillZ(&sh.iStats, sizeof(sh.iStats));
        TUint32 t1 = User::NTickCount();
        sh.iMs = (TInt)((t1 - t0) * (TUint32)sh.iTickUs / 1000);
        sh.iLen = len < 0 ? KErrNoMemory : len;
        TRequestStatus* s = sh.iStatus;
        ui.RequestComplete(s, KErrNone);
        }
    delete dec;
    ui.Close();
    delete tc;
    return KErrNone;
    }

// hears when the decoder thread ends, for whatever reason
class CRsQrDecoder::CWatch : public CActive
    {
public:
    CWatch(CRsQrDecoder& aOwner) : CActive(EPriorityHigh), iOwner(aOwner)
        {
        CActiveScheduler::Add(this);
        }
    ~CWatch() { Cancel(); }
    void Start()
        {
        iOwner.iThread.Logon(iStatus);
        SetActive();
        }
private:
    void RunL() { iOwner.ThreadDied(); }
    void DoCancel() { iOwner.iThread.LogonCancel(iStatus); }
    CRsQrDecoder& iOwner;
    };

CRsQrDecoder* CRsQrDecoder::NewL(MObserver& aObserver)
    {
    CRsQrDecoder* self = new (ELeave) CRsQrDecoder(aObserver);
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
    }

CRsQrDecoder::CRsQrDecoder(MObserver& aObserver)
    : CActive(EPriorityStandard), iObserver(aObserver)
    {
    CActiveScheduler::Add(this);
    }

void CRsQrDecoder::ConstructL()
    {
    iTickUs = 1000;
    TInt period = 0;
    if (HAL::Get(HALData::ENanoTickPeriod, period) == KErrNone && period > 0)
        iTickUs = period;
    iShared = (TShared*)User::AllocZL(sizeof(TShared));
    iShared->iTickUs = iTickUs;
    iShared->iInitErr = KErrNone;
    User::LeaveIfError(iShared->iGo.CreateLocal(0));
    iShared->iUi = RThread().Id();
    static TInt serial = 0;
    TBuf<24> name;
    name.Format(_L("RsQrDecode%d"), ++serial);
    TInt err = iThread.Create(name, DecoderMain, KDecoderStack, 0x10000, KDecoderHeapMax,
                              iShared);
    if (err != KErrNone)
        {
        RsStr m("qr scan: decoder RThread::Create failed ");
        m.AddInt(err);
        iObserver.QrLog(m.c());
        User::Leave(err);
        }
    iThreadOpen = ETrue;
    iAlive = ETrue;
    iWatch = new (ELeave) CWatch(*this);
    iWatch->Start();
    // The same priority as the UI thread. It was EPriorityLess in 1.0.2:
    // Symbian schedules strictly by priority, and the viewfinder (camera
    // server, window server and our frame drawing, 16 frames a second)
    // left a lower thread next to no CPU, so the first decode never
    // finished (N82 log: 982 frames, 1 decode in 60 s). At equal priority
    // the decoder and the UI share the CPU round robin.
    iThread.SetPriority(EPriorityNormal);
    iThread.Resume();
    RsStr m("qr scan: decoder thread started (stack ");
    m.AddInt(KDecoderStack / 1024).Add(" KB, heap up to ").AddInt(KDecoderHeapMax / 1024)
        .Add(" KB, tick ").AddInt(iTickUs).Add(" us)");
    iObserver.QrLog(m.c());
    }

CRsQrDecoder::~CRsQrDecoder()
    {
    // the watch first (its logon must not outlive the thread handle, and a
    // thread we end ourselves is no news), then the decode, then the thread
    delete iWatch;
    iWatch = 0;
    Cancel();
    StopThread();
    if (iShared)
        {
        User::Free(iShared->iGray);
        iShared->iGo.Close();
        User::Free(iShared);
        }
    }

TUint8* CRsQrDecoder::Buffer(TInt aW, TInt aH)
    {
    if (!Idle() || aW <= 0 || aH <= 0)
        return 0;
    TInt need = aW * aH;
    if (need > iShared->iCap)
        {
        User::Free(iShared->iGray);
        iShared->iGray = (TUint8*)User::Alloc(need);
        iShared->iCap = iShared->iGray ? need : 0;
        if (!iShared->iGray)
            {
            iObserver.QrLog("qr scan: no memory for a frame buffer");
            return 0;
            }
        }
    iShared->iW = aW;
    iShared->iH = aH;
    return iShared->iGray;
    }

void CRsQrDecoder::Post(TBool aStill)
    {
    if (!Idle() || !iShared->iGray)
        return;
    iJobs++;
    iJob.iJob = iJobs;
    iJob.iW = iShared->iW;
    iJob.iH = iShared->iH;
    iJob.iStill = aStill;
    iShared->iJob = (TUint)iJobs;
    iStatus = KRequestPending;
    iShared->iStatus = &iStatus;
    iPostTick = User::NTickCount();
    SetActive();
    iShared->iGo.Signal();
    }

TInt CRsQrDecoder::BusyMs() const
    {
    if (!IsActive())
        return 0;
    return (TInt)((User::NTickCount() - iPostTick) * (TUint32)iTickUs / 1000);
    }

void CRsQrDecoder::RunL()
    {
    TInt status = iStatus.Int();
    if (status == KErrNone && iShared->iInitErr != KErrNone)
        {
        RsStr m("qr scan: decoder thread could not start: ");
        m.AddInt(iShared->iInitErr);
        iObserver.QrLog(m.c());
        }
    iJob.iMs = iShared->iMs;
    iJob.iStats = iShared->iStats;
    TInt len = status == KErrNone ? iShared->iLen : status;
    if (len == 0 && !iAlive)
        len = KErrDied;        // answered, then ended: a new thread is needed
    iObserver.QrDecodedL(iShared->iOut, len, iJob);
    }

void CRsQrDecoder::DoCancel()
    {
    // the thread finishes the frame it is on, sees the quit flag and ends;
    // after that nobody else can complete iStatus
    StopThread();
    if (iStatus == KRequestPending)
        {
        TRequestStatus* s = &iStatus;
        User::RequestComplete(s, KErrCancel);
        }
    }

void CRsQrDecoder::ThreadDied()
    {
    iAlive = EFalse;
    RsStr m("qr scan: decoder thread ended: ");
    TExitType t = iThread.ExitType();
    m.Add(t == EExitKill ? "kill " : t == EExitTerminate ? "terminate " :
          t == EExitPanic ? "panic " : "pending ");
    TExitCategoryName cat = iThread.ExitCategory();
    TBuf8<KMaxExitCategoryName + 1> cat8;
    cat8.Copy(cat);
    m.Add((const char*)cat8.PtrZ()).AddC(' ').AddInt(iThread.ExitReason());
    iObserver.QrLog(m.c());
    if (IsActive())
        {
        if (iStatus == KRequestPending)
            {
            // the thread cannot answer any more: answer for it (RunL then
            // tells the observer)
            TRequestStatus* s = &iStatus;
            User::RequestComplete(s, KErrDied);
            }
        return;
        }
    // idle: tell the observer now. It may delete this decoder, so nothing
    // after this call touches a member
    TRAP_IGNORE(iObserver.QrDecodedL(iShared->iOut, KErrDied, iJob));
    }

void CRsQrDecoder::StopThread()
    {
    if (!iThreadOpen)
        return;
    iThreadOpen = EFalse;
    iAlive = EFalse;
    iShared->iQuit = 1;
    iShared->iGo.Signal();
    TRequestStatus st;
    iThread.Logon(st);
    if (st == KRequestPending)
        {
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
        }
    iThread.Close();
    }

// --------------------------------------------------------------------------
// JPEG / EXIF stills -> a bitmap (only used when the camera gives no bitmap
// stills), averaged down by the decoder to at most KStillMaxW wide

class CRsQrScanView::CJpeg : public CActive
    {
public:
    CJpeg(CRsQrScanView& aOwner) : CActive(EPriorityStandard), iOwner(aOwner)
        {
        CActiveScheduler::Add(this);
        }
    ~CJpeg()
        {
        Cancel();
        Reset();
        }
    TBool Busy() const { return IsActive(); }
    // takes aData
    void StartL(HBufC8* aData)
        {
        Reset();
        iData = aData;
        iDec = CImageDecoder::DataNewL(CEikonEnv::Static()->FsSession(), *iData);
        TSize s = iDec->FrameInfo(0).iOverallSizeInPixels;
        TInt k = 0;
        while (k < 3 && (s.iWidth >> k) > KStillMaxW)
            k++;
        TInt d = 1 << k;
        TSize t((s.iWidth + d - 1) / d, (s.iHeight + d - 1) / d);
        iBmp = new (ELeave) CFbsBitmap;
        User::LeaveIfError(iBmp->Create(t, EColor64K));
        iDec->Convert(&iStatus, *iBmp);
        SetActive();
        }
private:
    void Reset()
        {
        delete iDec;
        iDec = 0;
        delete iBmp;
        iBmp = 0;
        delete iData;
        iData = 0;
        }
    void RunL()
        {
        CFbsBitmap* b = iBmp;
        iBmp = 0;
        TInt err = iStatus.Int();
        Reset();
        iOwner.StillBitmapReady(b, err);   // takes b
        }
    void DoCancel()
        {
        if (iDec)
            iDec->Cancel();
        }
    CRsQrScanView& iOwner;
    CImageDecoder* iDec;
    CFbsBitmap* iBmp;
    HBufC8* iData;
    };

// --------------------------------------------------------------------------
// the scan screen

CRsQrScanView* CRsQrScanView::NewL(const TRect& aRect, MRsQrScanObserver& aObserver,
                                   CRsSymbianPlatform& aPlat)
    {
    CRsQrScanView* self = new (ELeave) CRsQrScanView(aObserver, aPlat);
    CleanupStack::PushL(self);
    self->ConstructL(aRect);
    CleanupStack::Pop(self);
    return self;
    }

CRsQrScanView::CRsQrScanView(MRsQrScanObserver& aObserver, CRsSymbianPlatform& aPlat)
    : iObserver(aObserver), iPlat(aPlat), iResult(KErrCancel)
    {
    }

void CRsQrScanView::ConstructL(const TRect& aRect)
    {
    CreateWindowL();
    iFont = AknLayoutUtils::FontFromId(EAknLogicalFontPrimarySmallFont);
    iSmall = AknLayoutUtils::FontFromId(EAknLogicalFontSecondaryFont);
    iTicker = CPeriodic::NewL(CActive::EPriorityStandard);
    iFinish = new (ELeave) CAsyncCallBack(TCallBack(FinishCb, this), CActive::EPriorityHigh);
    iJpeg = new (ELeave) CJpeg(*this);
    iTickUs = 1000;
    TInt period = 0;
    if (HAL::Get(HALData::ENanoTickPeriod, period) == KErrNone && period > 0)
        iTickUs = period;
    iHint.Copy(_L("Starting the camera..."));
    SetRect(aRect);
    ActivateL();
    }

CRsQrScanView::~CRsQrScanView()
    {
    Stop();
    delete iJpeg;
    delete iPendingStill;
    delete iFinish;
    delete iTicker;
    delete iShowGc;
    delete iShowDev;
    delete iShow;
    User::Free(iLine);
    }

TUint32 CRsQrScanView::NowMs() const
    {
    return (TUint32)(((TUint64)User::NTickCount() * (TUint32)iTickUs) / 1000);
    }

void CRsQrScanView::Log(const char* aMsg)
    {
    iPlat.Log(aMsg);
    }

void CRsQrScanView::QrLog(const char* aMsg)
    {
    iPlat.Log(aMsg);
    }

void CRsQrScanView::LogInt(const char* aMsg, TInt aValue)
    {
    RsStr m(aMsg);
    m.AddInt(aValue);
    iPlat.Log(m.c());
    }

TBool CRsQrScanView::StartDecoder()
    {
    delete iDecoder;
    iDecoder = 0;
    TRAPD(err, iDecoder = CRsQrDecoder::NewL(*this));
    if (err != KErrNone)
        {
        LogInt("qr scan: decoder thread failed ", err);
        iDecoder = 0;
        return EFalse;
        }
    return ETrue;
    }

TInt CRsQrScanView::Start()
    {
    TInt n = CCamera::CamerasAvailable();
    LogInt("qr scan: cameras ", n);
    if (n < 1)
        return KErrNotFound;
    if (!StartDecoder())
        return KErrNoMemory;
    // camera 0 is the main (back) camera on every S60 phone
    TRAPD(err, iCam = CCamera::NewL(*this, 0));
    if (err != KErrNone || !iCam)
        {
        LogInt("qr scan: CCamera::NewL failed ", err);
        return err ? err : KErrNotFound;
        }
    iCam->Reserve();
    iTicker->Start(1000000, 1000000, TCallBack(TickCb, this));
    return KErrNone;
    }

void CRsQrScanView::Stop()
    {
    if (iTicker)
        iTicker->Cancel();
    if (iJpeg)
        iJpeg->Cancel();
    // the decoder first: its thread may still read the last frame
    TInt jobs = iDecoder ? iDecoder->Jobs() : 0;
    delete iDecoder;
    iDecoder = 0;
    if (iCam)
        {
        if (iCapturing)
            iCam->CancelCaptureImage();
        iCapturing = EFalse;
        CloseFocus();
        if (iViewFinder)
            iCam->StopViewFinder();
        if (iPowered)
            iCam->PowerOff();
        if (iReserved)
            iCam->Release();
        delete iCam;
        iCam = 0;
        iViewFinder = iPowered = iReserved = EFalse;
        RsStr m("qr scan: camera released after ");
        m.AddInt(iSeconds).Add(" s, ").AddInt(iFrames).Add(" frames, ").AddInt(jobs)
            .Add(" sent to the decoder, ").AddInt(iDecodes).Add(" decoded (")
            .AddInt(iSeenFrames).Add(" with a code candidate), ").AddInt(iDropped)
            .Add(" dropped as busy, ").AddInt(iStills).Add(" stills; decode avg ")
            .AddInt(iDecodes ? iTotalMs / iDecodes : 0).Add(" ms, max ").AddInt(iMaxMs)
            .Add(" ms");
        Log(m.c());
        }
    CloseFocus();
    }

void CRsQrScanView::ReserveComplete(TInt aError)
    {
    if (iDone)
        return;
    if (aError != KErrNone)
        {
        LogInt("qr scan: reserve failed ", aError);
        Finish(aError == KErrAccessDenied ? KErrInUse : aError);
        return;
        }
    iReserved = ETrue;
    iCam->PowerOn();
    }

void CRsQrScanView::PowerOnComplete(TInt aError)
    {
    if (iDone)
        return;
    if (aError != KErrNone)
        {
        LogInt("qr scan: power on failed ", aError);
        Finish(aError);
        return;
        }
    iPowered = ETrue;
    TRAP_IGNORE(iCam->SetExposureL(CCamera::EExposureAuto));
    TRAP_IGNORE(iCam->SetWhiteBalanceL(CCamera::EWBAuto));
    TRAP_IGNORE(iCam->SetFlashL(CCamera::EFlashNone));
    TCameraInfo info;
    iCam->CameraInfo(info);
    LogCameraInfo(info);
    if (!(info.iOptionsSupported & TCameraInfo::EViewFinderBitmapsSupported))
        {
        Log("qr scan: no bitmap viewfinder");
        Finish(KErrNotSupported);
        return;
        }
    SetUpFocus();
    PrepareStills(info);
    // VGA if the camera gives it (twice the detail of QVGA); Tick() goes
    // back to QVGA when that makes the viewfinder too slow
    TRAPD(err, StartViewFinderL(TSize(640, 480)));
    if (err != KErrNone)
        {
        LogInt("qr scan: VGA viewfinder failed ", err);
        TRAP(err, StartViewFinderL(TSize(320, 240)));
        }
    if (err != KErrNone)
        {
        LogInt("qr scan: viewfinder failed ", err);
        Finish(err);
        }
    }

void CRsQrScanView::LogCameraInfo(const TCameraInfo& aInfo)
    {
    RsStr m("qr scan: camera options ");
    AddHex(m, aInfo.iOptionsSupported);
    m.Add(", image formats ");
    AddHex(m, aInfo.iImageFormatsSupported);
    m.Add(", ").AddInt(aInfo.iNumImageSizesSupported).Add(" image sizes, orientation ")
        .AddInt(aInfo.iOrientation).Add(", digital zoom 0..").AddInt(aInfo.iMaxDigitalZoom);
    Log(m.c());
    static const CCamera::TFormat formats[] =
        {
        CCamera::EFormatFbsBitmapColor64K, CCamera::EFormatFbsBitmapColor16M,
        CCamera::EFormatFbsBitmapColor16MU, CCamera::EFormatYUV420Planar,
        CCamera::EFormatExif, CCamera::EFormatJpeg
        };
    static const char* const names[] = {"bmp64K", "bmp16M", "bmp16MU", "yuv420p", "exif",
                                        "jpeg"};
    for (TUint f = 0; f < sizeof(formats) / sizeof(formats[0]); f++)
        {
        if (!(aInfo.iImageFormatsSupported & formats[f]))
            continue;
        RsStr s("qr scan: stills ");
        s.Add(names[f]).AddC(':');
        for (TInt i = 0; i < aInfo.iNumImageSizesSupported && i < 10; i++)
            {
            TSize z;
            iCam->EnumerateCaptureSizes(z, i, formats[f]);
            s.AddC(' ').AddInt(z.iWidth).AddC('x').AddInt(z.iHeight);
            }
        Log(s.c());
        }
    }

// ---- focus: ECam advanced settings (CCamera::CCameraAdvancedSettings),
// looked up at run time. Linking ecamadvsettings.lib would tie the exe to a
// DLL that FP1 phones may lack ("unable to start"), so the DLL is loaded
// with RLibrary and its exports called by ordinal. Ordinals from the FP2
// SDK's ecamadvsettings{000a0000}.dso; they are in the alphabetically
// frozen first 167 exports, which the FP1 emulator DLL's export count
// matches. NewL leaves with KErrNotSupported when the camera plug-in has
// no advanced settings, and then nothing else is called.

const TInt KAdvOrdNewL = 64;                   // NewL(CCamera&)
const TInt KAdvOrdSetFocusMode = 26;
const TInt KAdvOrdSetFocusRange = 28;
const TInt KAdvOrdSetAutoFocusType = 42;
const TInt KAdvOrdSupportedFocusModes = 120;
const TInt KAdvOrdSupportedFocusRanges = 125;
const TInt KAdvOrdSupportedAutoFocusTypes = 139;
const TUint32 KAdvDllUid3 = 0x1020E76B;
// the values of TFocusMode, TFocusRange, TAutoFocusType
const TInt KFocusModeAuto = 0x01;
const TInt KFocusRangeAuto = 0x00;
const TInt KFocusRangeMacro = 0x01;
const TInt KAutoFocusOff = 0x00;
const TInt KAutoFocusSingle = 0x01;
const TInt KAutoFocusContinuous = 0x02;

typedef CBase* (*TAdvNewL)(CCamera&);
typedef TInt (*TAdvGet)(const CBase*);
typedef void (*TAdvSet)(CBase*, TInt);

void CRsQrScanView::SetUpFocus()
    {
    TInt err = iAdvLib.Load(_L("ecamadvsettings.dll"));
    if (err != KErrNone)
        {
        LogInt("qr scan: focus: no ecamadvsettings.dll ", err);
        return;
        }
    iAdvLibOpen = ETrue;
    if (iAdvLib.Type()[2].iUid != (TInt)KAdvDllUid3)
        {
        RsStr m("qr scan: focus: ecamadvsettings.dll has UID3 ");
        AddHex(m, iAdvLib.Type()[2].iUid);
        Log(m.Add(", not used").c());
        CloseFocus();
        return;
        }
    TAdvNewL newL = (TAdvNewL)iAdvLib.Lookup(KAdvOrdNewL);
    TAdvGet modesF = (TAdvGet)iAdvLib.Lookup(KAdvOrdSupportedFocusModes);
    TAdvGet rangesF = (TAdvGet)iAdvLib.Lookup(KAdvOrdSupportedFocusRanges);
    TAdvGet typesF = (TAdvGet)iAdvLib.Lookup(KAdvOrdSupportedAutoFocusTypes);
    TAdvSet setMode = (TAdvSet)iAdvLib.Lookup(KAdvOrdSetFocusMode);
    TAdvSet setRange = (TAdvSet)iAdvLib.Lookup(KAdvOrdSetFocusRange);
    TAdvSet setType = (TAdvSet)iAdvLib.Lookup(KAdvOrdSetAutoFocusType);
    if (!newL || !modesF || !rangesF || !typesF || !setMode || !setRange || !setType)
        {
        Log("qr scan: focus: ecamadvsettings.dll lacks the exports, not used");
        CloseFocus();
        return;
        }
    CBase* adv = 0;
    TRAP(err, adv = newL(*iCam));
    if (err != KErrNone || !adv)
        {
        LogInt("qr scan: focus: advanced settings not supported by this camera ", err);
        CloseFocus();
        return;
        }
    iAdv = adv;
    TInt modes = 0, ranges = 0, types = 0;
    TRAP(err, modes = modesF(iAdv); ranges = rangesF(iAdv); types = typesF(iAdv));
    RsStr m("qr scan: focus: advanced settings, modes ");
    AddHex(m, modes);
    m.Add(", ranges ");
    AddHex(m, ranges);
    m.Add(", AF types ");
    AddHex(m, types);
    if (err != KErrNone)
        m.Add(", query failed ").AddInt(err);
    if (!(modes & KFocusModeAuto) || !(types & (KAutoFocusSingle | KAutoFocusContinuous)))
        {
        Log(m.Add("; no autofocus, not used").c());
        return;
        }
    TInt range = (ranges & KFocusRangeMacro) ? KFocusRangeMacro : KFocusRangeAuto;
    TRAP(err, setMode(iAdv, KFocusModeAuto); setRange(iAdv, range));
    if (types & KAutoFocusContinuous)
        {
        TRAP(err, setType(iAdv, KAutoFocusContinuous));
        m.Add("; using auto, ").Add(range == KFocusRangeMacro ? "macro" : "auto range")
            .Add(", continuous AF");
        }
    else
        {
        TRAP(err, setType(iAdv, KAutoFocusSingle));
        iAfSingle = ETrue;
        m.Add("; using auto, ").Add(range == KFocusRangeMacro ? "macro" : "auto range")
            .Add(", single AF every 3 s");
        }
    if (err != KErrNone)
        m.Add(" (set failed ").AddInt(err).AddC(')');
    iFocusOk = err == KErrNone;
    Log(m.c());
    }

void CRsQrScanView::Refocus()
    {
    if (!iAdv || !iAfSingle || !iFocusOk)
        return;
    TAdvSet setType = (TAdvSet)iAdvLib.Lookup(KAdvOrdSetAutoFocusType);
    if (!setType)
        return;
    // off and on again starts a new single-shot focus
    TRAP_IGNORE(setType(iAdv, KAutoFocusOff); setType(iAdv, KAutoFocusSingle));
    }

void CRsQrScanView::CloseFocus()
    {
    delete iAdv;               // CBase: virtual destructor, from the DLL
    iAdv = 0;
    iFocusOk = EFalse;
    if (iAdvLibOpen)
        {
        iAdvLib.Close();
        iAdvLibOpen = EFalse;
        }
    }

// ---- stills: a real picture every few seconds. Bigger and usually
// sharper than the viewfinder (on the N82 the viewfinder is soft at
// 15-25 cm). Raw bitmaps are preferred; EXIF / JPEG go through the ICL.

void CRsQrScanView::PrepareStills(const TCameraInfo& aInfo)
    {
    if (!(aInfo.iOptionsSupported & TCameraInfo::EImageCaptureSupported))
        {
        Log("qr scan: stills: not supported");
        return;
        }
    static const CCamera::TFormat prefer[] =
        {
        CCamera::EFormatFbsBitmapColor64K, CCamera::EFormatFbsBitmapColor16M,
        CCamera::EFormatFbsBitmapColor16MU, CCamera::EFormatExif, CCamera::EFormatJpeg
        };
    for (TUint f = 0; f < sizeof(prefer) / sizeof(prefer[0]); f++)
        {
        CCamera::TFormat fmt = prefer[f];
        if (!(aInfo.iImageFormatsSupported & fmt))
            continue;
        TBool jpeg = fmt == CCamera::EFormatExif || fmt == CCamera::EFormatJpeg;
        // the biggest size up to 1280 wide (bitmaps) or 1600 (JPEG, decoded
        // at 1/2); else the smallest one bigger than that
        TInt maxW = jpeg ? 1600 : 1280;
        TInt best = -1, bestW = 0, over = -1, overW = 0;
        for (TInt i = 0; i < aInfo.iNumImageSizesSupported; i++)
            {
            TSize z;
            iCam->EnumerateCaptureSizes(z, i, fmt);
            if (z.iWidth < 320 || z.iHeight < 240)
                continue;
            if (z.iWidth <= maxW && z.iWidth > bestW)
                {
                best = i;
                bestW = z.iWidth;
                }
            if (z.iWidth > maxW && (over < 0 || z.iWidth < overW))
                {
                over = i;
                overW = z.iWidth;
                }
            }
        if (best < 0)
            best = over;
        if (best < 0)
            continue;
        TRAPD(err, iCam->PrepareImageCaptureL(fmt, best));
        TSize z;
        iCam->EnumerateCaptureSizes(z, best, fmt);
        RsStr m("qr scan: stills: ");
        m.Add(fmt == CCamera::EFormatFbsBitmapColor64K ? "bmp64K" :
              fmt == CCamera::EFormatFbsBitmapColor16M ? "bmp16M" :
              fmt == CCamera::EFormatFbsBitmapColor16MU ? "bmp16MU" :
              fmt == CCamera::EFormatExif ? "exif" : "jpeg");
        m.AddC(' ').AddInt(z.iWidth).AddC('x').AddInt(z.iHeight);
        if (err != KErrNone)
            {
            Log(m.Add(": prepare failed ").AddInt(err).c());
            continue;
            }
        Log(m.Add(" every 3 s while nothing decodes").c());
        iStillFormat = fmt;
        iStillSizeIndex = best;
        iStillSize = z;
        iStillsReady = ETrue;
        return;
        }
    Log("qr scan: stills: no usable format, viewfinder only");
    }

void CRsQrScanView::MaybeCaptureStill()
    {
    if (!iStillsReady || iCapturing || iDone || !iCam || iPendingStill || iJpeg->Busy())
        return;
    if (iFrames < 10 || !iDecoder || !iDecoder->Idle())
        return;                            // aim first; and let the decoder catch up
    TUint32 now = NowMs();
    if (iLastStill && now - iLastStill < (TUint32)KStillEveryMs)
        return;
    iCapturing = ETrue;
    iLastStill = now;
    iHint.Copy(_L("Hold steady, focusing..."));
    iHintSeconds = 2;
    iCam->CaptureImage();
    }

void CRsQrScanView::ImageReady(CFbsBitmap* aBitmap, HBufC8* aData, TInt aError)
    {
    iCapturing = EFalse;
    iLastStill = NowMs();
    if (iDone)
        {
        delete aBitmap;
        delete aData;
        return;
        }
    if (aError != KErrNone || (!aBitmap && !aData))
        {
        delete aBitmap;
        delete aData;
        LogInt("qr scan: still failed ", aError);
        if (++iStillErrors >= 3)
            {
            Log("qr scan: stills: three failures, viewfinder only from now on");
            iStillsReady = EFalse;
            }
        return;
        }
    iStillErrors = 0;
    if (aBitmap)
        {
        delete aData;
        StillBitmapReady(aBitmap, KErrNone);
        return;
        }
    TRAPD(err, iJpeg->StartL(aData));      // takes aData
    if (err != KErrNone)
        {
        LogInt("qr scan: still JPEG decode failed ", err);
        if (++iStillErrors >= 3)
            iStillsReady = EFalse;
        }
    }

void CRsQrScanView::StillBitmapReady(CFbsBitmap* aBitmap, TInt aError)
    {
    if (aError != KErrNone || !aBitmap || iDone)
        {
        if (aError != KErrNone)
            LogInt("qr scan: still JPEG decode failed ", aError);
        delete aBitmap;
        return;
        }
    iStills++;
    if (iStills <= 2)
        {
        RsStr m("qr scan: still ");
        TSize s = aBitmap->SizeInPixels();
        m.AddInt(s.iWidth).AddC('x').AddInt(s.iHeight).Add(" mode ").AddInt(aBitmap->DisplayMode());
        Log(m.c());
        }
    // the decoder takes it as soon as it is free (stills come first)
    delete iPendingStill;
    iPendingStill = aBitmap;
    if (iDecoder && iDecoder->Idle() && Feed(*iPendingStill, ETrue))
        {
        delete iPendingStill;
        iPendingStill = 0;
        }
    }

void CRsQrScanView::StartViewFinderL(TSize aSize)
    {
    TSize size = aSize;
    iCam->StartViewFinderBitmapsL(size);
    iViewFinder = ETrue;
    iVfSize = size;
    RsStr v("qr scan: viewfinder ");
    v.AddInt(size.iWidth).AddC('x').AddInt(size.iHeight).Add(" (asked ")
        .AddInt(aSize.iWidth).AddC('x').AddInt(aSize.iHeight).AddC(')');
    Log(v.c());
    iLastFrame = NowMs();
    iFramesAt5s = iFrames;
    iHint.Copy(_L("Point the camera at the QR code"));
    }

void CRsQrScanView::ViewFinderFrameReady(CFbsBitmap& aFrame)
    {
    if (iDone)
        return;
    iFrames++;
    TUint32 now = NowMs();
    iLastFrame = now;
    if (iFrames == 1)
        {
        RsStr m("qr scan: first frame ");
        TSize s = aFrame.SizeInPixels();
        m.AddInt(s.iWidth).AddC('x').AddInt(s.iHeight).Add(" mode ").AddInt(aFrame.DisplayMode());
        Log(m.c());
        }
    if (iDecoder && iDecoder->Idle())
        {
        if (iPendingStill)
            {
            if (Feed(*iPendingStill, ETrue))
                {
                delete iPendingStill;
                iPendingStill = 0;
                }
            }
        else
            Feed(aFrame, EFalse);
        }
    else
        iDropped++;
    // the preview at a bounded rate: drawing every frame cost the decoder
    // its CPU time
    if (now - iLastDraw >= (TUint32)KDrawEveryMs || iFrames == 1)
        {
        iLastDraw = now;
        Show(aFrame);
        DrawNow();
        }
    }

void CRsQrScanView::FrameBufferReady(MFrameBuffer* aFrameBuffer, TInt)
    {
    if (aFrameBuffer)
        aFrameBuffer->Release();
    }

// a frame or still -> luminance for the decoder thread, when it is free
TBool CRsQrScanView::Feed(CFbsBitmap& aFrame, TBool aStill)
    {
    if (!iDecoder || !iDecoder->Idle())
        return EFalse;
    TSize s = aFrame.SizeInPixels();
    if (s.iWidth < 21 || s.iHeight < 21)
        return EFalse;
    TInt maxW = aStill ? KStillMaxW : 800;
    TInt step = 1;
    while (s.iWidth / step > maxW)
        step++;
    TInt gw = s.iWidth / step;
    TInt gh = s.iHeight / step;
    TUint8* gray = iDecoder->Buffer(gw, gh);
    if (!gray)
        return EFalse;
    TDisplayMode dm = aFrame.DisplayMode();
    TInt fmt = -1;
    if (dm == EColor64K)
        fmt = RS_PIX_RGB565;
    else if (dm == EColor4K)
        fmt = RS_PIX_RGB444;
    else if (dm == EColor16M)
        fmt = RS_PIX_BGR24;
    else if (dm == EColor16MU || dm == EColor16MA)
        fmt = RS_PIX_BGRX32;
    if (fmt >= 0)
        {
        TInt stride = CFbsBitmap::ScanLineLength(s.iWidth, dm);
        aFrame.LockHeap();
        rs_qr_to_gray(aFrame.DataAddress(), fmt, s.iWidth, s.iHeight, stride, step, gray);
        aFrame.UnlockHeap();
        }
    else
        {
        // anything else: let the font and bitmap server convert, row by row
        if (iLineCap < s.iWidth)
            {
            User::Free(iLine);
            iLine = (TUint8*)User::Alloc(s.iWidth);
            iLineCap = iLine ? s.iWidth : 0;
            if (!iLine)
                return EFalse;
            }
        for (TInt y = 0; y < gh; y++)
            {
            TPtr8 row(iLine, s.iWidth);
            aFrame.GetScanLine(row, TPoint(0, y * step), s.iWidth, EGray256);
            TUint8* out = gray + y * gw;
            for (TInt x = 0; x < gw; x++)
                out[x] = iLine[x * step];
            }
        }
    iDecoder->Post(aStill);
    return ETrue;
    }

// the frame, scaled once into our own bitmap
void CRsQrScanView::Show(CFbsBitmap& aFrame)
    {
    TSize fs = aFrame.SizeInPixels();
    if (fs.iWidth <= 0 || fs.iHeight <= 0)
        return;
    TRect area(Rect().iTl, TSize(Rect().Width(), iTextTop - Rect().iTl.iY));
    // fit, keeping the aspect ratio
    TInt w = area.Width();
    TInt h = w * fs.iHeight / fs.iWidth;
    if (h > area.Height())
        {
        h = area.Height();
        w = h * fs.iWidth / fs.iHeight;
        }
    if (w <= 0 || h <= 0)
        return;
    if (!iShow || iShow->SizeInPixels() != TSize(w, h))
        {
        delete iShowGc;
        iShowGc = 0;
        delete iShowDev;
        iShowDev = 0;
        delete iShow;
        iShow = 0;
        iHaveFrame = EFalse;
        iShow = new CFbsBitmap;
        if (!iShow || iShow->Create(TSize(w, h), iEikonEnv->ScreenDevice()->DisplayMode()) !=
            KErrNone)
            {
            delete iShow;
            iShow = 0;
            return;
            }
        TRAPD(err, iShowDev = CFbsBitmapDevice::NewL(iShow));
        if (err == KErrNone)
            err = iShowDev->CreateContext(iShowGc);
        if (err != KErrNone)
            {
            delete iShowDev;
            iShowDev = 0;
            iShowGc = 0;
            delete iShow;
            iShow = 0;
            return;
            }
        }
    iPreview = TRect(TPoint(area.iTl.iX + (area.Width() - w) / 2,
                            area.iTl.iY + (area.Height() - h) / 2), TSize(w, h));
    iShowGc->DrawBitmap(TRect(TPoint(0, 0), TSize(w, h)), &aFrame);
    iHaveFrame = ETrue;
    }

void CRsQrScanView::Layout()
    {
    TInt lh = iFont ? iFont->HeightInPixels() + 4 : 16;
    TInt sh = iSmall ? iSmall->HeightInPixels() + 3 : 14;
    iTextTop = Rect().iBr.iY - lh - 2 * sh - 4;
    }

void CRsQrScanView::SizeChanged()
    {
    Layout();
    iHaveFrame = EFalse;       // the next frame is scaled to the new size
    }

void CRsQrScanView::Draw(const TRect& /*aRect*/) const
    {
    CWindowGc& gc = SystemGc();
    TRect r = Rect();
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(KRgbBlack);
    gc.DrawRect(r);
    TRect p = iPreview;
    if (iShow && iHaveFrame)
        gc.BitBlt(p.iTl, iShow);
    else
        p = TRect(r.iTl, TSize(r.Width(), iTextTop - r.iTl.iY));
    // aiming marks: the corners of a centred square, 60% of the short side
    gc.SetBrushStyle(CGraphicsContext::ENullBrush);
    gc.SetPenStyle(CGraphicsContext::ESolidPen);
    gc.SetPenColor(TRgb(0x40, 0xd0, 0x60));
    gc.SetPenSize(TSize(2, 2));
    TInt side = (p.Width() < p.Height() ? p.Width() : p.Height()) * 6 / 10;
    TInt arm = side / 5;
    TPoint c = p.Center();
    TInt x0 = c.iX - side / 2, y0 = c.iY - side / 2, x1 = c.iX + side / 2, y1 = c.iY + side / 2;
    gc.DrawLine(TPoint(x0, y0), TPoint(x0 + arm, y0));
    gc.DrawLine(TPoint(x0, y0), TPoint(x0, y0 + arm));
    gc.DrawLine(TPoint(x1, y0), TPoint(x1 - arm, y0));
    gc.DrawLine(TPoint(x1, y0), TPoint(x1, y0 + arm));
    gc.DrawLine(TPoint(x0, y1), TPoint(x0 + arm, y1));
    gc.DrawLine(TPoint(x0, y1), TPoint(x0, y1 - arm));
    gc.DrawLine(TPoint(x1, y1), TPoint(x1 - arm, y1));
    gc.DrawLine(TPoint(x1, y1), TPoint(x1, y1 - arm));
    gc.SetPenSize(TSize(1, 1));
    // three lines of text under the picture: the status, then the advice
    if (!iFont || !iSmall)
        return;
    TInt lh = iFont->HeightInPixels() + 4;
    TInt sh = iSmall->HeightInPixels() + 3;
    TInt y = iTextTop + 2 + iFont->AscentInPixels();
    TInt maxw = r.Width() - 8;
    TBuf<80> t(iHint);
    AknTextUtils::ClipToFit(t, *iFont, maxw);
    gc.UseFont(iFont);
    gc.SetPenColor(KRgbWhite);
    gc.DrawText(t, TPoint(r.iTl.iX + 4, y));
    gc.DiscardFont();
    gc.UseFont(iSmall);
    gc.SetPenColor(TRgb(0xb0, 0xb0, 0xb0));
    TBuf<80> s(_L("Hold the code 15-25 cm away,"));
    AknTextUtils::ClipToFit(s, *iSmall, maxw);
    gc.DrawText(s, TPoint(r.iTl.iX + 4, y + lh));
    s.Format(_L("fill the frame, keep still. %d s"), KScanSeconds - iSeconds);
    AknTextUtils::ClipToFit(s, *iSmall, maxw);
    gc.DrawText(s, TPoint(r.iTl.iX + 4, y + lh + sh));
    gc.DiscardFont();
    }

void CRsQrScanView::QrDecodedL(const char* aPayload, TInt aLen, const TRsQrJob& aJob)
    {
    if (iDone)
        return;
    if (aLen >= 0)
        {
        iDecodes++;
        iTotalMs += aJob.iMs;
        if (aJob.iMs > iMaxMs)
            iMaxMs = aJob.iMs;
        if (aJob.iStats.grids > 0)
            iSeenFrames++;
        // the log: the first 5, every 20th, slow ones, stills, the first
        // 20 with a code candidate, and the one that decodes
        TBool seen = aJob.iStats.grids > 0;
        if (aJob.iJob <= 5 || aJob.iJob % 20 == 0 || aJob.iMs > KSlowMs || aJob.iStill ||
            aLen > 0 || (seen && iSeenLogs < 20))
            {
            if (seen)
                iSeenLogs++;
            RsStr m("qr scan: decode #");
            m.AddInt(aJob.iJob).AddC(' ').AddInt(aJob.iW).AddC('x').AddInt(aJob.iH)
                .Add(aJob.iStill ? " still " : " vf ").AddInt(aJob.iMs).Add(" ms: ")
                .Add(aLen > 0 ? "ok" : seen ? "code found but decode error" : "no code found")
                .Add(" (").AddInt(aJob.iStats.attempts).Add(" passes, last ")
                .Add(rs_qr_variant_name(aJob.iStats.variant)).Add(", finder patterns ")
                .AddInt(aJob.iStats.capstones).Add(", grids ").AddInt(aJob.iStats.grids);
            if (aJob.iStats.err)
                m.Add(", ").Add(rs_qr_error_name(aJob.iStats.err));
            m.Add("), dropped as busy so far ").AddInt(iDropped);
            if (aJob.iMs > KSlowMs)
                m.Add(" -- SLOW (> 1.5 s)");
            Log(m.c());
            }
        }
    if (aLen > 0)
        {
        RsPairing p;
        TInt r = rs_parse_pairing(aPayload, aLen, &p);
        if (r == RS_PAIR_OK)
            {
            iPairing = p;
            RsStr m("qr scan: pairing code for ");
            m.Add(p.host).AddC(':').AddInt(p.port).Add(" (").Add(p.name).Add(")");
            Log(m.c());
            Finish(KErrNone);
            return;
            }
        RsStr m("qr scan: a QR code, but not for pairing: ");
        Log(m.Add(rs_pairing_error(r)).c());
        RsToUnicode(rs_pairing_error(r), iHint);
        iHintSeconds = 3;
        }
    else if (aLen == KErrDied || aLen == KErrCancel)
        {
        // the thread ended (logged by the decoder): a new one, a few times
        if (aLen == KErrDied && !iDone && iDecoderRestarts < KMaxRestarts)
            {
            iDecoderRestarts++;
            Log("qr scan: starting a new decoder thread");
            if (!StartDecoder())
                Finish(KErrNoMemory);
            }
        else if (aLen == KErrDied)
            Finish(KErrNoMemory);
        return;
        }
    else if (aLen < 0)
        {
        LogInt("qr scan: decoder error ", aLen);
        Finish(KErrNoMemory);
        return;
        }
    else if (aJob.iStats.grids > 0 && iHintSeconds == 0)
        {
        iHint.Copy(_L("Code found, hold steady..."));
        iHintSeconds = 2;
        }
    // the decoder is free: a waiting still first
    if (iPendingStill && iDecoder && iDecoder->Idle() && Feed(*iPendingStill, ETrue))
        {
        delete iPendingStill;
        iPendingStill = 0;
        }
    }

void CRsQrScanView::Finish(TInt aResult)
    {
    if (iDone)
        return;
    iDone = ETrue;
    iResult = aResult;
    // report from a callback of our own: never from inside a camera or a
    // decoder callback, because the observer deletes this view
    iFinish->CallBack();
    }

TInt CRsQrScanView::FinishCb(TAny* aSelf)
    {
    CRsQrScanView* self = (CRsQrScanView*)aSelf;
    self->Stop();
    TInt result = self->iResult;
    RsPairing p = self->iPairing;
    // the observer deletes this view: touch nothing after this call
    TRAP_IGNORE(self->iObserver.QrScanDoneL(result, result == KErrNone ? &p : 0));
    return 0;
    }

TInt CRsQrScanView::TickCb(TAny* aSelf)
    {
    ((CRsQrScanView*)aSelf)->Tick();
    return 1;
    }

void CRsQrScanView::Tick()
    {
    if (iDone)
        return;
    iSeconds++;
    User::ResetInactivityTime();        // keep the backlight on while aiming
    // the decode watchdog
    if (iDecoder)
        {
        TInt busy = iDecoder->BusyMs();
        if (busy > KSlowMs && iSlowLogged != iDecoder->Jobs())
            {
            iSlowLogged = iDecoder->Jobs();
            RsStr m("qr scan: decode #");
            m.AddInt(iDecoder->Jobs()).Add(" still running after ").AddInt(busy)
                .Add(" ms (> 1.5 s)");
            Log(m.c());
            }
        if (busy > KStuckMs)
            {
            LogInt("qr scan: decoder stuck, ms ", busy);
            if (iDecoderRestarts < KMaxRestarts)
                {
                iDecoderRestarts++;
                Log("qr scan: starting a new decoder thread");
                if (!StartDecoder())
                    {
                    Finish(KErrNoMemory);
                    return;
                    }
                }
            }
        }
    if (iViewFinder && iFrames > 0)
        {
        // VGA viewfinder too slow (under 6 frames a second): back to QVGA
        if (iSeconds % 5 == 0)
            {
            TInt fps5 = iFrames - iFramesAt5s;
            iFramesAt5s = iFrames;
            if (iSeconds == 5 || iSeconds % 20 == 0)
                {
                RsStr m("qr scan: ");
                m.AddInt(fps5 / 5).Add(" frames/s, ").AddInt(iDropped).Add(" dropped, ")
                    .AddInt(iDecodes).Add(" decoded");
                Log(m.c());
                }
            if (iVfSize.iWidth > 320 && fps5 < 30)
                {
                Log("qr scan: VGA viewfinder too slow, using 320x240");
                iCam->StopViewFinder();
                iViewFinder = EFalse;
                TRAPD(err, StartViewFinderL(TSize(320, 240)));
                if (err != KErrNone)
                    {
                    LogInt("qr scan: viewfinder failed ", err);
                    Finish(err);
                    return;
                    }
                }
            }
        // no frames since a still: the viewfinder stopped, start it again
        if (!iCapturing && NowMs() - iLastFrame > 3000)
            {
            Log("qr scan: viewfinder stopped, restarting it");
            iCam->StopViewFinder();
            iViewFinder = EFalse;
            TRAPD(err, StartViewFinderL(iVfSize));
            if (err != KErrNone)
                {
                LogInt("qr scan: viewfinder failed ", err);
                Finish(err);
                return;
                }
            }
        }
    if (iAfSingle && iSeconds % 3 == 0)
        Refocus();
    MaybeCaptureStill();
    if (iHintSeconds > 0)
        --iHintSeconds;
    if (iHintSeconds == 0 && iViewFinder && iFrames > 0)
        iHint.Format(_L("Seeing image, no code yet (%d frames)"), iFrames);
    if (iFrames == 0 && iSeconds >= KNoPictureSeconds)
        {
        Log(iReserved ? "qr scan: no picture from the camera" : "qr scan: camera not reserved");
        Finish(iReserved ? KErrNotReady : KErrInUse);
        return;
        }
    if (iSeconds >= KScanSeconds)
        {
        Log("qr scan: timed out");
        Finish(KErrTimedOut);
        return;
        }
    DrawNow();                 // the countdown and the status
    }

TKeyResponse CRsQrScanView::OfferKeyEventL(const TKeyEvent& /*aKeyEvent*/, TEventCode /*aType*/)
    {
    return EKeyWasNotConsumed;
    }
