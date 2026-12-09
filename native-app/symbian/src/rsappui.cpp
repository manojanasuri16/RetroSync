// RetroSync native: the app UI. Keeps the config and the last results,
// switches between the dashboard and the setting lists, starts jobs on the
// worker thread and turns its progress into the status card.
#include "rsappui.h"

#include <akniconarray.h>
#include <akniconutils.h>
#include <aknlistquerydialog.h>
#include <aknmessagequerydialog.h>
#include <aknnotewrappers.h>
#include <aknquerydialog.h>
#include <aknsconstants.h>
#include <aknsutils.h>
#include <akntitle.h>
#include <avkon.mbg>
#include <avkon.hrh>
#include <avkon.rsg>
#include <badesca.h>
#include <eikbtgpc.h>
#include <eikmenub.h>
#include <eikmenup.h>
#include <eikspane.h>
#include <gulicon.h>
#include <retrosync_native.rsg>

#include "retrosync_native.hrh"
#include "rsplatform.h"
#include "rscard.h"
#include "rs_folders.h"

_LIT(KAppTitle, "RetroSync");

static void ToU(const RsStr& aIn, TDes& aOut)
    {
    RsToUnicode(aIn.c(), aOut);
    }

static void Trimmed(const TDesC& aIn, RsStr& aOut)
    {
    RsToUtf8(aIn, aOut);
    aOut.Strip();
    }

// same phone folder (both normalised, FAT ignores case)
static TBool SameLocal(const RsStr& aA, const RsStr& aB)
    {
    RsStr a, b;
    if (!rs_local_norm(aA.c(), a) || !rs_local_norm(aB.c(), b))
        return EFalse;
    a.Lower();
    b.Lower();
    return a.Eq(b.c());
    }

// --------------------------------------------------------------------------
// construction

void CRsAppUi::ConstructL()
    {
    BaseConstructL(EAknEnableSkin);
    iListFolder = -1;
    iPolledCurrent = -2;
    iLastKind = ERsCardIdle;

    iPlat = new (ELeave) CRsSymbianPlatform(0);
    User::LeaveIfError(iPlat->Init());
    // the shared log starts over when it gets big (same rule as the Python app)
    const char* logs[2] = { "E:\\retrosync_log.txt", "C:\\Data\\retrosync_log.txt" };
    for (TInt i = 0; i < 2; i++)
        {
        rs_i64 size = 0;
        if (iPlat->Stat(logs[i], &size, 0) == RS_FILE && size > 60000)
            iPlat->Remove(logs[i]);
        }
    Log("");
    Log("========== RetroSync native " RS_VERSION " started");

    iCfg = new (ELeave) RsConfig(*iPlat);
    PrepareConfigPath();
    iCfg->Load();
    if (iCfg->generatedDevice)
        SaveCfg();
    Log((RsStr("config ").Add(iCfg->path).Add(" device ").Add(iCfg->device)).c());
    LoadLast();

    iDash = CRsDashboard::NewL(ClientRect(), *this);
    AddToStackL(iDash);
    iWorker = CRsWorker::NewL(*this);
    iBrowseCb = new (ELeave) CAsyncCallBack(TCallBack(BrowseCb, this),
                                            CActive::EPriorityStandard);
    iPoll = CPeriodic::NewL(CActive::EPriorityStandard);
    iMinute = CPeriodic::NewL(CActive::EPriorityLow);
    iMinute->Start(60000000, 60000000, TCallBack(MinuteCb, this));
    SetTitleL(KAppTitle);
    RefreshL();

    if (iCfg->autoSync && !iCfg->server.Empty() && !iCfg->key.Empty() &&
        iCfg->folders.Count())
        {
        // after the first screen is up, never before it
        iStartup = CPeriodic::NewL(CActive::EPriorityLow);
        iStartup->Start(1500000, 1500000, TCallBack(StartupCb, this));
        }
    }

CRsAppUi::~CRsAppUi()
    {
    if (iScan)
        {
        RemoveFromStack(iScan);
        delete iScan;            // releases the camera
        iScan = 0;
        }
    delete iStartup;
    delete iMinute;
    delete iPoll;
    delete iWorker;              // stops the thread before the config goes away
    if (iBrowser)
        {
        RemoveFromStack(iBrowser);
        delete iBrowser;
        iBrowser = 0;
        }
    delete iBrowseCb;
    if (iPage)
        {
        RemoveFromStack(iPage);
        delete iPage;
        }
    delete iList;
    if (iDash)
        {
        RemoveFromStack(iDash);
        delete iDash;
        }
    if (iCfg)
        {
        SaveCfg();
        Log("exit");
        }
    for (TInt i = 0; i < iLast.Count(); i++)
        delete iLast[i];
    delete iCfg;
    delete iPlat;
    }

void CRsAppUi::PrepareConfigPath()
    {
    const char* dirs[3] = { "E:\\RetroSync", "C:\\Data\\RetroSync", "C:\\RetroSync" };
    for (TInt i = 0; i < 3; i++)
        {
        if (iPlat->Stat(dirs[i], 0, 0) == RS_DIR)
            {
            iCfg->path = dirs[i];
            iCfg->path.Add("\\config.txt");
            return;
            }
        }
    const char* d = dirs[0];
    if (iPlat->MkDirs(d) != 0)
        {
        d = dirs[1];
        iPlat->MkDirs(d);
        }
    iCfg->path = d;
    iCfg->path.Add("\\config.txt");
    }

void CRsAppUi::DefaultLocal(const RsStr& aName, RsStr& aOut)
    {
    RsStr n(aName);
    n.Replace('/', '_');
    n.Replace('\\', '_');
    n.Replace(':', '_');
    if (iPlat->Stat("E:\\", 0, 0) == RS_DIR)
        aOut = "E:\\RetroSync\\";
    else
        aOut = "C:\\Data\\RetroSync\\";
    aOut.Add(n);
    }

void CRsAppUi::Log(const char* aMsg)
    {
    iPlat->Log(aMsg);
    }

void CRsAppUi::SaveCfg()
    {
    if (iCfg->Save() != 0)
        {
        Log("could not save config");
        TRAP_IGNORE(ErrorL(_L("Could not save the settings")));
        }
    }

// --------------------------------------------------------------------------
// last results: <state dir>\last.txt, "enc(name) state enc(when) enc(text)"

TRsLast* CRsAppUi::Last(const RsStr& aName)
    {
    for (TInt i = 0; i < iLast.Count(); i++)
        {
        if (iLast[i]->name.Eq(aName.c()))
            return iLast[i];
        }
    return 0;
    }

void CRsAppUi::LoadLast()
    {
    RsStr dir, path, data;
    iCfg->StateDir(dir);
    rs_path_join(*iPlat, dir.c(), "last.txt", path);
    if (rs_read_file(*iPlat, path.c(), data, 65536) != 0)
        return;
    RsVec<RsStr> lines, bits;
    rs_split(data.c(), '\n', lines);
    for (TInt i = 0; i < lines.Count(); i++)
        {
        rs_split(lines[i].c(), '\t', bits);
        if (bits.Count() != 4)
            continue;
        TRsLast* l = new TRsLast;
        if (!l)
            return;
        rs_i64 st = 0;
        rs_parse_int(bits[1].c(), st);
        l->state = (TInt)st;
        if (!rs_dec(bits[0].c(), l->name) || !rs_dec(bits[2].c(), l->when) ||
            !rs_dec(bits[3].c(), l->text) || !iLast.Append(l))
            delete l;
        }
    }

void CRsAppUi::SaveLast()
    {
    RsStr dir, path, out, e;
    iCfg->StateDir(dir);
    iPlat->MkDirs(dir.c());
    rs_path_join(*iPlat, dir.c(), "last.txt", path);
    for (TInt i = 0; i < iLast.Count(); i++)
        {
        rs_enc(iLast[i]->name.c(), e);
        out.Add(e).AddC('\t').AddInt(iLast[i]->state).AddC('\t');
        rs_enc(iLast[i]->when.c(), e);
        out.Add(e).AddC('\t');
        rs_enc(iLast[i]->text.c(), e);
        out.Add(e).AddC('\n');
        }
    rs_write_file_atomic(*iPlat, path.c(), out);
    }

// --------------------------------------------------------------------------
// the dashboard

TInt CRsAppUi::CurrentFolder() const
    {
    if (!iDash)
        return -1;
    TInt f = iDash->Focus() - 1;
    if (f < 0 || f >= iCfg->folders.Count())
        return -1;
    return f;
    }

void CRsAppUi::IdleCard()
    {
    TBuf<120> a, b, c;
    if (iCfg->server.Empty() || iCfg->key.Empty())
        {
        iDash->SetCard(ERsCardIdle, _L("Pair with your computer"),
                       _L("Show the pairing QR code on the Android RetroSync or the "
                          "computer."),
                       _L("Or type it: Options > Computer and pairing"), -1);
        iDash->SetWizard(1, _L("Scan QR to pair"));
        return;
        }
    if (iCfg->folders.Count() == 0)
        {
        iDash->SetCard(ERsCardIdle, _L("Choose folders to sync"),
                       _L("Pick photos, videos, music..."), _L("Or Options > Add folder"), -1);
        iDash->SetWizard(2, _L("Choose folders"));
        return;
        }
    if (iLastTitle.Length())
        {
        iDash->SetCard(iLastKind, iLastTitle, iLastLine, KNullDesC, -1);
        return;
        }
    TBuf<100> srv;
    ToU(iCfg->server, srv);
    b.Copy(_L("Computer: "));
    if (!iCfg->serverName.Empty())
        {
        TBuf<32> sn;
        ToU(iCfg->serverName, sn);
        b.Append(sn);
        b.Append(_L(" "));
        }
    b.Append(srv.Left(b.MaxLength() - b.Length()));
    iDash->SetCard(ERsCardIdle, _L("Ready to sync"), b, KNullDesC, -1);
    if (iLast.Count() == 0)
        {
        iDash->SetCard(ERsCardIdle, _L("Ready for the first sync"), b, KNullDesC, -1);
        iDash->SetWizard(3, _L("Start first sync"));
        }
    }

