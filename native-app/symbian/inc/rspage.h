// RetroSync native: a hand-drawn settings page (folder page, computer and
// pairing page). Rows: status card, segmented control, fields, switches,
// actions, section labels; up to two buttons at the bottom. It only shows
// values and reports taps / OK; the app UI owns the data (it lives in a
// CRsSettingList that stays hidden and does the editing dialogs).
#ifndef RSPAGE_H
#define RSPAGE_H

#include <coecntrl.h>

class MRsPageObserver
    {
public:
    virtual void PageActivateL(TInt aId) = 0;       // a field, switch, action or button
    virtual void PageSegmentL(TInt aIndex) = 0;     // a segment of the segmented control
    };

enum TRsPageKind { ERsRowStatus, ERsRowSegment, ERsRowField, ERsRowSwitch, ERsRowAction,
                   ERsRowSection };

class TRsPageRow
    {
public:
    TInt iKind;
    TInt iId;
    TInt iNum;                 // segment: selected; switch: on; status: colour 0..3
    TBuf<48> iLabel;
    TBuf<100> iValue;
    TBuf<24> iSeg[3];
    };

class CRsPage : public CCoeControl
    {
public:
    static CRsPage* NewL(const TRect& aRect, MRsPageObserver& aObserver);
    ~CRsPage();

    void Reset();
    void AddStatus(TInt aColor, const TDesC& aTitle, const TDesC& aLine);
    void AddSegment(const TDesC& aA, const TDesC& aB, const TDesC& aC, TInt aSelected);
    void AddField(TInt aId, const TDesC& aLabel, const TDesC& aValue);
    void AddSwitch(TInt aId, const TDesC& aLabel, TBool aOn);
    void AddAction(TInt aId, const TDesC& aLabel, const TDesC& aValue);
    void AddSection(const TDesC& aLabel);
    // up to two buttons; the right one is the primary action (aIdB = 0: none)
    void SetButtons(TInt aIdA, const TDesC& aA, TInt aIdB, const TDesC& aB);
    void Redraw();
    void ActivateFocusL();      // as OK

    TKeyResponse OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType);
    void HandleResourceChange(TInt aType);

private:
    CRsPage(MRsPageObserver& aObserver);
    void ConstructL(const TRect& aRect);
    void Draw(const TRect& aRect) const;
    void HandlePointerEventL(const TPointerEvent& aEvent);
    void Layout();
    TBool Focusable(TInt aIndex) const;
    void MoveFocus(TInt aDir);
    void FireL(TInt aSlot, TInt aSegment);
    TInt FocusCount() const { return iCount + 2; }   // rows, then the two buttons
    void Text(CWindowGc& aGc, const CFont* aFont, const TDesC& aText, TInt aX, TInt aBase,
              TInt aMaxW, TRgb aColor) const;

    MRsPageObserver& iObserver;
    TRsPageRow* iRows;
    TInt iCount;
    TInt iFocus;               // row index, or iCount / iCount + 1 for a button
    TInt iScroll;              // pixels
    TInt iContentH;
    TInt iAreaBottom;          // above the button bar
    TInt iBtnId[2];
    TBuf<24> iBtnText[2];
    TInt iY[24], iH[24];       // laid out rows (content coordinates)
    TRect iBtnRect[2];
    const CFont* iBig;
    const CFont* iBold;
    const CFont* iSmall;
    TInt iPenY;
    TInt iPenStartY;
    TInt iPenSlot;
    TInt iPenSeg;
    TBool iDragged;
    };

#endif
