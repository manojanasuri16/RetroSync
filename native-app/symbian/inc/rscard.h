// RetroSync native: a card dialog with two verb buttons ("Delete 4 files" /
// "Keep them"), shown over the whole screen; RunL() returns when one is
// chosen. Keys: up/down or left/right choose, OK confirms; the softkeys
// (OK / Cancel, set by the app UI) answer too. Touch: tap a button.
#ifndef RSCARD_H
#define RSCARD_H

#include <coecntrl.h>
#include <e32base.h>

class CRsCardDialog : public CCoeControl
    {
public:
    static CRsCardDialog* NewL(const TRect& aRect, const TDesC& aTitle, const TDesC& aBody,
                               const TDesC& aYes, const TDesC& aNo);
    ~CRsCardDialog();
    TBool RunL();                      // ETrue = the first (primary) button
    void Finish(TBool aYes);           // from the softkeys
    TKeyResponse OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType);

private:
    void ConstructL(const TRect& aRect, const TDesC& aTitle, const TDesC& aBody,
                    const TDesC& aYes, const TDesC& aNo);
    void Draw(const TRect& aRect) const;
    void HandlePointerEventL(const TPointerEvent& aEvent);
    void Layout(TRect& aCard, TRect& aYes, TRect& aNo, TInt& aTextTop) const;

    CActiveSchedulerWait iWait;
    TBool iResult;
    TBool iDone;
    TInt iFocus;                       // 0 = yes, 1 = no
    HBufC* iTitle;
    HBufC* iBody;
    HBufC* iYes;
    HBufC* iNo;
    CArrayFixFlat<TPtrC>* iLines;
    const CFont* iBig;
    const CFont* iBold;
    const CFont* iSmall;
    TInt iPenHit;
    };

#endif