void CRsAppUi::RefreshL()
    {
    if (!iDash)
        return;
    CArrayFixFlat<TRsRow>* rows = new (ELeave) CArrayFixFlat<TRsRow>(8);
    CleanupStack::PushL(rows);
    TBool busy = iWorker && iWorker->Busy() && iWorker->Shared().iJob == ERsJobSync;
    TRsShared* sh = iWorker ? &iWorker->Shared() : 0;
    for (TInt i = 0; i < iCfg->folders.Count(); i++)
        {
        RsFolder& f = *iCfg->folders[i];
        TRsRow row;
        ToU(f.name, row.iName);
        row.iMode = f.mode;
        row.iState = ERsResNone;
        RsStr sub;
        TInt pos = -1;
        if (busy)
            {
            for (TInt k = 0; k < sh->iFolderCount; k++)
                {
                if (sh->iFolders[k] == i)
                    pos = k;
                }
            }
        TRsLast* l = Last(f.name);
        if (pos >= 0 && pos == sh->iCurrent)
            {
            row.iState = -1;
            sub = "Syncing now";
            }
        else if (pos >= 0 && pos > sh->iCurrent)
            {
            sub = "Waiting";
            if (l)
                row.iState = l->state;
            }
        else if (l)
            {
            row.iState = l->state;
            sub.Add(l->when).Add("  ").Add(l->text);
            }
        else
            {
            sub.Add(rs_mode_label(f.mode)).Add("  ").Add(f.local);
            }
        ToU(sub, row.iSub);
        rows->AppendL(row);
        }
    iDash->SetRowsL(*rows);
    CleanupStack::PopAndDestroy(rows);
    if (!(iWorker && iWorker->Busy()))
        IdleCard();
    iDash->Refresh();
    }

void CRsAppUi::DashActivateL(TInt aFocus)
    {
    TInt n = iCfg->folders.Count();
    if (aFocus == n + 2)                      // bottom button
        {
        if (iWorker->Busy())
            HandleCommandL(ERsCmdStop);
        else
            StartSyncL(-1);
        return;
        }
    if (aFocus == n + 1)                      // + Add folder
        {
        if (iWorker->Busy())
            InfoL(_L("Wait for the sync to finish"));
        else
            HandleCommandL(ERsCmdAddFolder);
        return;
        }
    if (aFocus >= 1 && aFocus <= n)           // a folder tile: its page
        {
        OpenListL(CRsSettingList::EFolder, aFocus - 1);
        return;
        }
    if (iWorker->Busy())
        {
        InfoL(_L("Syncing. Right softkey stops it."));
        return;
        }
    if (iCfg->server.Empty() || iCfg->key.Empty())
        {
        StartScanL();            // the quickest way to pair; manual entry is in Options
        return;
        }
    if (iCfg->folders.Count() == 0)
        {
        if (!AddCommonL(ETrue))
            {
            OpenListL(CRsSettingList::EFolder, -1);
            BrowseFolderL();
            }
        return;
        }
    StartSyncL(-1);
    }

// --------------------------------------------------------------------------
// jobs

TBool CRsAppUi::ReadyL()
    {
    if (iCfg->server.Empty())
        {
        InfoL(_L("Set the computer address first"));
        OpenListL(CRsSettingList::EPairing, -1);
        return EFalse;
        }
    if (iCfg->key.Empty())
        {
        InfoL(_L("Set the key from retrosyncd.py key"));
        OpenListL(CRsSettingList::EPairing, -1);
        return EFalse;
        }
    if (iCfg->folders.Count() == 0)
        {
        InfoL(_L("Add a folder first"));
        return EFalse;
        }
    return ETrue;
    }

void CRsAppUi::StartSyncL(TInt aFolder)
    {
    if (iWorker->Busy())
        {
        InfoL(_L("Already syncing"));
        return;
        }
    if (!ReadyL())
        return;
    TRsShared& sh = iWorker->Shared();
    sh.iFolderCount = 0;
    for (TInt i = 0; i < KRsMaxFolders; i++)
        sh.iApprove[i] = 0;
    for (TInt i = 0; i < iCfg->folders.Count() && sh.iFolderCount < KRsMaxFolders; i++)
        {
        if (aFolder < 0 || aFolder == i)
            sh.iFolders[sh.iFolderCount++] = i;
        }
    if (sh.iFolderCount == 0)
        return;
    StartJobL(ERsJobSync);
    }

void CRsAppUi::StartJobL(TInt aJob)
    {
    TRsShared& sh = iWorker->Shared();
    sh.iCfg = iCfg;
    sh.iIap = (TUint32)iCfg->iap;
    iWorker->StartL(aJob);
    iSamples = 0;
    iStopping = 0;
    iPolledCurrent = -2;
    TTime t;
    t.UniversalTime();
    iPollStart = t.Int64();
    iPoll->Cancel();
    iPoll->Start(250000, 250000, TCallBack(PollCb, this));
    if (!iList)
        SetCbaL(R_RS_CBA_OPTIONS_STOP);
    Poll();
    }

TInt CRsAppUi::PollCb(TAny* aSelf)
    {
    ((CRsAppUi*)aSelf)->Poll();
    return 1;
    }

TInt CRsAppUi::StartupCb(TAny* aSelf)
    {
    CRsAppUi* self = (CRsAppUi*)aSelf;
    self->iStartup->Cancel();
    if (!self->iList && !self->iWorker->Busy())
        {
        self->Log("auto sync on start");
        self->iAuto = ETrue;
        TRAP_IGNORE(self->StartSyncL(-1));
        if (!self->iWorker->Busy())
            self->iAuto = EFalse;
        }
    return 0;
    }

TInt CRsAppUi::MinuteCb(TAny* aSelf)
    {
    CRsAppUi* self = (CRsAppUi*)aSelf;
    if (self->iWorker->Busy())
        return 1;
    self->iMinutes++;
    if (self->iCfg->interval > 0 && self->iMinutes >= self->iCfg->interval && !self->iList &&
        !self->iCfg->server.Empty() && !self->iCfg->key.Empty() &&
        self->iCfg->folders.Count())
        {
        self->iMinutes = 0;
        self->Log("auto sync");
        self->iAuto = ETrue;
        self->iTimer = ETrue;
        TRAP_IGNORE(self->StartSyncL(-1));
        if (!self->iWorker->Busy())
            self->iAuto = self->iTimer = EFalse;
        }
    return 1;
    }

static void AddSize(TDes& aOut, rs_i64 aBytes)
    {
    RsStr s;
    rs_human_size(aBytes, s);
    TBuf<24> u;
    RsToUnicode(s.c(), u);
    if (aOut.Length() + u.Length() <= aOut.MaxLength())
        aOut.Append(u);
    }

void CRsAppUi::Poll()
    {
    if (!iWorker->Busy())
        return;
    TRsProgress p;
    iWorker->ReadProgress(p);
    TRsShared& sh = iWorker->Shared();
    TBuf<80> title;
    TBuf<120> l2;
    TBuf<120> l3;
    TInt prog = -2;
    if (sh.iJob == ERsJobFind)
        {
        title.Copy(_L("Looking for computers"));
        l2.Copy(_L("on this Wi-Fi network..."));
        }
    else if (sh.iJob == ERsJobProbe)
        {
        title.Copy(_L("Testing the connection"));
        ToU(iCfg->server, l2);
        }
    else
        {
        if (p.iCurrent != iPolledCurrent)
            {
            iPolledCurrent = p.iCurrent;
            iSamples = 0;
            TRAP_IGNORE(RefreshL());
            }
        TInt cur = p.iCurrent < 0 ? 0 : p.iCurrent;
        TBuf<64> name;
        if (cur < sh.iFolderCount && sh.iFolders[cur] < iCfg->folders.Count())
            ToU(iCfg->folders[sh.iFolders[cur]]->name, name);
        if (iStopping)
            title.Copy(_L("Stopping..."));
        else if (sh.iFolderCount > 1)
            {
            title.Format(_L("Syncing %d of %d: "), cur + 1, sh.iFolderCount);
            title.Append(name.Left(title.MaxLength() - title.Length()));
            }
        else
            {
            title.Copy(_L("Syncing "));
            title.Append(name.Left(title.MaxLength() - title.Length()));
            }
        if (p.iDirection == RS_DIR_PULL)
            l2.Copy(_L("Receiving "));
        else if (p.iDirection == RS_DIR_PUSH)
            l2.Copy(_L("Sending "));
        if (p.iDirection != RS_DIR_NONE)
            l2.Append(p.iFile.Left(l2.MaxLength() - l2.Length()));
        else
            l2.Copy(_L("Connecting and comparing..."));
        if (p.iTotal > 0)
            {
            prog = (TInt)(p.iDone * 1000 / p.iTotal);
            // speed over the last ~4 s, like the Python app
            TTime t;
            t.UniversalTime();
            TInt64 now = t.Int64();
            if (iSamples == 24)
                {
                for (TInt i = 1; i < 24; i++)
                    {
                    iSampleT[i - 1] = iSampleT[i];
                    iSampleB[i - 1] = iSampleB[i];
                    }
                iSamples--;
                }
            iSampleT[iSamples] = now;
            iSampleB[iSamples] = p.iDone;
            iSamples++;
            while (iSamples > 2 && now - iSampleT[0] > 4000000)
                {
                for (TInt i = 1; i < iSamples; i++)
                    {
                    iSampleT[i - 1] = iSampleT[i];
                    iSampleB[i - 1] = iSampleB[i];
                    }
                iSamples--;
                }
            AddSize(l3, p.iDone);
            l3.Append(_L(" of "));
            AddSize(l3, p.iTotal);
            TInt64 dt = iSampleT[iSamples - 1] - iSampleT[0];
            rs_i64 db = iSampleB[iSamples - 1] - iSampleB[0];
            if (dt >= 400000 && db > 0)
                {
                rs_i64 rate = (rs_i64)(db * 1000000 / dt);
                l3.Append(_L("  "));
                AddSize(l3, rate);
                l3.Append(_L("/s"));
                if (p.iDone < p.iTotal && rate > 0)
                    {
                    RsStr d;
                    rs_human_duration((p.iTotal - p.iDone) / rate, d);
                    TBuf<20> du;
                    RsToUnicode(d.c(), du);
                    l3.Append(_L("  "));
                    l3.Append(du);
                    l3.Append(_L(" left"));
                    }
                }
            }
        }
    iDash->SetCard(ERsCardBusy, title, l2, l3, prog);
    if (sh.iJob == ERsJobSync && sh.iFolderCount > 0)
        iDash->SetRing(p.iCurrent < 0 ? 0 : p.iCurrent, sh.iFolderCount, prog > 0 ? prog : 0);
    iDash->Tick();
    if (!iList)
        iDash->Refresh();
    }

