// RetroSync native: Avkon setting lists.
#include "rssettings.h"

#include <aknutils.h>
#include <avkon.hrh>
#include <eikfrlbd.h>
#include <retrosync_native.rsg>

CRsSettingList::CRsSettingList(TKind aKind)
    : iPort(8388), iAuto(ETrue), iInterval(0), iChunkIdx(1), iMode(0), iMirror(EFalse),
      iFolderObs(0), iKind(aKind), iOrdinal(0)
    {
    }

void CRsSettingList::ConstructL(const TRect& aRect, MObjectProvider* aParent)
    {
    SetMopParent(aParent);
    ConstructFromResourceL(R_RS_SETTING_LIST);
    if (iKind == EPairing)
        {
        AddTextL(ERsSetServer, _L("Computer address (IP or name)"), iServer);
        AddIntL(ERsSetPort, _L("Port"), iPort, R_RS_PORT_PAGE);
        AddTextL(ERsSetKey, _L("Pairing key (retrosyncd.py key)"), iKey);
        AddTextL(ERsSetDevice, _L("Device ID (as in retrosyncd.conf)"), iDevice);
        AddTextL(ERsSetName, _L("This phone's name"), iName);
        // the computer page also holds the timed-sync settings
        AddBinaryL(ERsSetAuto, _L("Sync when the app opens"), iAuto);
        AddIntL(ERsSetInterval, _L("Sync every (minutes, 0 = off)"), iInterval,
                R_RS_INTERVAL_PAGE);
        AddEnumL(ERsSetChunk, _L("Transfer chunk size"), iChunkIdx, R_RS_CHUNK_TEXTS);
        }
    else if (iKind == ESettings)
        {
        AddBinaryL(ERsSetAuto, _L("Sync when the app opens"), iAuto);
        AddIntL(ERsSetInterval, _L("Sync every (minutes, 0 = off)"), iInterval,
                R_RS_INTERVAL_PAGE);
        AddEnumL(ERsSetChunk, _L("Transfer chunk size"), iChunkIdx, R_RS_CHUNK_TEXTS);
        }
    else
        {
        AddTextL(ERsSetFolderLocal, _L("Folder on this phone"), iLocal,
                 _L("(press OK to choose)"));
        AddTextL(ERsSetFolderName, _L("Folder name on the computer/Android"), iFolderName,
                 _L("(made from the phone folder)"));
        AddEnumL(ERsSetFolderMode, _L("Sync direction"), iMode, R_RS_MODE_TEXTS);
        AddTextL(ERsSetFolderIgnores, _L("Ignore (e.g. *.tmp, cache)"), iIgnores);
        // last, so hiding it never moves the items above
        AddBinaryL(ERsSetFolderMirror, _L("Delete on this phone when deleted on Android"),
                   iMirror);
        }
    if (iKind == EFolder)
        {
        CAknSettingItemArray* items = SettingItemArray();
        for (TInt i = 0; i < items->Count(); i++)
            {
            if (items->At(i)->Identifier() == ERsSetFolderMirror)
                items->At(i)->SetHidden(iMode != RS_MODE_BACKUP);
            }
        }
    SettingItemArray()->RecalculateVisibleIndicesL();
    HandleChangeInItemArrayOrVisibilityL();
    SetRect(aRect);
    ActivateL();
    }

void CRsSettingList::AddTextL(TInt aId, const TDesC& aTitle, TDes& aValue,
                              const TDesC& aEmpty)
    {
    CAknTextSettingItem* item = new (ELeave) CAknTextSettingItem(aId, aValue);
    CleanupStack::PushL(item);
    item->SetEmptyItemTextL(aEmpty.Length() ? aEmpty : _L("(not set)"));
    item->ConstructL(IsNumberedStyle(), ++iOrdinal, aTitle, 0, R_RS_TEXT_PAGE, -1);
    SettingItemArray()->AppendL(item);
    CleanupStack::Pop(item);
    }

void CRsSettingList::AddIntL(TInt aId, const TDesC& aTitle, TInt& aValue, TInt aPage)
    {
    CAknIntegerEdwinSettingItem* item = new (ELeave) CAknIntegerEdwinSettingItem(aId, aValue);
    CleanupStack::PushL(item);
    item->ConstructL(IsNumberedStyle(), ++iOrdinal, aTitle, 0, aPage, -1);
    SettingItemArray()->AppendL(item);
    CleanupStack::Pop(item);
    }

