// RetroSync native: the main screen. One status card (the primary action:
// OK syncs everything) and a row per folder (OK syncs that folder). Drawn
// by hand into an off-screen bitmap and copied to the window, so a key press
// costs one small repaint and nothing flickers.
#ifndef RSDASHBOARD_H
#define RSDASHBOARD_H

#include <coecntrl.h>
#include <fbs.h>
#include <bitdev.h>
#include <bitstd.h>

enum TRsCardKind { ERsCardIdle, ERsCardBusy, ERsCardOk, ERsCardWarn, ERsCardError };

class TRsRow
    {
public:
    TBuf<64> iName;
    TBuf<100> iSub;
    TInt iMode;                // RS_TWOWAY / RS_SENDONLY / RS_RECEIVEONLY
    TInt iState;               // TRsResult, or -1 while it syncs now
    };

class MRsDashObserver
    {
public:
    virtual void DashActivateL(TInt aFocus) = 0;   // 0 = card, 1.. = folder
    };

class CRsDashboard : public CCoeControl
    {
public:
    static CRsDashboard* NewL(const TRect& aRect, MRsDashObserver& aObserver);
    ~CRsDashboard();

    // aProgress: 0..1000, -1 = no bar, -2 = busy without a known size
    void SetCard(TInt aKind, const TDesC& aTitle, const TDesC& aLine2, const TDesC& aLine3,
                 TInt aProgress);
    void SetRowsL(const CArrayFix<TRsRow>& aRows);
    TInt Focus() const { return iFocus; }
    void SetFocusIndex(TInt aFocus);
    // busy ring: aTotal folders, aPerMille 0..1000 of the whole run; 0 = no ring
    void SetRing(TInt aDone, TInt aTotal, TInt aPerMille);
    // first-run wizard: step 1..3 (0 = off) with the label of its one big button
    void SetWizard(TInt aStep, const TDesC& aButton);
    // focus order: 0 card, 1..n folder tiles, n+1 "Add folder", n+2 bottom button
    TInt AddIndex() const { return iRows->Count() + 1; }
    TInt BarIndex() const { return iRows->Count() + 2; }
    void Tick();               // animates the busy bar while sizes are unknown
    void Refresh();            // re-render and show

    TKeyResponse OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType);
    void HandleResourceChange(TInt aType);

private:
    CRsDashboard(MRsDashObserver& aObserver);
    void ConstructL(const TRect& aRect);
    void SizeChanged();
    void HandlePointerEventL(const TPointerEvent& aEvent);   // touch phones only
    TInt HitTest(const TPoint& aAt) const;     // focus index, -1 = nothing
    void Move(TInt aDx, TInt aDy);
    void DrawRing(CFbsBitGc& gc, TInt& aY);
    void DrawWizard(CFbsBitGc& gc, TInt& aY);
    void DrawTile(CFbsBitGc& gc, const TRect& aRect, const TRsRow& aRow, TBool aSel);
    void DrawButton(CFbsBitGc& gc, const TRect& aRect, const TDesC& aText, TBool aSel,
                    TBool aStop);
    void Hit(const TRect& aRect, TInt aFocus);
    void Draw(const TRect& aRect) const;
    void Render();
    void MakeBufferL();
    void DrawCard(CFbsBitGc& gc, TInt& aBottom);
    void DrawIcon(CFbsBitGc& gc, const TPoint& aAt, TInt aMode, TInt aState);
    void Text(CFbsBitGc& gc, const CFont* aFont, const TDesC& aText, TInt aX, TInt aBaseline,
              TInt aMaxWidth, TRgb aColor);
    TInt RowHeight() const;
    void KeepVisible();

    MRsDashObserver& iObserver;
    CFbsBitmap* iBmp;
    CFbsBitmapDevice* iDev;
    CFbsBitGc* iGc;
    CArrayFixFlat<TRsRow>* iRows;
    TInt iFocus;
    TInt iTop;                 // first visible row
    TInt iRowsTop;             // y of the first row, from the last render
    TInt iCardBottom;
    TInt iRingDone, iRingTotal, iRingMille;
    TInt iWizard;
    TBuf<40> iWizBtn;
    TRect iHitR[40];
    TInt iHitF[40];
    TInt iHitN;
    TInt iGridTop, iGridBottom;
    TInt iPenHit;              // what the pen went down on
    TInt iPenY;                // where, moved along while dragging
    TBool iDragged;
    TInt iVisibleRows;
    TInt iKind;
    TBuf<80> iTitle;
    TBuf<120> iLine2;
    TBuf<120> iLine3;
    TInt iProgress;
    TInt iTicks;
    const CFont* iBig;
    const CFont* iBold;
    const CFont* iSmall;
    };

#endif
