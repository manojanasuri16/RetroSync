// RetroSync native: "Scan QR to pair". A full-screen control that shows the
// camera's bitmap viewfinder (ECam, works the same on S60 3rd FP1 and FP2),
// turns frames into luminance and hands them, one at a time, to a decoder
// thread (quirc, own heap, the same priority as the UI so the viewfinder
// cannot starve it). It also takes a still picture every few seconds (a
// sharper, bigger picture than the viewfinder) when the camera can, and
// uses the ECam advanced settings autofocus when the phone has it (looked
// up at run time, so one binary runs on FP1 and FP2). It stops at the first
// valid RetroSync pairing code, on Cancel, or after 60 s, and always
// releases the camera. Nothing here runs unless the user starts a scan.
#ifndef RSQRSCAN_H
#define RSQRSCAN_H

#include <coecntrl.h>
#include <e32base.h>
#include <ecam.h>
#include "qr_scan.h"

class CRsSymbianPlatform;
class CFbsBitmap;
class CFbsBitmapDevice;
class CFbsBitGc;
class CImageDecoder;

// what the scan ended with: KErrNone (aPairing set), KErrCancel,
// KErrTimedOut, KErrInUse (camera busy), KErrNotFound (no camera),
// KErrNotReady (camera gives no picture), or another camera error
class MRsQrScanObserver
    {
public:
    virtual void QrScanDoneL(TInt aResult, const RsPairing* aPairing) = 0;
    };

// what one decode did (for the log and the status line)
struct TRsQrJob
    {
    TInt iJob;                 // 1, 2, ...
    TInt iW;
    TInt iH;
    TBool iStill;              // a still picture, not a viewfinder frame
    TInt iMs;                  // time spent decoding
    RsQrStats iStats;
    };

// The decoder thread and the active object that hears from it.
class CRsQrDecoder : public CActive
    {
public:
    class MObserver
        {
    public:
        // aLen > 0 payload; 0 nothing decoded; < 0 the decoder failed
        // (KErrNoMemory, KErrDied: the thread ended, see the log)
        virtual void QrDecodedL(const char* aPayload, TInt aLen, const TRsQrJob& aJob) = 0;
        virtual void QrLog(const char* aMsg) = 0;
        };
    static CRsQrDecoder* NewL(MObserver& aObserver);
    ~CRsQrDecoder();
    TBool Idle() const { return !IsActive() && iAlive; }
    TBool Alive() const { return iAlive; }
    // a buffer of aW x aH bytes to fill while Idle(); 0 when out of memory
    TUint8* Buffer(TInt aW, TInt aH);
    void Post(TBool aStill);   // decode the buffer; QrDecodedL comes back
    TInt BusyMs() const;       // how long the current decode has run (0 idle)
    TInt Jobs() const { return iJobs; }
private:
    class CWatch;
    friend class CWatch;
    CRsQrDecoder(MObserver& aObserver);
    void ConstructL();
    void RunL();
    void DoCancel();
    void StopThread();
    void ThreadDied();
    MObserver& iObserver;
    RThread iThread;
    TBool iThreadOpen;
    TBool iAlive;
    CWatch* iWatch;
    struct TShared* iShared;
    TInt iJobs;
    TUint32 iPostTick;
    TInt iTickUs;
    TRsQrJob iJob;
    };

class CRsQrScanView : public CCoeControl, public MCameraObserver, public CRsQrDecoder::MObserver
    {
public:
    static CRsQrScanView* NewL(const TRect& aRect, MRsQrScanObserver& aObserver,
                               CRsSymbianPlatform& aPlat);
    ~CRsQrScanView();
    TInt Start();              // KErrNone or why the camera cannot be used
    void Stop();               // camera off and released (also done by the destructor)

    TKeyResponse OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType);