void CRsAppUi::WorkerDoneL()
    {
    iPoll->Cancel();
    TRsShared& sh = iWorker->Shared();
    if (sh.iIapUsed && (TInt)sh.iIapUsed != iCfg->iap)
        {
        iCfg->iap = (TInt)sh.iIapUsed;
        SaveCfg();
        }
    if (sh.iLeave != KErrNone)
        {
        RsStr m("worker stopped with error ");
        m.AddInt(sh.iLeave);
        Log(m.c());
        }
    TBool timer = iTimer;
    if (sh.iJob == ERsJobSync)
        FinishSyncL();
    else if (sh.iJob == ERsJobFind)
        FinishFindL();
    else
        FinishProbeL();
    iAuto = EFalse;
    iTimer = EFalse;
    iMinutes = 0;
    if (!iList)
        SetCbaL(R_AVKON_SOFTKEYS_OPTIONS_EXIT);
    RefreshL();
    if (sh.iJob == ERsJobSync)
        MirrorPendingL(timer);
    if (iOfferFolders && sh.iJob == ERsJobProbe)
        {
        // just paired (QR): the test result is shown, now the folders
        iOfferFolders = EFalse;
        if (!iList && !iScan)
            OfferFoldersL();
        }
    }

void CRsAppUi::FinishSyncL()
    {
    TRsShared& sh = iWorker->Shared();
    TTime t;
    t.HomeTime();
    TDateTime d = t.DateTime();
    RsStr when;
    when.AddC((char)('0' + (d.Day() + 1) / 10)).AddC((char)('0' + (d.Day() + 1) % 10));
    when.AddC('.');
    when.AddC((char)('0' + (d.Month() + 1) / 10)).AddC((char)('0' + (d.Month() + 1) % 10));
    when.AddC(' ');
    when.AddC((char)('0' + d.Hour() / 10)).AddC((char)('0' + d.Hour() % 10)).AddC(':');
    when.AddC((char)('0' + d.Minute() / 10)).AddC((char)('0' + d.Minute() % 10));

    TInt ok = 0, warn = 0, fail = 0, stopped = 0, quiet = 0;
    RsStr firstBad, details, firstText;
    for (TInt i = 0; i < sh.iFolderCount; i++)
        {
        TInt fi = sh.iFolders[i];
        if (fi >= iCfg->folders.Count())
            continue;
        TRsFolderResult& r = sh.iRes[i];
        if (r.iState == ERsResNone)
            {
            r.iState = sh.iLeave ? ERsResFail : ERsResStopped;
            const char* m = sh.iLeave ? "Failed: out of memory?" : "Stopped";
            TInt k = 0;
            for (; m[k]; k++)
                r.iText[k] = m[k];
            r.iText[k] = 0;
            }
        const RsStr& name = iCfg->folders[fi]->name;
        TRsLast* l = Last(name);
        if (!l)
            {
            l = new (ELeave) TRsLast;
            l->name = name;
            if (!iLast.Append(l))
                {
                delete l;
                l = 0;
                }
            }
        if (l)
            {
            l->state = r.iState;
            l->when = when;
            l->text = r.iText;
            }
        if (firstText.Empty())
            firstText = r.iText;
        switch (r.iState)
            {
            case ERsResOk:
                ok++;
                if (rs_strcmp(r.iText, "Already in sync") == 0)
                    quiet++;
                break;
            case ERsResWarn: warn++; break;
            case ERsResFail: fail++; break;
            default: stopped++; break;
            }
        if (r.iState == ERsResFail || r.iState == ERsResWarn)
            {
            if (firstBad.Empty())
                firstBad = r.iText;
            details.Add(name).Add(": ").Add(r.iText).AddC('\n');
            }
        }
    SaveLast();
    TInt n = sh.iFolderCount;
    RsStr line;
    if (stopped && !fail)
        {
        iLastKind = ERsCardWarn;
        iLastTitle.Copy(_L("Stopped"));
        line = "Sync stopped before the end";
        }
    else if (fail)
        {
        iLastKind = ERsCardError;
        iLastTitle.Copy(fail == n ? _L("Sync failed") : _L("Some folders failed"));
        line = firstBad;
        }
    else if (warn)
        {
        iLastKind = ERsCardWarn;
        iLastTitle.Copy(_L("Some files failed"));
        line = firstBad;
        }
    else
        {
        iLastKind = ERsCardOk;
        iLastTitle.Copy(quiet == n ? _L("Up to date") : _L("Synced"));
        if (n == 1)
            line = firstText;
        else
            line.AddInt(n).Add(" folders, ").Add(when.Sub(6));
        }
    ToU(line, iLastLine);
    if ((fail || warn) && !iAuto)
        {
        HBufC* body = HBufC::NewLC(details.Len() + 16);
        TPtr bp = body->Des();
        RsToUnicode(details.c(), bp);
        MessageL(iLastTitle, *body);
        CleanupStack::PopAndDestroy(body);
        }
    }

// Deletions made on Android that the engine did not do on its own (the first
// sync with the option on, or a big batch): with someone there, ask per
// folder and sync the "Yes" folders again with that OK; after a timer sync,
// only a log line and a note on the main screen (the deletions wait).
void CRsAppUi::MirrorPendingL(TBool aUnattended)
    {
    TRsShared& sh = iWorker->Shared();
    TInt folders[KRsMaxFolders];
    TInt approve[KRsMaxFolders];
    TInt n = 0;
    TInt waiting = 0;
    for (TInt i = 0; i < sh.iFolderCount && i < KRsMaxFolders; i++)
        {
        TInt p = sh.iRes[i].iMirrorPending;
        TInt fi = sh.iFolders[i];
        if (p <= 0 || fi < 0 || fi >= iCfg->folders.Count())
            continue;
        const RsStr& name = iCfg->folders[fi]->name;
        if (aUnattended)
            {
            waiting += p;
            RsStr m("folder ");
            m.Add(name).Add(": ").AddInt(p).Add(" file(s) deleted on Android not deleted here: "
                    "automatic sync, nobody to ask. They wait for a sync by hand.");
            Log(m.c());
            continue;
            }
        TBuf<64> un;
        ToU(name, un);
        TBuf<256> q;
        q.Append(un);
        q.Append(_L(": "));
        if (p == 1)
            q.Append(_L("Delete 1 file on this phone because it was deleted on Android? It goes "
                        "to the trash folder."));
        else
            q.AppendFormat(_L("Delete %d files on this phone because they were deleted on "
                              "Android? They go to the trash folder."), p);
        TBuf<48> yes, title(_L("Deleted on Android"));
        if (p == 1)
            yes.Copy(_L("Delete 1 file"));
        else
            yes.Format(_L("Delete %d files"), p);
        TBuf<256> body;
        if (p == 1)
            body.Copy(_L("Delete 1 file on this phone because it was deleted on Android? It goes "
                         "to the trash folder."));
        else
            body.Format(_L("Delete %d files on this phone because they were deleted on "
                           "Android? They go to the trash folder."), p);
        TBuf<300> full(un);
        full.Append(_L(": "));
        full.Append(body.Left(full.MaxLength() - full.Length()));
        if (CardL(title, full, yes, _L("Keep them")))
            {
            folders[n] = fi;
            approve[n] = p;
            n++;
            Log((RsStr("folder ").Add(name).Add(": the user said yes to ").AddInt(p)
                 .Add(" deletion(s) from Android")).c());
            }
        else
            {
            waiting += p;
            Log((RsStr("folder ").Add(name).Add(": the user said no to ").AddInt(p)
                 .Add(" deletion(s) from Android: kept, asked again next sync")).c());
            }
        }
    if (waiting && !n)
        {
        iLastKind = ERsCardWarn;
        iLastTitle.Copy(_L("Deleted on Android: waiting"));
        iLastLine.Format(_L("%d file(s) kept here. Sync by hand to decide."), waiting);
        if (!iWorker->Busy())
            IdleCard();
        iDash->Refresh();
        }
    if (n && !iWorker->Busy())
        {
        sh.iFolderCount = n;
        for (TInt i = 0; i < KRsMaxFolders; i++)
            sh.iApprove[i] = 0;
        for (TInt i = 0; i < n; i++)
            {
            sh.iFolders[i] = folders[i];
            sh.iApprove[i] = approve[i];
            }
        StartJobL(ERsJobSync);
        }
    }

