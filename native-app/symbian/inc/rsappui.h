// RetroSync native: application, document and app UI.
#ifndef RSAPPUI_H
#define RSAPPUI_H

#include <aknapp.h>
#include <akndoc.h>
#include <aknappui.h>
#include "rsdashboard.h"
#include "rssettings.h"
#include "rsworker.h"
#include "rsqrscan.h"
#include "rsbrowser.h"
#include "rspage.h"

const TUid KUidRetroSyncNative = { 0xE7A3D5CC };

class CRsSymbianPlatform;
class CRsCardDialog;
class RsConfig;

class CRsApplication : public CAknApplication
    {
private:
    CApaDocument* CreateDocumentL();
    TUid AppDllUid() const;
    };

class CRsDocument : public CAknDocument
    {
public:
    CRsDocument(CEikApplication& aApp) : CAknDocument(aApp) {}
private:
    CEikAppUi* CreateAppUiL();
    };

struct TRsLast
    {
    RsStr name;
    TInt state;
    RsStr when;
    RsStr text;
    };

class CRsAppUi : public CAknAppUi, public MRsDashObserver, public MRsWorkerObserver,
                 public MRsQrScanObserver, public MRsBrowserObserver,
                 public MRsFolderEditObserver, public MRsPageObserver
    {
public:
    void ConstructL();
    ~CRsAppUi();

private:
    // CAknAppUi
    void HandleCommandL(TInt aCommand);
    void DynInitMenuPaneL(TInt aResourceId, CEikMenuPane* aMenuPane);
    void HandleResourceChangeL(TInt aType);
    void HandleForegroundEventL(TBool aForeground);
    // observers
    void DashActivateL(TInt aFocus);
    void PageActivateL(TInt aId);
    void PageSegmentL(TInt aIndex);
    void RefreshPageL();
    void DropList();
    TBool CardL(const TDesC& aTitle, const TDesC& aBody, const TDesC& aYes, const TDesC& aNo);
    void WorkerDoneL();
    void QrScanDoneL(TInt aResult, const RsPairing* aPairing);

    // choosing phone folders: the browser (over the folder screen) and
    // "Add common folders"
    void BrowseFolderL();                     // MRsFolderEditObserver
    void BrowserDone(TInt aResult, const TDesC& aPath);
    void BrowserMovedL();
    static TInt BrowseCb(TAny* aSelf);
    void BrowseFinishL();
    void CloseBrowserL();
    TBool UseFolderL(const TDesC& aPath);     // EFalse: refused (and said why)
    void TypePathL();
    TBool AddCommonL(TBool aQuietIfNone);     // EFalse: nothing to offer
    void OfferFoldersL();                     // after pairing, with no folders
    void CheckText(TInt aCode, TInt aOther, TDes& aOut);

    // scan QR to pair (the camera runs only while this screen is up)
    void StartScanL();
    void CloseScan();

    // syncing
    TBool ReadyL();
    void StartSyncL(TInt aFolder);           // -1 = all
    void StartJobL(TInt aJob);
    void Poll();
    static TInt PollCb(TAny* aSelf);
    static TInt StartupCb(TAny* aSelf);
    static TInt MinuteCb(TAny* aSelf);
    void FinishSyncL();
    void MirrorPendingL(TBool aUnattended);   // deleted on Android: ask, or note
    void FinishFindL();
    void FinishProbeL();

    // screens
    void OpenListL(CRsSettingList::TKind aKind, TInt aFolder);
    TBool ApplyListL();                       // EFalse: invalid input, stay
    TBool CloseListL();
    void ShowDashL();
    void RefreshL();
    void IdleCard();
    void SetCbaL(TInt aResource);
    void SetTitleL(const TDesC& aTitle);
    TInt CurrentFolder() const;

    // small things
    void InfoL(const TDesC& aText);
    void ErrorL(const TDesC& aText);
    TBool ConfirmL(const TDesC& aText);
    void MessageL(const TDesC& aHead, const TDesC& aBody);
    void SaveCfg();
    void LoadLast();
    void SaveLast();
    TRsLast* Last(const RsStr& aName);
    void Log(const char* aMsg);
    void ShowLogL();
    void AboutL();
    void ForgetHistoryL();
    void PrepareConfigPath();
    void DefaultLocal(const RsStr& aName, RsStr& aOut);

    CRsSymbianPlatform* iPlat;
    RsConfig* iCfg;
    CRsDashboard* iDash;
    CRsSettingList* iList;
    CRsPage* iPage;
    CRsCardDialog* iCard;
    CRsQrScanView* iScan;
    CRsFolderBrowser* iBrowser;
    CAsyncCallBack* iBrowseCb;
    TInt iBrowseResult;
    TFileName iBrowsePath;
    TBuf<40> iListTitle;
    TBool iOfferFolders;                      // ask "Choose folders?" after the test
    TInt iListFolder;                         // folder being edited, -1 = new
    CRsWorker* iWorker;
    CPeriodic* iPoll;
    CPeriodic* iStartup;
    CPeriodic* iMinute;
    TInt iMinutes;
    TBool iAuto;                              // this sync was started by a timer
    TBool iTimer;                             // ... by the "Sync every" timer: nobody
                                              // there to answer a question
    TInt iStopping;
    RsVec<TRsLast*> iLast;
    TInt iLastKind;                           // card after the last sync
    TBuf<120> iLastTitle;
    TBuf<120> iLastLine;
    // speed: done bytes over the last few seconds
    TInt64 iSampleT[24];
    rs_i64 iSampleB[24];
    TInt iSamples;
    TInt64 iPollStart;
    TInt iPolledCurrent;
    };

#endif
