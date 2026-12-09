// RetroSync native: the folder browser (see rsbrowser.h).
//
// One RFs::GetDir per folder opened, asking for directories only
// (KEntryAttDir | KEntryAttMatchExclusive), sorted by name: the file server
// walks the folder once and hands back just the folder entries, so a camera
// folder with thousands of photos costs one directory walk and no memory per
// photo. No file counts or sizes (that would mean walking every subfolder).
#include "rsbrowser.h"

#include <aknlists.h>
#include <akniconarray.h>
#include <akniconutils.h>
#include <aknsutils.h>
#include <aknsconstants.h>
#include <aknnotewrappers.h>
#include <avkon.mbg>
#include <eikclbd.h>
#include <gulicon.h>

enum { KIconFolder = 0, KIconUse, KIconUp, KIconPhone, KIconCard };

CRsFolderBrowser* CRsFolderBrowser::NewL(const TRect& aRect, MRsBrowserObserver& aObs,
                                         RFs& aFs, const TDesC& aStart)
    {
    CRsFolderBrowser* self = new (ELeave) CRsFolderBrowser(aObs, aFs);
    CleanupStack::PushL(self);
    self->ConstructL(aRect, aStart);
    CleanupStack::Pop(self);
    return self;
    }

CRsFolderBrowser::CRsFolderBrowser(MRsBrowserObserver& aObs, RFs& aFs)
    : iObs(aObs), iFs(aFs)
    {
    }

CRsFolderBrowser::~CRsFolderBrowser()
    {
    delete iList;                // owns iItems and the icons
    iDrives.Close();
    }

static void AppendIconL(CAknIconArray* aIcons, const TAknsItemID& aId, TInt aBmp, TInt aMask)
    {
    CGulIcon* icon = AknsUtils::CreateGulIconL(AknsUtils::SkinInstance(), aId,
                                               AknIconUtils::AvkonIconFileName(), aBmp, aMask);
    CleanupStack::PushL(icon);
    aIcons->AppendL(icon);
    CleanupStack::Pop(icon);
    }

void CRsFolderBrowser::LoadIconsL()
    {
    CAknIconArray* icons = new (ELeave) CAknIconArray(5);
    CleanupStack::PushL(icons);
    AppendIconL(icons, KAknsIIDQgnPropFolderSmall, EMbmAvkonQgn_prop_folder_small,
                EMbmAvkonQgn_prop_folder_small_mask);
    AppendIconL(icons, KAknsIIDQgnPropCheckboxOn, EMbmAvkonQgn_prop_checkbox_on,
                EMbmAvkonQgn_prop_checkbox_on_mask);
    AppendIconL(icons, KAknsIIDQgnPropEmpty, EMbmAvkonQgn_prop_empty,
                EMbmAvkonQgn_prop_empty_mask);
    AppendIconL(icons, KAknsIIDQgnPropPhoneMemc, EMbmAvkonQgn_prop_phone_memc,
                EMbmAvkonQgn_prop_phone_memc_mask);
    AppendIconL(icons, KAknsIIDQgnPropMmcMemc, EMbmAvkonQgn_prop_mmc_memc_large,
                EMbmAvkonQgn_prop_mmc_memc_large_mask);
    CleanupStack::Pop(icons);
    iList->ItemDrawer()->ColumnData()->SetIconArray(icons);   // the list owns them now
    }

void CRsFolderBrowser::ConstructL(const TRect& aRect, const TDesC& aStart)
    {
    CreateWindowL();
    iList = new (ELeave) CAknSingleGraphicStyleListBox;
    iList->SetContainerWindowL(*this);
    iList->ConstructL(this, EAknListBoxSelectionList);
    iItems = new (ELeave) CDesCArrayFlat(32);
    iList->Model()->SetItemTextArray(iItems);
    iList->Model()->SetOwnershipType(ELbmOwnsItemArray);
    iList->CreateScrollBarFrameL(ETrue);
    iList->ScrollBarFrame()->SetScrollBarVisibilityL(CEikScrollBarFrame::EOff,
                                                     CEikScrollBarFrame::EAuto);
    iList->SetListBoxObserver(this);
    iList->View()->SetListEmptyTextL(_L("No folders"));
    LoadIconsL();
    SetRect(aRect);

    // start next to the folder already chosen, if it is still there
    TBool shown = EFalse;
    TFileName start(aStart);
    while (start.Length() > 3 && start[start.Length() - 1] == '\\')
        start.SetLength(start.Length() - 1);
    TEntry e;
    if (start.Length() > 3 && start[1] == ':' && iFs.Entry(start, e) == KErrNone && e.IsDir())
        {
        TInt cut = start.LocateReverse('\\');
        if (cut >= 2)
            {
            TFileName parent(start.Left(cut));
            if (parent.Length() == 2)
                parent.Append('\\');
            TPtrC name(start.Mid(cut + 1));
            shown = ShowDirL(parent, name) == KErrNone;
            }
        }
    if (!shown)
        ShowDrivesL(-1);
    ActivateL();
    }