// a full-screen card with a verb button and a "keep" button; softkeys OK / Cancel answer too
TBool CRsAppUi::CardL(const TDesC& aTitle, const TDesC& aBody, const TDesC& aYes,
                      const TDesC& aNo)
    {
    if (iCard)
        return EFalse;
    CRsCardDialog* c = CRsCardDialog::NewL(ClientRect(), aTitle, aBody, aYes, aNo);
    CleanupStack::PushL(c);
    AddToStackL(c);
    CleanupStack::Pop(c);
    iCard = c;
    SetCbaL(R_AVKON_SOFTKEYS_OK_CANCEL);
    TBool r = EFalse;
    TRAPD(err, r = c->RunL());
    RemoveFromStack(c);
    iCard = 0;
    delete c;
    SetCbaL(iList ? R_AVKON_SOFTKEYS_OPTIONS_BACK :
            (iWorker->Busy() ? R_RS_CBA_OPTIONS_STOP : R_AVKON_SOFTKEYS_OPTIONS_EXIT));
    if (err != KErrNone)
        return EFalse;
    return r;
    }

void CRsAppUi::FinishFindL()
    {
    TRsShared& sh = iWorker->Shared();
    if (sh.iFoundCount == 0)
        {
        ErrorL(_L("No computer found. Check that retrosyncd is running and that both are on "
                  "the same Wi-Fi, or type the address in."));
        return;
        }
    TInt index = 0;
    CDesCArrayFlat* items = new (ELeave) CDesCArrayFlat(4);
    CleanupStack::PushL(items);
    for (TInt i = 0; i < sh.iFoundCount; i++)
        {
        TBuf<64> name;
        TBuf<48> host;
        RsToUnicode(sh.iFound[i].iName, name);
        RsToUnicode(sh.iFound[i].iHost, host);
        TBuf<128> item;
        item.Append(name);
        item.Append(_L(" ("));
        item.Append(host);
        item.Append(_L(")"));
        items->AppendL(item);
        }
    CAknListQueryDialog* dlg = new (ELeave) CAknListQueryDialog(&index);
    dlg->PrepareLC(R_RS_LIST_QUERY);
    dlg->SetItemTextArray(items);
    dlg->SetOwnershipType(ELbmDoesNotOwnItemArray);
    TInt ok = dlg->RunLD();
    if (ok && index >= 0 && index < sh.iFoundCount)
        {
        iCfg->server = sh.iFound[index].iHost;
        iCfg->port = sh.iFound[index].iPort;
        SaveCfg();
        if (iList && iList->Kind() == CRsSettingList::EPairing)
            {
            ToU(iCfg->server, iList->iServer);
            iList->iPort = iCfg->port;
            iList->LoadSettingsL();
            RefreshPageL();
            }
        TBuf<100> m(_L("Using "));
        TBuf<64> name;
        RsToUnicode(sh.iFound[index].iName, name);
        m.Append(name);
        InfoL(m);
        }
    CleanupStack::PopAndDestroy(items);
    }

void CRsAppUi::FinishProbeL()
    {
    TRsShared& sh = iWorker->Shared();
    TBuf<200> t;
    RsToUnicode(sh.iProbe, t);
    if (sh.iProbeOk)
        {
        TBuf<240> m(_L("Connected to "));
        m.Append(t.Left(120));
        if (iCfg->folders.Count())
            {
            TBuf<64> f;
            ToU(iCfg->folders[0]->name, f);
            m.Append(_L(" as "));
            m.Append(f);
            }
        CAknConfirmationNote* n = new (ELeave) CAknConfirmationNote(ETrue);
        n->ExecuteLD(m);
        }
    else
        {
        TBuf<240> m(_L("Could not connect: "));
        m.Append(t.Left(200));
        ErrorL(m);
        }
    }

// --------------------------------------------------------------------------
// setting lists

void CRsAppUi::OpenListL(CRsSettingList::TKind aKind, TInt aFolder)
    {
    if (iList)
        return;
    if (iWorker->Busy() && iWorker->Shared().iJob == ERsJobSync)
        {
        InfoL(_L("Wait for the sync to finish"));
        return;
        }
    CRsSettingList* l = new (ELeave) CRsSettingList(aKind);
    CleanupStack::PushL(l);
    TInt menubar = R_RS_FOLDER_MENUBAR;
    if (aKind == CRsSettingList::EPairing)
        {
        ToU(iCfg->server, l->iServer);
        l->iPort = iCfg->port;
        ToU(iCfg->key, l->iKey);
        ToU(iCfg->device, l->iDevice);
        ToU(iCfg->name, l->iName);
        l->iAuto = iCfg->autoSync != 0;
        l->iInterval = iCfg->interval;
        l->iChunkIdx = iCfg->chunk <= 16384 ? 0 : (iCfg->chunk <= 32768 ? 1 : 2);
        menubar = R_RS_PAIRING_MENUBAR;
        SetTitleL(_L("Computer and pairing"));
        }
    else if (aKind == CRsSettingList::ESettings)
        {
        l->iAuto = iCfg->autoSync != 0;
        l->iInterval = iCfg->interval;
        l->iChunkIdx = iCfg->chunk <= 16384 ? 0 : (iCfg->chunk <= 32768 ? 1 : 2);
        menubar = R_RS_SETTINGS_MENUBAR;
        SetTitleL(_L("Settings"));
        }
    else
        {
        l->iFolderObs = this;
        if (aFolder >= 0 && aFolder < iCfg->folders.Count())
            {
            RsFolder& f = *iCfg->folders[aFolder];
            ToU(f.name, l->iFolderName);
            ToU(f.local, l->iLocal);
            l->iMode = f.mode;
            l->iMirror = f.mirrorDelete != 0;
            RsStr ign;
            f.IgnoresText(ign);
            ToU(ign, l->iIgnores);
            // a name RetroSync made itself follows the phone folder
            RsStr base, autoName;
            rs_folder_auto_name(iCfg->name.c(), f.local.c(), base);
            rs_folder_unique(*iCfg, base.c(), aFolder, autoName);
            if (autoName.Eq(f.name.c()))
                ToU(autoName, l->iAutoName);
            iListTitle.Copy(_L("Edit folder"));
            }
        else
            {
            aFolder = -1;
            l->iMode = RS_SENDONLY;          // a new folder backs the phone up
            iListTitle.Copy(_L("Add folder"));
            }
        SetTitleL(iListTitle);
        }
    l->ConstructL(ClientRect(), this);
    CleanupStack::Pop(l);
    iList = l;
    iListFolder = aFolder;
    // the list only keeps the values and runs the edit dialogs; the page shows them
    iList->MakeVisible(EFalse);
    iPage = CRsPage::NewL(ClientRect(), *this);
    RemoveFromStack(iDash);
    iDash->MakeVisible(EFalse);
    AddToStackL(iPage);
    iEikonEnv->AppUiFactory()->MenuBar()->SetMenuTitleResourceId(menubar);
    SetCbaL(R_AVKON_SOFTKEYS_OPTIONS_BACK);
    RefreshPageL();
    }

// closes the settings screen without saving it (a folder that was removed)
void CRsAppUi::DropList()
    {
    if (iPage)
        {
        RemoveFromStack(iPage);
        delete iPage;
        iPage = 0;
        }
    delete iList;
    iList = 0;
    }

static void Num(TDes& aOut, TInt aN, const TDesC& aUnit)
    {
    aOut.Format(_L("%d "), aN);
    aOut.Append(aUnit);
    }

