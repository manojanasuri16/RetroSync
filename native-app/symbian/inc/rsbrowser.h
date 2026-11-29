// RetroSync native: a folder browser for "Folder on this phone". First the
// drives that are there (C: phone memory, E: memory card), then the folders
// inside one (folders only, sorted, hidden and system ones left out), with
// "Use this folder" and ".. Up one level" on top. Plain Avkon: one
// CAknSingleGraphicStyleListBox, one RFs::GetDir per folder opened.
#ifndef RSBROWSER_H
#define RSBROWSER_H

#include <coecntrl.h>
#include <eiklbo.h>
#include <f32file.h>
#include <badesca.h>

class CAknSingleGraphicStyleListBox;

class MRsBrowserObserver
    {
public:
    // KErrNone with the folder picked, KErrCancel; called from a key or menu
    // handler: the observer must not delete the browser synchronously
    virtual void BrowserDone(TInt aResult, const TDesC& aPath) = 0;
    // the folder shown changed (for the title)
    virtual void BrowserMovedL() = 0;
    };

class CRsFolderBrowser : public CCoeControl, public MEikListBoxObserver
    {
public:
    // aStart: a folder to start next to (its parent is shown, it is
    // highlighted); empty or missing: the drive list
    static CRsFolderBrowser* NewL(const TRect& aRect, MRsBrowserObserver& aObs, RFs& aFs,
                                  const TDesC& aStart);
    ~CRsFolderBrowser();

    TBool AtDrives() const { return iPath.Length() == 0; }
    const TDesC& Path() const { return iPath; }       // "E:\Images" (no trailing '\')
    // the highlighted row is a folder or a drive (Open makes sense)
    TBool CanOpen() const;

    void OpenL();              // the highlighted row
    void UpL();                // one level up; from the drive list: cancel
    void SelectHereL();        // pick the folder shown
    void Cancel();
    // after a refused pick (the app UI said why): browse on and pick again
    void Rearm() { iDone = EFalse; }

    TKeyResponse OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType);
    void HandleListBoxEventL(CEikListBox* aListBox, TListBoxEvent aEventType);
    void HandleResourceChange(TInt aType);

private:
    enum TRow { ERowUse, ERowUp, ERowDir, ERowDrive };
    CRsFolderBrowser(MRsBrowserObserver& aObs, RFs& aFs);
    void ConstructL(const TRect& aRect, const TDesC& aStart);
    void LoadIconsL();
    void ShowDrivesL(TInt aFocusDrive);
    TInt ShowDirL(const TDesC& aPath, const TDesC& aFocusName);   // error code
    void ShowItemsL(TInt aFocus);
    TRow RowKind(TInt aRow) const;
    void Note(const TDesC& aText);
    TInt CountComponentControls() const;
    CCoeControl* ComponentControl(TInt aIndex) const;
    void SizeChanged();

    MRsBrowserObserver& iObs;
    RFs& iFs;
    CAknSingleGraphicStyleListBox* iList;
    CDesCArrayFlat* iItems;          // owned by the list box model
    RArray<TInt> iDrives;            // drive list: drive number per row
    TFileName iPath;                 // empty = drive list
    TInt iFirstDir;                  // rows before the folder names
    TBool iDone;
    };

#endif
