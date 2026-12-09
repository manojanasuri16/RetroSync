// RetroSync native: the Avkon setting lists (computer and pairing, app
// settings, one folder). The app UI fills the public values, calls BuildL,
// and reads them back after StoreSettingsL.
#ifndef RSSETTINGS_H
#define RSSETTINGS_H

#include <aknsettingitemlist.h>
#include "retrosync_native.hrh"

// the folder screen's "Folder on this phone" item opens a folder browser
// instead of a text editor
class MRsFolderEditObserver
    {
public:
    virtual void BrowseFolderL() = 0;
    };

class CRsSettingList : public CAknSettingItemList
    {
public:
    enum TKind { EPairing, ESettings, EFolder };
    CRsSettingList(TKind aKind);
    void ConstructL(const TRect& aRect, MObjectProvider* aParent);
    void EditCurrentL();
    void EditByIdL(TInt aId);             // as OK on that item (hidden list: the page drives it)
    void SetModeL(TInt aMode);            // the folder page's segmented control
    TKind Kind() const { return iKind; }

    // pairing
    TBuf<RS_TEXT_MAX> iServer;
    TInt iPort;
    TBuf<RS_TEXT_MAX> iKey;
    TBuf<RS_TEXT_MAX> iName;
    TBuf<RS_TEXT_MAX> iDevice;
    // settings
    TBool iAuto;
    TInt iInterval;
    TInt iChunkIdx;            // 0 = 16 KB, 1 = 32 KB, 2 = 64 KB
    // folder
    TBuf<RS_TEXT_MAX> iFolderName;
    TBuf<RS_TEXT_MAX> iLocal;
    TInt iMode;
    TBuf<RS_TEXT_MAX> iIgnores;
    TBool iMirror;             // delete on this phone when deleted on Android
    TBuf<RS_TEXT_MAX> iAutoName;   // the name last filled in automatically
    MRsFolderEditObserver* iFolderObs;

    // CAknSettingItemList: the phone folder item browses
    void EditItemL(TInt aIndex, TBool aCalledFromMenu);

    void HandleResourceChange(TInt aType);
private:
    void SizeChanged();
    void ShowMirrorL();        // the mirror item only for backup folders
    void AddTextL(TInt aId, const TDesC& aTitle, TDes& aValue,
                  const TDesC& aEmpty = KNullDesC);
    void AddIntL(TInt aId, const TDesC& aTitle, TInt& aValue, TInt aPage);
    void AddEnumL(TInt aId, const TDesC& aTitle, TInt& aValue, TInt aTexts);
    void AddBinaryL(TInt aId, const TDesC& aTitle, TBool& aValue);
    TKind iKind;
    TInt iOrdinal;
    };

#endif