// the page shows what the (hidden) setting list holds
void CRsAppUi::RefreshPageL()
    {
    if (!iPage || !iList)
        return;
    CRsSettingList& l = *iList;
    iPage->Reset();
    if (l.Kind() == CRsSettingList::EFolder)
        {
        TRsLast* last = 0;
        RsStr nm;
        Trimmed(l.iFolderName, nm);
        if (iListFolder >= 0)
            last = Last(nm);
        TBuf<64> title(l.iFolderName.Length() ? TPtrC(l.iFolderName) : TPtrC(_L("New folder")));
        TBuf<100> line;
        TInt colour = 0;
        if (last)
            {
            ToU(last->when, line);
            line.Append(_L("  "));
            TBuf<60> t;
            ToU(last->text, t);
            line.Append(t.Left(line.MaxLength() - line.Length()));
            colour = last->state == ERsResOk ? 1 : (last->state == ERsResWarn ? 2 :
                     (last->state == ERsResFail ? 3 : 0));
            }
        else
            line.Copy(_L("Not synced yet"));
        iPage->AddStatus(colour, title, line);
        iPage->AddSection(_L("Direction"));
        iPage->AddSegment(_L("Two-way"), _L("Backup"), _L("To phone"), l.iMode);
        iPage->AddField(ERsSetFolderLocal, _L("Folder on this phone"), l.iLocal);
        iPage->AddField(ERsSetFolderName, _L("Name on the computer/Android"), l.iFolderName);
        iPage->AddField(ERsSetFolderIgnores, _L("Ignore (e.g. *.tmp, cache)"), l.iIgnores);
        if (l.iMode == RS_MODE_BACKUP)
            iPage->AddSwitch(ERsSetFolderMirror, _L("Delete here when deleted on Android"),
                             l.iMirror);
        if (iListFolder >= 0)
            iPage->SetButtons(ERsCmdRemoveFolder, _L("Remove"), ERsCmdSyncFolder,
                              _L("Sync this folder"));
        else
            iPage->SetButtons(0, KNullDesC, ERsCmdBack, _L("Add folder"));
        }
    else
        {
        TBool paired = !iCfg->server.Empty() && !iCfg->key.Empty();
        TBuf<64> title;
        TBuf<100> line;
        if (paired)
            {
            if (iCfg->serverName.Empty())
                title.Copy(_L("Computer"));
            else
                ToU(iCfg->serverName, title);
            TBuf<60> a;
            ToU(iCfg->server, a);
            line.Copy(a);
            line.AppendFormat(_L(" : %d  paired"), iCfg->port);
            }
        else
            {
            title.Copy(_L("Not paired"));
            line.Copy(_L("Scan the QR code, or type the address and key"));
            }
        iPage->AddStatus(paired ? 1 : 2, title, line);
        iPage->AddAction(ERsCmdScanQr, _L("Scan QR to pair"), KNullDesC);
        iPage->AddAction(ERsCmdFind, _L("Find computer on Wi-Fi"), KNullDesC);
        iPage->AddAction(ERsCmdTest, _L("Test connection"), KNullDesC);
        iPage->AddAction(ERsCmdForgetAp, _L("Forget access point"), KNullDesC);
        iPage->AddSection(_L("Computer"));
        iPage->AddField(ERsSetServer, _L("Computer address (IP or name)"), l.iServer);
        TBuf<12> port;
        port.AppendNum(l.iPort);
        iPage->AddField(ERsSetPort, _L("Port"), port);
        TBuf<RS_TEXT_MAX> key;
        if (l.iKey.Length())
            key.Copy(_L("set (")), key.AppendNum(l.iKey.Length()), key.Append(_L(" characters)"));
        iPage->AddField(ERsSetKey, _L("Pairing key"), key);
        iPage->AddField(ERsSetDevice, _L("Device ID (as in retrosyncd.conf)"), l.iDevice);
        iPage->AddField(ERsSetName, _L("This phone's name"), l.iName);
        iPage->AddSection(_L("Sync"));
        iPage->AddSwitch(ERsSetAuto, _L("Sync when the app opens"), l.iAuto);
        TBuf<24> iv;
        if (l.iInterval > 0)
            Num(iv, l.iInterval, _L("minutes"));
        else
            iv.Copy(_L("Off"));
        iPage->AddField(ERsSetInterval, _L("Sync every"), iv);
        iPage->AddField(ERsSetChunk, _L("Transfer chunk size"),
                        l.iChunkIdx == 0 ? _L("16 KB") : (l.iChunkIdx == 1 ? _L("32 KB") :
                                                          _L("64 KB")));
        iPage->AddAction(ERsCmdForgetHistory, _L("Forget sync history"), KNullDesC);
        }
    iPage->Redraw();
    }

void CRsAppUi::PageSegmentL(TInt aIndex)
    {
    if (!iList || iList->Kind() != CRsSettingList::EFolder)
        return;
    iList->SetModeL(aIndex);
    RefreshPageL();
    }

void CRsAppUi::PageActivateL(TInt aId)
    {
    if (!iList)
        return;
    switch (aId)
        {
        case ERsSetAuto:
            iList->iAuto = !iList->iAuto;
            iList->LoadSettingsL();
            break;
        case ERsSetFolderMirror:
            iList->iMirror = !iList->iMirror;
            iList->LoadSettingsL();
            break;
        case ERsCmdBack:
            CloseListL();
            return;
        case ERsCmdSyncFolder:
            {
            TInt f = iListFolder;
            if (f >= 0 && CloseListL())
                StartSyncL(f);
            return;
            }
        case ERsCmdRemoveFolder:
            {
            TInt f = iListFolder;
            if (f < 0 || f >= iCfg->folders.Count())
                return;
            TBuf<64> name;
            ToU(iCfg->folders[f]->name, name);
            TBuf<160> q(_L("Remove "));
            q.Append(name);
            q.Append(_L(" from RetroSync? The files stay on the phone."));
            if (ConfirmL(q))
                {
                iCfg->RemoveFolder(f);
                SaveCfg();
                DropList();
                ShowDashL();
                }
            return;
            }
        case ERsCmdScanQr:
        case ERsCmdFind:
        case ERsCmdTest:
        case ERsCmdForgetAp:
        case ERsCmdForgetHistory:
            HandleCommandL(aId);
            break;
        default:
            iList->EditByIdL(aId);
            break;
        }
    RefreshPageL();
    }

TBool CRsAppUi::ApplyListL()
    {
    iList->StoreSettingsL();
    CRsSettingList& l = *iList;
    if (l.Kind() == CRsSettingList::EPairing)
        {
        RsStr oldServer(iCfg->server);
        Trimmed(l.iServer, iCfg->server);
        if (!iCfg->server.Eq(oldServer.c()))
            iCfg->serverName.Clear();      // the name came with the old address
        iCfg->port = l.iPort > 0 ? l.iPort : RS_DEFAULT_PORT;
        Trimmed(l.iKey, iCfg->key);
        iCfg->key.Lower();
        RsStr dev;
        Trimmed(l.iDevice, dev);
        dev.Replace(' ', '-');
        if (!dev.Empty())
            iCfg->device = dev;
        RsStr name;
        Trimmed(l.iName, name);
        if (!name.Empty())
            iCfg->name = name;
        iCfg->autoSync = l.iAuto ? 1 : 0;
        iCfg->interval = l.iInterval < 0 ? 0 : l.iInterval;
        iCfg->chunk = l.iChunkIdx == 0 ? 16384 : (l.iChunkIdx == 1 ? 32768 : 65536);
        iMinutes = 0;
        SaveCfg();
        return ETrue;
        }
    if (l.Kind() == CRsSettingList::ESettings)
        {
        iCfg->autoSync = l.iAuto ? 1 : 0;
        iCfg->interval = l.iInterval < 0 ? 0 : l.iInterval;
        iCfg->chunk = l.iChunkIdx == 0 ? 16384 : (l.iChunkIdx == 1 ? 32768 : 65536);
        iMinutes = 0;
        SaveCfg();
        return ETrue;
        }
    // a folder
    RsStr name, local, ign;
    Trimmed(l.iFolderName, name);
    Trimmed(l.iLocal, local);
    Trimmed(l.iIgnores, ign);
    if (name.Empty() && local.Empty())
        {
        if (iListFolder < 0)
            {
            InfoL(_L("No folder chosen: nothing added"));
            return ETrue;
            }
        InfoL(_L("Choose the folder on this phone"));
        return EFalse;
        }
    if (local.Empty())
        DefaultLocal(name, local);
    RsStr norm;
    if (!rs_local_norm(local.c(), norm))
        {
        TBuf<120> m;
        RsToUnicode(rs_local_check_text(RS_LOCAL_BAD), m);
        ErrorL(m);
        return EFalse;
        }
    local = norm;
    ToU(local, l.iLocal);
    // new or moved: no drive root, no system folder, nothing synced twice
    if (iListFolder < 0 || iListFolder >= iCfg->folders.Count() ||
        !SameLocal(iCfg->folders[iListFolder]->local, local))
        {
        TInt other = -1;
        TInt code = rs_local_check(*iCfg, local.c(), iListFolder, &other);
        if (code != RS_LOCAL_OK)
            {
            TBuf<200> m;
            CheckText(code, other, m);
            ErrorL(m);
            return EFalse;
            }
        }
    if (name.Empty())
        {
        RsStr base;
        rs_folder_auto_name(iCfg->name.c(), local.c(), base);
        rs_folder_unique(*iCfg, base.c(), iListFolder, name);
        ToU(name, l.iFolderName);
        }
    TInt other = iCfg->IndexOf(name.c());
    if (other >= 0 && other != iListFolder)
        {
        InfoL(_L("There is already a folder with this name"));
        return EFalse;
        }
    if (iPlat->MkDirs(local.c()) != 0)
        {
        ErrorL(_L("Could not create the folder on the phone. Check the path, e.g. "
                  "E:\\Images"));
        return EFalse;
        }
    RsFolder* f;
    if (iListFolder >= 0 && iListFolder < iCfg->folders.Count())
        f = iCfg->folders[iListFolder];
    else
        {
        f = new (ELeave) RsFolder;
        iCfg->AddFolder(f);
        iListFolder = iCfg->folders.Count() - 1;
        }
    TBool mirrorWasOn = f->mirrorDelete != 0 && f->name.Eq(name.c());
    f->name = name;
    f->local = local;
    f->mode = l.iMode;
    f->SetIgnores(ign.c());
    f->mirrorDelete = l.iMirror ? 1 : 0;
    SaveCfg();
    if (f->mirrorDelete && !mirrorWasOn)
        {
        // (again) on: the first sync asks before it deletes anything
        RsStr dir, marker;
        iCfg->StateDir(dir);
        rs_mirror_marker(*iPlat, dir.c(), f->name.c(), marker);
        iPlat->Remove(marker.c());
        Log((RsStr("folder ").Add(f->name).Add(": delete on this phone when deleted on Android "
             "turned on")).c());
        if (f->mode == RS_SENDONLY)
            {
            RsStr t("When you delete a photo or video on Android, the next sync moves this "
                    "phone's copy to RetroSync's trash folder (");
            t.Add(dir).AddC('\\').Add("trash). Only files this phone sent and has not changed "
                    "since. New files still only go from the phone to Android.\n\nThe first sync "
                    "asks you first, and so does any sync that would remove more than 10 files "
                    "(or a quarter of the folder).");
            HBufC* body = HBufC::NewLC(t.Len() + 8);
            TPtr bp = body->Des();
            RsToUnicode(t.c(), bp);
            MessageL(_L("Deleted on Android"), *body);
            CleanupStack::PopAndDestroy(body);
            }
        }
    else if (!f->mirrorDelete && mirrorWasOn)
        Log((RsStr("folder ").Add(f->name).Add(": delete on this phone when deleted on Android "
             "turned off")).c());
    return ETrue;
    }