private:
    class CJpeg;
    friend class CJpeg;
    CRsQrScanView(MRsQrScanObserver& aObserver, CRsSymbianPlatform& aPlat);
    void ConstructL(const TRect& aRect);
    void Draw(const TRect& aRect) const;
    void SizeChanged();

    // MCameraObserver
    void ReserveComplete(TInt aError);
    void PowerOnComplete(TInt aError);
    void ViewFinderFrameReady(CFbsBitmap& aFrame);
    void ImageReady(CFbsBitmap* aBitmap, HBufC8* aData, TInt aError);
    void FrameBufferReady(MFrameBuffer* aFrameBuffer, TInt aError);
    // CRsQrDecoder::MObserver
    void QrDecodedL(const char* aPayload, TInt aLen, const TRsQrJob& aJob);
    void QrLog(const char* aMsg);

    void LogCameraInfo(const TCameraInfo& aInfo);
    void SetUpFocus();
    void Refocus();
    void CloseFocus();
    void PrepareStills(const TCameraInfo& aInfo);
    void MaybeCaptureStill();
    void StillBitmapReady(CFbsBitmap* aBitmap, TInt aError);
    void StartViewFinderL(TSize aSize);
    TBool StartDecoder();
    TBool Feed(CFbsBitmap& aFrame, TBool aStill);
    void Show(CFbsBitmap& aFrame);
    void Layout();
    void Finish(TInt aResult);           // reported from an idle callback
    static TInt FinishCb(TAny* aSelf);
    static TInt TickCb(TAny* aSelf);
    void Tick();
    void Log(const char* aMsg);
    void LogInt(const char* aMsg, TInt aValue);
    TUint32 NowMs() const;

    MRsQrScanObserver& iObserver;
    CRsSymbianPlatform& iPlat;
    CCamera* iCam;
    TBool iReserved;
    TBool iPowered;
    TBool iViewFinder;
    CRsQrDecoder* iDecoder;
    TInt iDecoderRestarts;
    CPeriodic* iTicker;
    CAsyncCallBack* iFinish;
    // the last frame, scaled to the screen: Draw never touches the camera's
    // own bitmap, which goes away with the camera
    CFbsBitmap* iShow;
    CFbsBitmapDevice* iShowDev;
    CFbsBitGc* iShowGc;
    TBool iHaveFrame;
    TRect iPreview;            // where the preview goes (aspect kept)
    TInt iTextTop;
    TUint8* iLine;             // one row, for bitmap modes read through GetScanLine
    TInt iLineCap;
    TSize iVfSize;
    TInt iTickUs;              // nanokernel tick, microseconds
    TUint32 iLastDraw;         // ms
    TUint32 iLastFrame;        // ms
    TInt iSeconds;
    TInt iFrames;
    TInt iFramesAt5s;          // frame count when the frame rate was checked
    TInt iDropped;             // frames skipped because the decoder was busy
    TInt iDecodes;             // decodes finished
    TInt iSeenFrames;          // decodes with a candidate grid
    TInt iMaxMs;
    TInt iTotalMs;
    TInt iSlowLogged;          // the job number reported as slow
    TInt iSeenLogs;
    TInt iResult;
    TBool iDone;
    RsPairing iPairing;
    TBuf<80> iHint;
    TInt iHintSeconds;
    const CFont* iFont;
    const CFont* iSmall;
    // focus (ECam advanced settings, loaded at run time)
    RLibrary iAdvLib;
    TBool iAdvLibOpen;
    CBase* iAdv;
    TBool iAfSingle;           // single-shot AF: trigger it again now and then
    TBool iFocusOk;
    // stills
    CCamera::TFormat iStillFormat;
    TInt iStillSizeIndex;
    TSize iStillSize;
    TBool iStillsReady;
    TBool iCapturing;
    TInt iStillErrors;
    TInt iStills;
    TUint32 iLastStill;        // ms, when the last still came back
    CFbsBitmap* iPendingStill; // waiting for the decoder
    CJpeg* iJpeg;
    };

#endif