TInt CRsFolderBrowser::CountComponentControls() const
    {
    return 1;
    }

CCoeControl* CRsFolderBrowser::ComponentControl(TInt) const
    {
    return iList;
    }

void CRsFolderBrowser::SizeChanged()
    {
    if (iList)
        iList->SetRect(Rect());
    }

void CRsFolderBrowser::HandleResourceChange(TInt aType)
    {
    CCoeControl::HandleResourceChange(aType);
    }

void CRsFolderBrowser::Note(const TDesC& aText)
    {
    CAknInformationNote* n = new CAknInformationNote(ETrue);
    if (n)
        TRAP_IGNORE(n->ExecuteLD(aText));
    }

void CRsFolderBrowser::ShowItemsL(TInt aFocus)
    {
    iList->Reset();
    iList->HandleItemAdditionL();
    if (aFocus >= 0 && aFocus < iItems->Count())
        iList->SetCurrentItemIndex(aFocus);
    iList->DrawDeferred();
    iObs.BrowserMovedL();
    }

void CRsFolderBrowser::ShowDrivesL(TInt aFocusDrive)
    {
    TDriveList list;
    User::LeaveIfError(iFs.DriveList(list));
    iItems->Reset();
    iDrives.Reset();
    TInt focus = 0;
    for (TInt d = EDriveA; d <= EDriveZ; d++)
        {
        if (!list[d] || d == EDriveZ)
            continue;
        TDriveInfo info;
        if (iFs.Drive(info, d) != KErrNone)
            continue;
        if (info.iType == EMediaNotPresent || info.iType == EMediaRom)
            continue;
        if (info.iType == EMediaRam && d != EDriveC)
            continue;            // D:, the RAM disk
        if (info.iDriveAtt & (KDriveAttRom | KDriveAttRedirected | KDriveAttSubsted |
                              KDriveAttRemote))
            continue;
        TBuf<48> t;
        TChar letter = 'A' + d;
        if (d == EDriveC)
            {
            t.AppendNum((TInt)KIconPhone);
            t.Append(_L("\tC: Phone memory"));
            }
        else
            {
            t.AppendNum((TInt)KIconCard);
            t.Append('\t');
            t.Append(letter);
            t.Append(info.iDriveAtt & KDriveAttRemovable ? _L(": Memory card") : _L(": Mass memory"));
            }
        if (d == aFocusDrive)
            focus = iItems->Count();
        iItems->AppendL(t);
        iDrives.AppendL(d);
        }
    iPath.Zero();
    iFirstDir = 0;
    ShowItemsL(focus);
    }

static TBool IsCaged(const TDesC& aName)
    {
    return aName.CompareF(_L("sys")) == 0 || aName.CompareF(_L("private")) == 0 ||
           aName.CompareF(_L("resource")) == 0 || aName.CompareF(_L("system")) == 0;
    }

TInt CRsFolderBrowser::ShowDirL(const TDesC& aPath, const TDesC& aFocusName)
    {
    TFileName spec(aPath);
    if (spec.Length() == 0 || spec[spec.Length() - 1] != '\\')
        {
        if (spec.Length() >= KMaxFileName - 1)
            return KErrBadName;
        spec.Append('\\');
        }
    CDir* dir = 0;
    TInt err = iFs.GetDir(spec, KEntryAttDir | KEntryAttMatchExclusive, ESortByName, dir);
    if (err != KErrNone)
        return err;
    CleanupStack::PushL(dir);
    TBool root = spec.Length() == 3;
    iItems->Reset();
    iDrives.Reset();
    TInt focus = -1;
    if (!root)
        iItems->AppendL(_L("1\tUse this folder"));
    iItems->AppendL(root ? _L("2\t.. (drives)") : _L("2\t.. Up one level"));
    iFirstDir = iItems->Count();
    TBuf<KMaxFileName + 4> t;
    for (TInt i = 0; i < dir->Count(); i++)
        {
        const TEntry& e = (*dir)[i];
        if (!e.IsDir() || e.IsHidden() || e.IsSystem())
            continue;
        if (root && IsCaged(e.iName))
            continue;            // data-caged or the phone's own: not for syncing
        t.Zero();
        t.AppendNum((TInt)KIconFolder);
        t.Append('\t');
        t.Append(e.iName.Left(KMaxFileName));
        if (focus < 0 && aFocusName.Length() && e.iName.CompareF(aFocusName) == 0)
            focus = iItems->Count();
        iItems->AppendL(t);
        }
    CleanupStack::PopAndDestroy(dir);
    iPath.Copy(spec.Left(root ? 3 : spec.Length() - 1));
    if (focus < 0)
        focus = (root && iItems->Count() > iFirstDir) ? iFirstDir : 0;
    ShowItemsL(focus);
    return KErrNone;
    }