TBool CRsAppUi::CloseListL()
    {
    if (!iList)
        return ETrue;
    TBool added = iList->Kind() == CRsSettingList::EFolder && iListFolder < 0;
    TBool pairing = iList->Kind() == CRsSettingList::EPairing;
    TBool wasPaired = !iCfg->server.Empty() && !iCfg->key.Empty();
    if (!ApplyListL())
        return EFalse;
    DropList();
    ShowDashL();
    if (added && iListFolder >= 0)
        {
        iDash->SetFocusIndex(iListFolder + 1);
        iDash->Refresh();
        InfoL(_L("Added. The Android RetroSync makes the folder on the first sync (a PC "
                 "needs it in retrosyncd.conf). OK syncs."));
        }
    if (pairing && !wasPaired && !iCfg->server.Empty() && !iCfg->key.Empty())
        OfferFoldersL();
    return ETrue;
    }

void CRsAppUi::ShowDashL()
    {
    iDash->MakeVisible(ETrue);
    AddToStackL(iDash);
    iEikonEnv->AppUiFactory()->MenuBar()->SetMenuTitleResourceId(R_RS_MAIN_MENUBAR);
    SetCbaL(iWorker->Busy() ? R_RS_CBA_OPTIONS_STOP : R_AVKON_SOFTKEYS_OPTIONS_EXIT);
    SetTitleL(KAppTitle);
    RefreshL();
    if (iWorker->Busy())
        Poll();
    iDash->DrawNow();
    }

void CRsAppUi::SetCbaL(TInt aResource)
    {
    CEikButtonGroupContainer* cba = Cba();
    if (cba)
        {
        cba->SetCommandSetL(aResource);
        cba->DrawDeferred();
        }
    }

void CRsAppUi::SetTitleL(const TDesC& aTitle)
    {
    CEikStatusPane* sp = StatusPane();
    if (!sp)
        return;
    CAknTitlePane* tp = (CAknTitlePane*)sp->ControlL(TUid::Uid(EEikStatusPaneUidTitle));
    tp->SetTextL(aTitle);
    }

// --------------------------------------------------------------------------
// commands

void CRsAppUi::HandleCommandL(TInt aCommand)
    {
    switch (aCommand)
        {
        case EAknSoftkeyExit:
        case EEikCmdExit:
        case EAknCmdExit:
            if (iCard)
                iCard->Finish(EFalse);
            Exit();
            break;
        case EAknSoftkeyBack:
            if (iBrowser)
                {
                iBrowser->UpL();
                break;
                }
            // fall through
        case ERsCmdBack:
            // a search or test still reads the settings: let it finish first
            if (iWorker->Busy())
                InfoL(_L("One moment, still talking to the computer"));
            else
                CloseListL();
            break;
        case ERsCmdSyncAll:
            StartSyncL(-1);
            break;
        case ERsCmdSyncFolder:
            if (CurrentFolder() >= 0)
                StartSyncL(CurrentFolder());
            break;
        case ERsCmdStop:
            if (iWorker->Busy())
                {
                iWorker->Stop();
                iStopping = 1;
                Poll();
                }
            break;
        case ERsCmdAddFolder:
            OpenListL(CRsSettingList::EFolder, -1);
            if (iList && iList->Kind() == CRsSettingList::EFolder)
                BrowseFolderL();         // the phone folder first: the name follows it
            break;
        case ERsCmdAddCommon:
            if (!iWorker->Busy())
                AddCommonL(EFalse);
            break;
        case ERsCmdChooseFolder:
            BrowseFolderL();
            break;
        case ERsCmdBrowseSelect:
            if (iBrowser)
                iBrowser->SelectHereL();
            break;
        case ERsCmdBrowseOpen:
            if (iBrowser)
                iBrowser->OpenL();
            break;
        case ERsCmdBrowseUp:
            if (iBrowser)
                iBrowser->UpL();
            break;
        case ERsCmdBrowseType:
            if (iBrowser)
                TypePathL();
            break;
        case ERsCmdBrowseCancel:
            if (iBrowser)
                iBrowser->Cancel();
            break;
        case ERsCmdEditFolder:
            if (CurrentFolder() >= 0)
                OpenListL(CRsSettingList::EFolder, CurrentFolder());
            break;
        case ERsCmdRemoveFolder:
            {
            TInt f = CurrentFolder();
            if (f < 0 || iWorker->Busy())
                break;
            TBuf<64> name;
            ToU(iCfg->folders[f]->name, name);
            TBuf<160> q(_L("Remove "));
            q.Append(name);
            q.Append(_L(" from RetroSync? The files stay on the phone."));
            if (ConfirmL(q))
                {
                iCfg->RemoveFolder(f);
                SaveCfg();
                RefreshL();
                }
            break;
            }
        case ERsCmdPairing:
            OpenListL(CRsSettingList::EPairing, -1);
            break;
        case ERsCmdScanQr:
            StartScanL();
            break;
        case EAknSoftkeyOk:
            if (iCard)
                iCard->Finish(ETrue);
            break;
        case EAknSoftkeyCancel:
            if (iCard)
                {
                iCard->Finish(EFalse);
                break;
                }
            if (iScan)
                {
                Log("qr scan: cancelled");
                CloseScan();
                }
            break;
        case ERsCmdSettings:
            OpenListL(CRsSettingList::EPairing, -1);
            break;
        case ERsCmdChange:
            if (iPage)
                iPage->ActivateFocusL();
            break;
        case ERsCmdFind:
            {
            if (iWorker->Busy())
                break;
            if (iList)
                ApplyListL();
            CAknInformationNote* n = new (ELeave) CAknInformationNote(EFalse);
            n->ExecuteLD(_L("Looking for RetroSync on the Wi-Fi network..."));
            StartJobL(ERsJobFind);
            break;
            }
        case ERsCmdTest:
            if (iWorker->Busy())
                break;
            if (iList)
                ApplyListL();
            if (iCfg->server.Empty() || iCfg->key.Empty())
                {
                InfoL(_L("Set the computer address and the key first"));
                break;
                }
            InfoL(_L("Connecting..."));
            StartJobL(ERsJobProbe);
            break;
        case ERsCmdForgetHistory:
            if (ConfirmL(_L("Forget what was synced? The next sync compares every file "
                            "again. Nothing is deleted.")))
                ForgetHistoryL();
            break;
        case ERsCmdForgetAp:
            iCfg->iap = 0;
            SaveCfg();
            InfoL(_L("The next sync asks for the access point"));
            break;
        case ERsCmdLog:
            ShowLogL();
            break;
        case ERsCmdAbout:
            AboutL();
            break;
        default:
            break;
        }
    }

void CRsAppUi::DynInitMenuPaneL(TInt aResourceId, CEikMenuPane* aMenuPane)
    {
    TBool busy = iWorker->Busy();
    if (aResourceId == R_RS_MAIN_MENU)
        {
        TBool noFolder = CurrentFolder() < 0;
        aMenuPane->SetItemDimmed(ERsCmdScanQr, busy);
        aMenuPane->SetItemDimmed(ERsCmdSyncAll, busy);
        aMenuPane->SetItemDimmed(ERsCmdSyncFolder, busy || noFolder);
        aMenuPane->SetItemDimmed(ERsCmdStop, !busy);
        aMenuPane->SetItemDimmed(ERsCmdAddFolder, busy);
        aMenuPane->SetItemDimmed(ERsCmdAddCommon, busy);
        aMenuPane->SetItemDimmed(ERsCmdEditFolder, busy || noFolder);
        aMenuPane->SetItemDimmed(ERsCmdRemoveFolder, busy || noFolder);
        aMenuPane->SetItemDimmed(ERsCmdPairing, busy);
        aMenuPane->SetItemDimmed(ERsCmdSettings, busy);
        }
    else if (aResourceId == R_RS_BROWSE_MENU && iBrowser)
        {
        TBool drives = iBrowser->AtDrives();
        aMenuPane->SetItemDimmed(ERsCmdBrowseSelect, drives || iBrowser->Path().Length() <= 3);
        aMenuPane->SetItemDimmed(ERsCmdBrowseOpen, !iBrowser->CanOpen());
        aMenuPane->SetItemDimmed(ERsCmdBrowseUp, drives);
        }
    else if (aResourceId == R_RS_PAIRING_MENU)
        {
        aMenuPane->SetItemDimmed(ERsCmdScanQr, busy);
        aMenuPane->SetItemDimmed(ERsCmdFind, busy);
        aMenuPane->SetItemDimmed(ERsCmdTest, busy);
        }
    }