void CRsSettingList::AddEnumL(TInt aId, const TDesC& aTitle, TInt& aValue, TInt aTexts)
    {
    CAknEnumeratedTextPopupSettingItem* item =
        new (ELeave) CAknEnumeratedTextPopupSettingItem(aId, aValue);
    CleanupStack::PushL(item);
    item->ConstructL(IsNumberedStyle(), ++iOrdinal, aTitle, 0, R_RS_POPUP_PAGE, -1, 0, aTexts);
    SettingItemArray()->AppendL(item);
    CleanupStack::Pop(item);
    }

void CRsSettingList::AddBinaryL(TInt aId, const TDesC& aTitle, TBool& aValue)
    {
    CAknBinaryPopupSettingItem* item = new (ELeave) CAknBinaryPopupSettingItem(aId, aValue);
    CleanupStack::PushL(item);
    item->ConstructL(IsNumberedStyle(), ++iOrdinal, aTitle, 0, R_RS_POPUP_PAGE, -1, 0,
                     R_RS_ONOFF_TEXTS);
    SettingItemArray()->AppendL(item);
    CleanupStack::Pop(item);
    }

void CRsSettingList::EditItemL(TInt aIndex, TBool aCalledFromMenu)
    {
    // aIndex counts the visible items
    TInt item = SettingItemArray()->ItemIndexFromVisibleIndex(aIndex);
    TInt id = item >= 0 && item < SettingItemArray()->Count() ?
              SettingItemArray()->At(item)->Identifier() : -1;
    if (iKind == EFolder && iFolderObs && id == ERsSetFolderLocal)
        {
        // keep what was typed in the other items, then browse
        StoreSettingsL();
        iFolderObs->BrowseFolderL();
        return;
        }
    CAknSettingItemList::EditItemL(aIndex, aCalledFromMenu);
    if (iKind == EFolder && id == ERsSetFolderMode)
        {
        SettingItemArray()->At(item)->StoreL();
        ShowMirrorL();
        }
    }

void CRsSettingList::ShowMirrorL()
    {
    // "Delete on this phone when deleted on Android" means something only
    // for "Phone to computer (backup)": two-way folders already delete both
    // ways, and "Computer to phone" deletes on the phone anyway
    CAknSettingItemArray* items = SettingItemArray();
    TBool changed = EFalse;
    for (TInt i = 0; i < items->Count(); i++)
        {
        CAknSettingItem* it = items->At(i);
        if (it->Identifier() != ERsSetFolderMirror)
            continue;
        TBool hide = iMode != RS_MODE_BACKUP;
        if (!it->IsHidden() != !hide)
            {
            it->SetHidden(hide);
            changed = ETrue;
            }
        }
    if (changed)
        {
        items->RecalculateVisibleIndicesL();
        HandleChangeInItemArrayOrVisibilityL();
        DrawDeferred();
        }
    }

void CRsSettingList::EditByIdL(TInt aId)
    {
    CAknSettingItemArray* items = SettingItemArray();
    for (TInt v = 0; v < ListBox()->Model()->NumberOfItems(); v++)
        {
        TInt i = items->ItemIndexFromVisibleIndex(v);
        if (i >= 0 && items->At(i)->Identifier() == aId)
            {
            EditItemL(v, ETrue);
            return;
            }
        }
    }

void CRsSettingList::SetModeL(TInt aMode)
    {
    iMode = aMode;
    LoadSettingsL();
    ShowMirrorL();
    }

void CRsSettingList::EditCurrentL()
    {
    TInt i = ListBox()->CurrentItemIndex();
    if (i >= 0)
        EditItemL(i, ETrue);
    }

void CRsSettingList::SizeChanged()
    {
    if (ListBox())
        ListBox()->SetRect(Rect());
    }

void CRsSettingList::HandleResourceChange(TInt aType)
    {
    CAknSettingItemList::HandleResourceChange(aType);
    if (aType == KEikDynamicLayoutVariantSwitch && ListBox())
        ListBox()->SetRect(Rect());
    }