CRsFolderBrowser::TRow CRsFolderBrowser::RowKind(TInt aRow) const
    {
    if (AtDrives())
        return ERowDrive;
    TBool root = iPath.Length() == 3;
    if (!root && aRow == 0)
        return ERowUse;
    if (aRow == iFirstDir - 1)
        return ERowUp;
    return ERowDir;
    }

TBool CRsFolderBrowser::CanOpen() const
    {
    TInt i = iList->CurrentItemIndex();
    if (i < 0)
        return EFalse;
    TRow k = RowKind(i);
    return k == ERowDir || k == ERowDrive;
    }

void CRsFolderBrowser::OpenL()
    {
    if (iDone)
        return;
    TInt i = iList->CurrentItemIndex();
    if (i < 0 || i >= iItems->Count())
        return;
    switch (RowKind(i))
        {
        case ERowUse:
            SelectHereL();
            return;
        case ERowUp:
            UpL();
            return;
        case ERowDrive:
            {
            TInt d = iDrives[i];
            TBuf<12> root;
            root.Append(TChar('A' + d));
            root.Append(_L(":\\"));
            TInt err;
            if (d == EDriveC)
                {
                // phone memory: start where the Gallery keeps things
                TEntry e;
                if (iFs.Entry(_L("C:\\Data"), e) == KErrNone && e.IsDir())
                    {
                    if (ShowDirL(_L("C:\\Data"), KNullDesC) == KErrNone)
                        return;
                    }
                }
            err = ShowDirL(root, KNullDesC);
            if (err == KErrNotReady || err == KErrNotFound || err == KErrPathNotFound)
                Note(_L("This drive is not ready. Is the memory card in?"));
            else if (err != KErrNone)
                {
                TBuf<64> m;
                m.Format(_L("Cannot open this drive (error %d)"), err);
                Note(m);
                }
            return;
            }
        case ERowDir:
        default:
            {
            TPtrC text((*iItems)[i]);
            TInt tab = text.Locate('\t');
            TPtrC name(text.Mid(tab + 1));
            TFileName path(iPath);
            if (path.Length() + name.Length() + 2 >= KMaxFileName)
                {
                Note(_L("This path is too long"));
                return;
                }
            if (path[path.Length() - 1] != '\\')
                path.Append('\\');
            path.Append(name);
            TInt err = ShowDirL(path, KNullDesC);
            if (err == KErrPermissionDenied || err == KErrAccessDenied)
                Note(_L("This folder belongs to the phone and cannot be opened"));
            else if (err == KErrNotReady)
                {
                Note(_L("The memory card is not ready"));
                ShowDrivesL(-1);
                }
            else if (err != KErrNone)
                {
                TBuf<64> m;
                m.Format(_L("Cannot open this folder (error %d)"), err);
                Note(m);
                }
            return;
            }
        }
    }

void CRsFolderBrowser::UpL()
    {
    if (iDone)
        return;
    if (AtDrives())
        {
        Cancel();
        return;
        }
    if (iPath.Length() <= 3)
        {
        ShowDrivesL(TChar(iPath[0]).GetUpperCase() - 'A');
        return;
        }
    TInt cut = iPath.LocateReverse('\\');
    TFileName parent(iPath.Left(cut));
    if (parent.Length() == 2)
        parent.Append('\\');
    TFileName name(iPath.Mid(cut + 1));
    TInt focusDrive = TChar(iPath[0]).GetUpperCase() - 'A';
    if (ShowDirL(parent, name) != KErrNone)
        ShowDrivesL(focusDrive);
    }

void CRsFolderBrowser::SelectHereL()
    {
    if (iDone)
        return;
    if (AtDrives() || iPath.Length() <= 3)
        {
        Note(_L("Open a folder first: a whole drive cannot be synced"));
        return;
        }
    iDone = ETrue;
    iObs.BrowserDone(KErrNone, iPath);
    }

void CRsFolderBrowser::Cancel()
    {
    if (iDone)
        return;
    iDone = ETrue;
    iObs.BrowserDone(KErrCancel, KNullDesC);
    }

TKeyResponse CRsFolderBrowser::OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType)
    {
    if (aType == EEventKey)
        {
        switch (aKeyEvent.iCode)
            {
            case EKeyLeftArrow:
            case EKeyBackspace:          // the C key
                UpL();
                return EKeyWasConsumed;
            case EKeyRightArrow:
                if (CanOpen())
                    OpenL();
                return EKeyWasConsumed;
            default:
                break;
            }
        }
    return iList->OfferKeyEventL(aKeyEvent, aType);
    }

void CRsFolderBrowser::HandleListBoxEventL(CEikListBox*, TListBoxEvent aEventType)
    {
    if (aEventType == EEventEnterKeyPressed || aEventType == EEventItemClicked ||
        aEventType == EEventItemDoubleClicked)
        OpenL();
    }