void CRsAppUi::HandleResourceChangeL(TInt aType)
    {
    CAknAppUi::HandleResourceChangeL(aType);
    if (aType == KEikDynamicLayoutVariantSwitch)
        {
        if (iDash)
            iDash->SetRect(ClientRect());
        if (iList)
            iList->SetRect(ClientRect());
        if (iPage)
            {
            iPage->SetRect(ClientRect());
            iPage->Redraw();
            }
        if (iScan)
            iScan->SetRect(ClientRect());
        if (iBrowser)
            iBrowser->SetRect(ClientRect());
        }
    }

void CRsAppUi::HandleForegroundEventL(TBool aForeground)
    {
    CAknAppUi::HandleForegroundEventL(aForeground);
    // another app (or a call) in front: give the camera back at once
    if (!aForeground && iScan)
        {
        Log("qr scan: app went to the background, scan stopped");
        CloseScan();
        }
    }

// --------------------------------------------------------------------------
// scan QR to pair

void CRsAppUi::StartScanL()
    {
    if (iScan)
        return;
    if (iWorker->Busy())
        {
        InfoL(_L("Wait for the sync to finish"));
        return;
        }
    if (iList)
        {
        // from the pairing screen: keep what was typed there, then scan
        if (!CloseListL())
            return;
        }
    Log("qr scan: start");
    CRsQrScanView* v = CRsQrScanView::NewL(ClientRect(), *this, *iPlat);
    CleanupStack::PushL(v);
    RemoveFromStack(iDash);
    iDash->MakeVisible(EFalse);
    AddToStackL(v);
    CleanupStack::Pop(v);
    iScan = v;
    SetCbaL(R_AVKON_SOFTKEYS_CANCEL);
    SetTitleL(_L("Scan QR to pair"));
    iScan->DrawNow();
    TInt err = iScan->Start();
    if (err != KErrNone)
        {
        CloseScan();
        QrScanDoneL(err, 0);
        }
    }

void CRsAppUi::CloseScan()
    {
    if (!iScan)
        return;
    RemoveFromStack(iScan);
    delete iScan;                // stops the viewfinder, releases the camera
    iScan = 0;
    TRAP_IGNORE(ShowDashL());
    }

void CRsAppUi::QrScanDoneL(TInt aResult, const RsPairing* aPairing)
    {
    // copy first: aPairing lives in the view that CloseScan deletes
    RsPairing p;
    rs_memset(&p, 0, sizeof(p));
    if (aPairing)
        p = *aPairing;
    CloseScan();
    if (aResult == KErrNone && aPairing)
        {
        iCfg->server = p.host;
        iCfg->port = p.port;
        iCfg->key = p.key;
        iCfg->serverName = p.name;
        // the device ID and this phone's name stay as they are
        SaveCfg();
        iLastTitle.Zero();
        RefreshL();
        RsStr m("Paired with ");
        m.Add(p.name).Add("\n").Add(p.host).AddC(':').AddInt(p.port);
        TBuf<100> t;
        RsToUnicode(m.c(), t);
        CAknConfirmationNote* n = new (ELeave) CAknConfirmationNote(ETrue);
        n->ExecuteLD(t);
        // after the test result: "Choose folders to sync now?"
        iOfferFolders = iCfg->folders.Count() == 0;
        HandleCommandL(ERsCmdTest);       // and show whether it answers
        if (!iWorker->Busy() && iOfferFolders)
            {
            iOfferFolders = EFalse;
            OfferFoldersL();
            }
        return;
        }
    switch (aResult)
        {
        case KErrCancel:
            break;
        case KErrTimedOut:
            ErrorL(_L("No pairing code found in 60 seconds. Show the RetroSync QR code on the "
                      "computer or phone, hold this phone 15-30 cm from it and try again, or "
                      "type the address in Options > Computer and pairing."));
            break;
        case KErrInUse:
        case KErrAccessDenied:
            ErrorL(_L("The camera is in use by another app. Close it and try again."));
            break;
        case KErrNotFound:
        case KErrNotSupported:
        case KErrHardwareNotAvailable:
            ErrorL(_L("No usable camera. Type the address in Options > Computer and "
                      "pairing."));
            break;
        case KErrPermissionDenied:
            ErrorL(_L("No permission to use the camera."));
            break;
        case KErrNotReady:
            ErrorL(_L("The camera gives no picture. Try again, or type the address in "
                      "Options > Computer and pairing."));
            break;
        case KErrNoMemory:
            ErrorL(_L("Not enough memory for the camera. Close other apps and try again."));
            break;
        default:
            {
            TBuf<80> m;
            m.Format(_L("Camera error %d. Try again, or type the address in."), aResult);
            ErrorL(m);
            break;
            }
        }
    }

// --------------------------------------------------------------------------
// choosing phone folders

void CRsAppUi::BrowseFolderL()
    {
    if (iBrowser || !iList || iList->Kind() != CRsSettingList::EFolder)
        return;
    TFileName start;
    start.Copy(iList->iLocal.Left(start.MaxLength()));
    CRsFolderBrowser* b = CRsFolderBrowser::NewL(ClientRect(), *this, iPlat->Fs(), start);
    CleanupStack::PushL(b);
    AddToStackL(b);
    CleanupStack::Pop(b);
    iBrowser = b;
    RemoveFromStack(iPage);
    iPage->MakeVisible(EFalse);
    iEikonEnv->AppUiFactory()->MenuBar()->SetMenuTitleResourceId(R_RS_BROWSE_MENUBAR);
    SetCbaL(R_AVKON_SOFTKEYS_OPTIONS_BACK);
    BrowserMovedL();
    iBrowser->DrawNow();
    }

void CRsAppUi::BrowserMovedL()
    {
    if (!iBrowser)
        return;                  // still being built
    if (iBrowser->AtDrives())
        SetTitleL(_L("Choose a drive"));
    else
        {
        // the end of a long path is the part that tells folders apart
        const TDesC& p = iBrowser->Path();
        SetTitleL(p.Length() > 40 ? p.Right(40) : p);
        }
    }

void CRsAppUi::BrowserDone(TInt aResult, const TDesC& aPath)
    {
    // called from inside the browser's key handling: finish later
    iBrowseResult = aResult;
    iBrowsePath.Copy(aPath.Left(iBrowsePath.MaxLength()));
    iBrowseCb->CallBack();
    }

TInt CRsAppUi::BrowseCb(TAny* aSelf)
    {
    CRsAppUi* self = (CRsAppUi*)aSelf;
    TRAPD(err, self->BrowseFinishL());
    if (err != KErrNone && self->iBrowser)
        self->iBrowser->Rearm();
    return 0;
    }

void CRsAppUi::BrowseFinishL()
    {
    if (!iBrowser)
        return;
    if (iBrowseResult == KErrNone && !UseFolderL(iBrowsePath))
        {
        iBrowser->Rearm();       // refused, and the note said why: pick again
        return;
        }
    CloseBrowserL();
    }

void CRsAppUi::CloseBrowserL()
    {
    if (!iBrowser)
        return;
    RemoveFromStack(iBrowser);
    delete iBrowser;
    iBrowser = 0;
    if (!iList)
        {
        ShowDashL();
        return;
        }
    iPage->MakeVisible(ETrue);
    AddToStackL(iPage);
    iEikonEnv->AppUiFactory()->MenuBar()->SetMenuTitleResourceId(R_RS_FOLDER_MENUBAR);
    SetCbaL(R_AVKON_SOFTKEYS_OPTIONS_BACK);
    SetTitleL(iListTitle);
    RefreshPageL();
    }

void CRsAppUi::CheckText(TInt aCode, TInt aOther, TDes& aOut)
    {
    RsStr m(rs_local_check_text(aCode));
    if (aOther >= 0 && aOther < iCfg->folders.Count())
        m.Add(" (").Add(iCfg->folders[aOther]->name).Add(": ")
            .Add(iCfg->folders[aOther]->local).Add(")");
    ToU(m, aOut);
    }

TBool CRsAppUi::UseFolderL(const TDesC& aPath)
    {
    if (!iList)
        return ETrue;
    RsStr raw, local;
    RsToUtf8(aPath, raw);
    if (!rs_local_norm(raw.c(), local))
        {
        TBuf<120> m;
        RsToUnicode(rs_local_check_text(RS_LOCAL_BAD), m);
        ErrorL(m);
        return EFalse;
        }
    TInt other = -1;
    TInt code = rs_local_check(*iCfg, local.c(), iListFolder, &other);
    // the folder being edited may stay where it is, even if it was nested before
    if (code != RS_LOCAL_OK && iListFolder >= 0 && iListFolder < iCfg->folders.Count() &&
        SameLocal(iCfg->folders[iListFolder]->local, local))
        code = RS_LOCAL_OK;
    if (code != RS_LOCAL_OK)
        {
        TBuf<200> m;
        CheckText(code, other, m);
        ErrorL(m);
        return EFalse;
        }
    ToU(local, iList->iLocal);
    // the name on the computer follows the phone folder while it is empty
    // or still the one made automatically
    RsStr cur, autoCur;
    Trimmed(iList->iFolderName, cur);
    Trimmed(iList->iAutoName, autoCur);
    if (cur.Empty() || (!autoCur.Empty() && cur.Eq(autoCur.c())))
        {
        RsStr base, name;
        rs_folder_auto_name(iCfg->name.c(), local.c(), base);
        rs_folder_unique(*iCfg, base.c(), iListFolder, name);
        ToU(name, iList->iFolderName);
        iList->iAutoName.Copy(iList->iFolderName);
        }
    iList->LoadSettingsL();
    RefreshPageL();
    return ETrue;
    }

