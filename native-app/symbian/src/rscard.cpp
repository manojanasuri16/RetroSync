// RetroSync native: card dialog with verb buttons, see rscard.h.
#include "rscard.h"

#include <aknutils.h>
#include <avkon.hrh>

static const TInt KM = 6;
static const TInt KPad = 8;

static TRgb Accent() { return TRgb(0x22, 0xC3, 0xEE); }

CRsCardDialog* CRsCardDialog::NewL(const TRect& aRect, const TDesC& aTitle, const TDesC& aBody,
                                   const TDesC& aYes, const TDesC& aNo)
    {
    CRsCardDialog* self = new (ELeave) CRsCardDialog;
    CleanupStack::PushL(self);
    self->ConstructL(aRect, aTitle, aBody, aYes, aNo);
    CleanupStack::Pop(self);
    return self;
    }

void CRsCardDialog::ConstructL(const TRect& aRect, const TDesC& aTitle, const TDesC& aBody,
                               const TDesC& aYes, const TDesC& aNo)
    {
    iTitle = aTitle.AllocL();
    iBody = aBody.AllocL();
    iYes = aYes.AllocL();
    iNo = aNo.AllocL();
    iLines = new (ELeave) CArrayFixFlat<TPtrC>(8);
    iBig = AknLayoutUtils::FontFromId(EAknLogicalFontTitleFont);
    iBold = AknLayoutUtils::FontFromId(EAknLogicalFontPrimaryFont);
    iSmall = AknLayoutUtils::FontFromId(EAknLogicalFontSecondaryFont);
    iPenHit = -1;
    CreateWindowL();
    SetRect(aRect);
    ActivateL();
    }

CRsCardDialog::~CRsCardDialog()
    {
    delete iLines;
    delete iTitle;
    delete iBody;
    delete iYes;
    delete iNo;
    }

TBool CRsCardDialog::RunL()
    {
    DrawNow();
    iWait.Start();
    return iResult;
    }

void CRsCardDialog::Finish(TBool aYes)
    {
    if (iDone)
        return;
    iDone = ETrue;
    iResult = aYes;
    if (iWait.IsStarted())
        iWait.AsyncStop();
    }

// card box, button boxes and where the body text starts
void CRsCardDialog::Layout(TRect& aCard, TRect& aYes, TRect& aNo, TInt& aTextTop) const
    {
    TSize s = Size();
    TInt w = s.iWidth - 2 * KM;
    TInt bh = iBold->HeightInPixels() + 3 * KPad;
    TInt textW = w - 2 * KPad;
    iLines->Reset();
    TRAP_IGNORE(AknTextUtils::WrapToArrayL(*iBody, textW, *iSmall, *iLines));
    TInt h = KPad + iBig->HeightInPixels() + KPad + iLines->Count() * (iSmall->HeightInPixels() + 2) +
             KPad + bh + KPad + bh + KPad;
    if (h > s.iHeight - 2 * KM)
        h = s.iHeight - 2 * KM;
    TInt top = (s.iHeight - h) / 3;
    if (top < KM)
        top = KM;
    aCard = TRect(KM, top, KM + w, top + h);
    aTextTop = top + KPad + iBig->HeightInPixels() + KPad;
    aNo = TRect(aCard.iTl.iX + KPad, aCard.iBr.iY - KPad - bh, aCard.iBr.iX - KPad,
                aCard.iBr.iY - KPad);
    aYes = TRect(aNo.iTl.iX, aNo.iTl.iY - KPad - bh, aNo.iBr.iX, aNo.iTl.iY - KPad);
    }