void CRsAppUi::TypePathL()
    {
    TBuf<RS_TEXT_MAX> path;
    if (iBrowser && !iBrowser->AtDrives())
        path.Copy(iBrowser->Path().Left(path.MaxLength()));
    else
        path.Copy(_L("E:\\"));
    CAknTextQueryDialog* q = CAknTextQueryDialog::NewL(path);
    if (!q->ExecuteLD(R_RS_PATH_QUERY))
        return;
    if (UseFolderL(path))
        CloseBrowserL();
    }

static void AppendIconL(CAknIconArray* aIcons, const TAknsItemID& aId, TInt aBmp, TInt aMask)
    {
    CGulIcon* icon = AknsUtils::CreateGulIconL(AknsUtils::SkinInstance(), aId,
                                               AknIconUtils::AvkonIconFileName(), aBmp, aMask);
    CleanupStack::PushL(icon);
    aIcons->AppendL(icon);
    CleanupStack::Pop(icon);
    }

TBool CRsAppUi::AddCommonL(TBool aQuietIfNone)
    {
    if (iWorker->Busy() && iWorker->Shared().iJob == ERsJobSync)
        {
        InfoL(_L("Wait for the sync to finish"));
        return ETrue;
        }
    const TInt n = rs_preset_count();
    bool present[16];
    for (TInt i = 0; i < n && i < 16; i++)
        present[i] = iPlat->Stat(rs_preset(i).path, 0, 0) == RS_DIR;
    RsVec<int> offer, skipped;
    rs_presets_offer(*iCfg, present, offer, skipped);
    if (offer.Count() == 0)
        {
        if (!aQuietIfNone)
            {
            if (skipped.Count())
                InfoL(_L("The photo, video and music folders found are already synced"));
            else
                InfoL(_L("No photo, video or music folders found. Use Add folder to pick "
                         "any folder."));
            }
        return EFalse;
        }
    CDesCArrayFlat* items = new (ELeave) CDesCArrayFlat(8);
    CleanupStack::PushL(items);
    for (TInt i = 0; i < offer.Count(); i++)
        {
        RsStr t("1\t");
        t.Add(rs_preset(offer[i]).label).Add("  ").Add(rs_preset(offer[i]).path);
        TBuf<100> u;
        ToU(t, u);
        items->AppendL(u);
        }
    CArrayFixFlat<TInt>* sel = new (ELeave) CArrayFixFlat<TInt>(8);
    CleanupStack::PushL(sel);
    CAknListQueryDialog* dlg = new (ELeave) CAknListQueryDialog(sel);
    dlg->PrepareLC(R_RS_COMMON_QUERY);
    dlg->SetItemTextArray(items);
    dlg->SetOwnershipType(ELbmDoesNotOwnItemArray);
    CAknIconArray* icons = new (ELeave) CAknIconArray(2);
    CleanupStack::PushL(icons);
    AppendIconL(icons, KAknsIIDQgnPropCheckboxOn, EMbmAvkonQgn_prop_checkbox_on,
                EMbmAvkonQgn_prop_checkbox_on_mask);
    AppendIconL(icons, KAknsIIDQgnPropCheckboxOff, EMbmAvkonQgn_prop_checkbox_off,
                EMbmAvkonQgn_prop_checkbox_off_mask);
    dlg->SetIconArrayL(icons);           // the dialog owns them now
    CleanupStack::Pop(icons);
    for (TInt i = 0; i < offer.Count(); i++)
        {
        if (rs_preset(offer[i]).ticked)
            dlg->ListBox()->View()->SelectItemL(i);
        }
    TInt ok = dlg->RunLD();
    if (ok && sel->Count())
        {
        RsStr names;
        TInt added = 0, first = -1;
        for (TInt k = 0; k < sel->Count(); k++)
            {
            TInt row = sel->At(k);
            if (row < 0 || row >= offer.Count())
                continue;
            int r = rs_folder_add_auto(*iCfg, rs_preset(offer[row]).path, RS_SENDONLY);
            if (r < 0)
                continue;        // cannot happen: offered ones passed the check
            if (first < 0)
                first = r;
            if (added)
                names.Add(", ");
            names.Add(iCfg->folders[r]->name);
            added++;
            }
        if (added)
            {
            SaveCfg();
            RsStr log("added common folders: ");
            log.Add(names);
            Log(log.c());
            iLastTitle.Zero();
            RefreshL();
            iDash->SetFocusIndex(first + 1);
            iDash->Refresh();
            RsStr m;
            m.AddInt(added).Add(added == 1 ? " folder added" : " folders added")
                .Add(", phone to computer: ").Add(names).Add(". OK on the top card syncs.");
            HBufC* body = HBufC::NewLC(m.Len() + 1);
            TPtr bp = body->Des();
            RsToUnicode(m.c(), bp);
            InfoL(*body);
            CleanupStack::PopAndDestroy(body);
            }
        }
    CleanupStack::PopAndDestroy(sel);
    CleanupStack::PopAndDestroy(items);
    return ETrue;
    }

void CRsAppUi::OfferFoldersL()
    {
    if (iCfg->folders.Count() || iList || iScan || iBrowser)
        return;
    if (!ConfirmL(_L("Choose folders to sync now?")))
        return;
    if (!AddCommonL(ETrue))
        {
        InfoL(_L("No photo or video folders found. Pick a folder on the phone."));
        OpenListL(CRsSettingList::EFolder, -1);
        BrowseFolderL();
        }
    }

// --------------------------------------------------------------------------
// small things

void CRsAppUi::InfoL(const TDesC& aText)
    {
    CAknInformationNote* n = new (ELeave) CAknInformationNote(ETrue);
    n->ExecuteLD(aText);
    }

void CRsAppUi::ErrorL(const TDesC& aText)
    {
    CAknErrorNote* n = new (ELeave) CAknErrorNote(ETrue);
    n->ExecuteLD(aText);
    }

TBool CRsAppUi::ConfirmL(const TDesC& aText)
    {
    CAknQueryDialog* q = CAknQueryDialog::NewL();
    return q->ExecuteLD(R_RS_CONFIRM_QUERY, aText) != 0;
    }

void CRsAppUi::MessageL(const TDesC& aHead, const TDesC& aBody)
    {
    CAknMessageQueryDialog* dlg = CAknMessageQueryDialog::NewL(const_cast<TDesC&>(aBody));
    dlg->PrepareLC(R_AVKON_MESSAGE_QUERY_DIALOG);
    dlg->QueryHeading()->SetTextL(aHead);
    dlg->RunLD();
    }

void CRsAppUi::ShowLogL()
    {
    const char* logs[2] = { "E:\\retrosync_log.txt", "C:\\Data\\retrosync_log.txt" };
    RsStr text;
    for (TInt i = 0; i < 2 && text.Empty(); i++)
        {
        RsFile* f = iPlat->Open(logs[i], RS_READ);
        if (!f)
            continue;
        rs_i64 size = f->Size();
        if (size > 3000)
            f->Seek(size - 3000);
        char buf[1024];
        int n;
        while ((n = f->Read(buf, sizeof(buf))) > 0)
            text.Add(buf, n);
        delete f;
        }
    if (text.Empty())
        text = "(no log yet)";
    else
        {
        // start at a line boundary
        int nl = text.FindC('\n');
        if (nl >= 0 && nl < 200)
            text = text.Sub(nl + 1);
        }
    HBufC* body = HBufC::NewLC(text.Len() + 1);
    TPtr bp = body->Des();
    RsToUnicode(text.c(), bp);
    MessageL(_L("Log"), *body);
    CleanupStack::PopAndDestroy(body);
    }

void CRsAppUi::AboutL()
    {
    RsStr t("Keeps phone folders in sync with a computer running retrosyncd, over Wi-Fi.\n\n"
            "Native C++ for S60 3rd Edition FP1 and FP2 (N82, N79).\n\nDevice ID: ");
    t.Add(iCfg->device).Add("\nSettings: ").Add(iCfg->path);
    HBufC* body = HBufC::NewLC(t.Len() + 1);
    TPtr bp = body->Des();
    RsToUnicode(t.c(), bp);
    MessageL(_L("RetroSync " RS_VERSION), *body);
    CleanupStack::PopAndDestroy(body);
    }

class TRsCountSink : public RsDirSink
    {
public:
    TRsCountSink(CRsSymbianPlatform& aPlat, const RsStr& aDir)
        : iPlat(aPlat), iDir(aDir), iCount(0) {}
    void Entry(const char* name, bool isDir, rs_i64, rs_i64)
        {
        if (isDir)
            return;
        RsStr p;
        rs_path_join(iPlat, iDir.c(), name, p);
        if (iPlat.Remove(p.c()) == 0)
            iCount++;
        }
    CRsSymbianPlatform& iPlat;
    RsStr iDir;
    TInt iCount;
    };

void CRsAppUi::ForgetHistoryL()
    {
    RsStr dir, sd;
    iCfg->StateDir(dir);
    rs_path_join(*iPlat, dir.c(), "state", sd);
    TRsCountSink sink(*iPlat, sd);
    iPlat->ListDir(sd.c(), sink);
    for (TInt i = 0; i < iLast.Count(); i++)
        delete iLast[i];
    iLast.Clear();
    SaveLast();
    iLastTitle.Zero();
    RefreshL();
    TBuf<100> m;
    m.Format(_L("Forgot %d folder(s). The next sync compares everything."), sink.iCount);
    InfoL(m);
    }