void CRsCardDialog::Draw(const TRect& aRect) const
    {
    CWindowGc& gc = SystemGc();
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(TRgb(0x00, 0x00, 0x00));
    gc.DrawRect(aRect);
    TRect card, yes, no;
    TInt ty;
    Layout(card, yes, no, ty);
    gc.SetBrushColor(TRgb(0x0D, 0x14, 0x18));
    gc.SetPenStyle(CGraphicsContext::ESolidPen);
    gc.SetPenColor(TRgb(0x24, 0x32, 0x38));
    gc.DrawRoundRect(card, TSize(8, 8));
    gc.SetBrushStyle(CGraphicsContext::ENullBrush);
    gc.SetPenColor(TRgb(0xEA, 0xF6, 0xFB));
    gc.UseFont(iBig);
    TBuf<80> t(iTitle->Left(80));
    AknTextUtils::ClipToFit(t, *iBig, card.Width() - 2 * KPad);
    gc.DrawText(t, TPoint(card.iTl.iX + KPad, card.iTl.iY + KPad + iBig->AscentInPixels()));
    gc.DiscardFont();
    gc.SetPenColor(TRgb(0xC8, 0xD6, 0xDC));
    gc.UseFont(iSmall);
    TInt y = ty;
    for (TInt i = 0; i < iLines->Count() && y + iSmall->HeightInPixels() < yes.iTl.iY; i++)
        {
        gc.DrawText((*iLines)[i], TPoint(card.iTl.iX + KPad, y + iSmall->AscentInPixels()));
        y += iSmall->HeightInPixels() + 2;
        }
    gc.DiscardFont();
    for (TInt b = 0; b < 2; b++)
        {
        TRect r = b == 0 ? yes : no;
        TBool sel = iFocus == b;
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenSize(TSize(sel ? 3 : 1, sel ? 3 : 1));
        gc.SetPenColor(sel ? TRgb(0xFF, 0xFF, 0xFF) : TRgb(0x3A, 0x4A, 0x52));
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(b == 0 ? Accent() : TRgb(0x0D, 0x14, 0x18));
        gc.DrawRoundRect(r, TSize(8, 8));
        gc.SetPenSize(TSize(1, 1));
        TBuf<40> v(b == 0 ? iYes->Left(40) : iNo->Left(40));
        AknTextUtils::ClipToFit(v, *iBold, r.Width() - 2 * KPad);
        gc.UseFont(iBold);
        gc.SetPenColor(b == 0 ? TRgb(0x00, 0x16, 0x1D) : TRgb(0xEA, 0xF6, 0xFB));
        gc.SetBrushStyle(CGraphicsContext::ENullBrush);
        TInt tw = iBold->TextWidthInPixels(v);
        gc.DrawText(v, TPoint(r.iTl.iX + (r.Width() - tw) / 2,
                              r.iTl.iY + (r.Height() - iBold->HeightInPixels()) / 2 +
                              iBold->AscentInPixels()));
        gc.DiscardFont();
        }
    }

TKeyResponse CRsCardDialog::OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType)
    {
    if (aType != EEventKey)
        return EKeyWasNotConsumed;
    switch (aKeyEvent.iCode)
        {
        case EKeyUpArrow:
        case EKeyLeftArrow:
            iFocus = 0;
            DrawNow();
            break;
        case EKeyDownArrow:
        case EKeyRightArrow:
            iFocus = 1;
            DrawNow();
            break;
        case EKeyDevice3:
        case EKeyEnter:
            Finish(iFocus == 0);
            break;
        default:
            break;
        }
    return EKeyWasConsumed;
    }

void CRsCardDialog::HandlePointerEventL(const TPointerEvent& aEvent)
    {
    TRect card, yes, no;
    TInt ty;
    Layout(card, yes, no, ty);
    TInt hit = yes.Contains(aEvent.iPosition) ? 0 : (no.Contains(aEvent.iPosition) ? 1 : -1);
    if (aEvent.iType == TPointerEvent::EButton1Down)
        {
        iPenHit = hit;
        if (hit >= 0)
            {
            iFocus = hit;
            DrawNow();
            }
        }
    else if (aEvent.iType == TPointerEvent::EButton1Up && hit >= 0 && hit == iPenHit)
        Finish(hit == 0);
    }
