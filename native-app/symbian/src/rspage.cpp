// RetroSync native: hand-drawn settings page, see rspage.h.
#include "rspage.h"

#include <aknutils.h>
#include <avkon.hrh>

static const TInt KRows = 24;
static const TInt KMargin = 6;
static const TInt KPad = 8;

static TRgb Bg()     { return TRgb(0x00, 0x00, 0x00); }
static TRgb Card()   { return TRgb(0x0D, 0x14, 0x18); }
static TRgb Ink()    { return TRgb(0xEA, 0xF6, 0xFB); }
static TRgb Muted()  { return TRgb(0x85, 0xA0, 0xAD); }
static TRgb Accent() { return TRgb(0x22, 0xC3, 0xEE); }
static TRgb Sel()    { return TRgb(0x14, 0x2A, 0x33); }
static TRgb Off()    { return TRgb(0x24, 0x32, 0x38); }
static TRgb OnAcc()  { return TRgb(0x00, 0x16, 0x1D); }
static TRgb Colour(TInt aC)
    {
    switch (aC)
        {
        case 1: return TRgb(0x34, 0xC7, 0x59);
        case 2: return TRgb(0xE0, 0x9A, 0x20);
        case 3: return TRgb(0xFF, 0x6F, 0x61);
        default: return Accent();
        }
    }

CRsPage* CRsPage::NewL(const TRect& aRect, MRsPageObserver& aObserver)
    {
    CRsPage* self = new (ELeave) CRsPage(aObserver);
    CleanupStack::PushL(self);
    self->ConstructL(aRect);
    CleanupStack::Pop(self);
    return self;
    }

CRsPage::CRsPage(MRsPageObserver& aObserver)
    : iObserver(aObserver), iCount(0), iFocus(0), iScroll(0), iContentH(0), iAreaBottom(0),
      iPenY(0), iPenStartY(0), iPenSlot(-1), iPenSeg(-1), iDragged(EFalse)
    {
    iBtnId[0] = iBtnId[1] = 0;
    }

void CRsPage::ConstructL(const TRect& aRect)
    {
    iRows = new (ELeave) TRsPageRow[KRows];
    iBig = AknLayoutUtils::FontFromId(EAknLogicalFontTitleFont);
    iBold = AknLayoutUtils::FontFromId(EAknLogicalFontPrimaryFont);
    iSmall = AknLayoutUtils::FontFromId(EAknLogicalFontSecondaryFont);
    CreateWindowL();
    EnableDragEvents();
    SetRect(aRect);
    ActivateL();
    }

CRsPage::~CRsPage()
    {
    delete[] iRows;
    }

void CRsPage::HandleResourceChange(TInt aType)
    {
    CCoeControl::HandleResourceChange(aType);
    if (aType == KEikDynamicLayoutVariantSwitch)
        {
        iBig = AknLayoutUtils::FontFromId(EAknLogicalFontTitleFont);
        iBold = AknLayoutUtils::FontFromId(EAknLogicalFontPrimaryFont);
        iSmall = AknLayoutUtils::FontFromId(EAknLogicalFontSecondaryFont);
        }
    }

void CRsPage::Reset()
    {
    iCount = 0;
    iBtnId[0] = iBtnId[1] = 0;
    }

static void Put(TDes& aTo, const TDesC& aFrom)
    {
    aTo.Copy(aFrom.Left(aTo.MaxLength()));
    }

void CRsPage::AddStatus(TInt aColor, const TDesC& aTitle, const TDesC& aLine)
    {
    if (iCount >= KRows)
        return;
    TRsPageRow& r = iRows[iCount++];
    r.iKind = ERsRowStatus;
    r.iId = 0;
    r.iNum = aColor;
    Put(r.iLabel, aTitle);
    Put(r.iValue, aLine);
    }

void CRsPage::AddSegment(const TDesC& aA, const TDesC& aB, const TDesC& aC, TInt aSelected)
    {
    if (iCount >= KRows)
        return;
    TRsPageRow& r = iRows[iCount++];
    r.iKind = ERsRowSegment;
    r.iId = 0;
    r.iNum = aSelected;
    Put(r.iSeg[0], aA);
    Put(r.iSeg[1], aB);
    Put(r.iSeg[2], aC);
    }

void CRsPage::AddField(TInt aId, const TDesC& aLabel, const TDesC& aValue)
    {
    if (iCount >= KRows)
        return;
    TRsPageRow& r = iRows[iCount++];
    r.iKind = ERsRowField;
    r.iId = aId;
    Put(r.iLabel, aLabel);
    Put(r.iValue, aValue);
    }

void CRsPage::AddSwitch(TInt aId, const TDesC& aLabel, TBool aOn)
    {
    if (iCount >= KRows)
        return;
    TRsPageRow& r = iRows[iCount++];
    r.iKind = ERsRowSwitch;
    r.iId = aId;
    r.iNum = aOn ? 1 : 0;
    Put(r.iLabel, aLabel);
    r.iValue.Zero();
    }

void CRsPage::AddAction(TInt aId, const TDesC& aLabel, const TDesC& aValue)
    {
    if (iCount >= KRows)
        return;
    TRsPageRow& r = iRows[iCount++];
    r.iKind = ERsRowAction;
    r.iId = aId;
    Put(r.iLabel, aLabel);
    Put(r.iValue, aValue);
    }

void CRsPage::AddSection(const TDesC& aLabel)
    {
    if (iCount >= KRows)
        return;
    TRsPageRow& r = iRows[iCount++];
    r.iKind = ERsRowSection;
    r.iId = 0;
    Put(r.iLabel, aLabel);
    }

void CRsPage::SetButtons(TInt aIdA, const TDesC& aA, TInt aIdB, const TDesC& aB)
    {
    iBtnId[0] = aIdA;
    iBtnId[1] = aIdB;
    Put(iBtnText[0], aA);
    Put(iBtnText[1], aB);
    }

TBool CRsPage::Focusable(TInt aIndex) const
    {
    if (aIndex >= iCount)
        return iBtnId[aIndex - iCount] != 0;
    TInt k = iRows[aIndex].iKind;
    return k != ERsRowStatus && k != ERsRowSection;
    }

void CRsPage::Redraw()
    {
    if (iFocus >= FocusCount())
        iFocus = 0;
    if (!Focusable(iFocus))
        MoveFocus(1);
    Layout();
    DrawNow();
    }

void CRsPage::Layout()
    {
    TSize s = Size();
    TInt y = KMargin;
    TInt bh = iBold->HeightInPixels() + 3 * KPad;
    TBool btns = iBtnId[0] || iBtnId[1];
    iAreaBottom = btns ? s.iHeight - bh - 2 * KMargin : s.iHeight;
    for (TInt i = 0; i < iCount; i++)
        {
        TInt h;
        switch (iRows[i].iKind)
            {
            case ERsRowStatus:
                h = KPad + iBig->HeightInPixels() + 2 + iSmall->HeightInPixels() + KPad;
                break;
            case ERsRowSegment:
                h = iSmall->HeightInPixels() + iBold->HeightInPixels() + 2 * KPad;
                break;
            case ERsRowSection:
                h = iSmall->HeightInPixels() + KPad + 4;
                break;
            default:
                h = iBold->HeightInPixels() + iSmall->HeightInPixels() + 2 * KPad + 2;
                break;
            }
        iY[i] = y;
        iH[i] = h;
        y += h + (iRows[i].iKind == ERsRowSection ? 0 : 2);
        }
    iContentH = y + KMargin;
    // keep the focused row on screen
    if (iFocus < iCount)
        {
        if (iY[iFocus] - iScroll < 0)
            iScroll = iY[iFocus] - KMargin;
        if (iY[iFocus] + iH[iFocus] - iScroll > iAreaBottom)
            iScroll = iY[iFocus] + iH[iFocus] - iAreaBottom + KMargin;
        }
    TInt maxScroll = iContentH - iAreaBottom;
    if (iScroll > maxScroll)
        iScroll = maxScroll;
    if (iScroll < 0)
        iScroll = 0;
    }

void CRsPage::Text(CWindowGc& aGc, const CFont* aFont, const TDesC& aText, TInt aX, TInt aBase,
                   TInt aMaxW, TRgb aColor) const
    {
    TBuf<160> t;
    t.Copy(aText.Left(t.MaxLength()));
    if (aMaxW > 0)
        AknTextUtils::ClipToFit(t, *aFont, aMaxW);
    aGc.UseFont(aFont);
    aGc.SetPenStyle(CGraphicsContext::ESolidPen);
    aGc.SetPenColor(aColor);
    aGc.SetBrushStyle(CGraphicsContext::ENullBrush);
    aGc.DrawText(t, TPoint(aX, aBase));
    aGc.DiscardFont();
    }

void CRsPage::Draw(const TRect& aRect) const
    {
    CWindowGc& gc = SystemGc();
    TSize s = Size();
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(Bg());
    gc.DrawRect(aRect);
    TInt w = s.iWidth - 2 * KMargin;
    gc.SetClippingRect(TRect(0, 0, s.iWidth, iAreaBottom));
    for (TInt i = 0; i < iCount; i++)
        {
        const TRsPageRow& r = iRows[i];
        TInt y = iY[i] - iScroll;
        TInt h = iH[i];
        if (y + h < 0 || y > iAreaBottom)
            continue;
        TBool sel = iFocus == i;
        TRect box(KMargin, y, KMargin + w, y + h);
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        if (r.iKind == ERsRowSection)
            {
            Text(gc, iSmall, r.iLabel, KMargin + 2, y + h - 4 - 2, 0, Muted());
            continue;
            }
        if (r.iKind == ERsRowStatus)
            {
            gc.SetBrushColor(Card());
            gc.DrawRoundRect(box, TSize(6, 6));
            gc.SetBrushColor(Colour(r.iNum));
            gc.DrawRect(TRect(box.iTl.iX + 3, box.iTl.iY + KPad, box.iTl.iX + 7,
                              box.iBr.iY - KPad));
            TInt x = box.iTl.iX + 7 + KPad;
            TInt tw = box.iBr.iX - KPad - x;
            Text(gc, iBig, r.iLabel, x, y + KPad + iBig->AscentInPixels(), tw, Ink());
            Text(gc, iSmall, r.iValue, x,
                 y + KPad + iBig->HeightInPixels() + 2 + iSmall->AscentInPixels(), tw, Muted());
            continue;
            }
        if (r.iKind == ERsRowSegment)
            {
            TInt cw = w / 3;
            for (TInt k = 0; k < 3; k++)
                {
                TRect c(KMargin + k * cw, y, KMargin + (k == 2 ? w : (k + 1) * cw), y + h);
                c.Shrink(1, 0);
                TBool on = r.iNum == k;
                gc.SetPenStyle(sel && on ? CGraphicsContext::ESolidPen
                                          : CGraphicsContext::ENullPen);
                gc.SetPenColor(Ink());
                gc.SetPenSize(TSize(2, 2));
                gc.SetBrushColor(on ? Accent() : Card());
                gc.DrawRoundRect(c, TSize(6, 6));
                gc.SetPenSize(TSize(1, 1));
                gc.SetPenStyle(CGraphicsContext::ENullPen);
                TBuf<24> t(r.iSeg[k]);
                AknTextUtils::ClipToFit(t, *iSmall, c.Width() - 4);
                TInt tw = iSmall->TextWidthInPixels(t);
                Text(gc, iSmall, t, c.iTl.iX + (c.Width() - tw) / 2,
                     c.iTl.iY + (h - iSmall->HeightInPixels()) / 2 + iSmall->AscentInPixels(),
                     0, on ? OnAcc() : Ink());
                }
            continue;
            }
        // field, switch, action: label on top (small), value below (bold)
        gc.SetPenStyle(sel ? CGraphicsContext::ESolidPen : CGraphicsContext::ENullPen);
        gc.SetPenColor(Accent());
        gc.SetPenSize(TSize(2, 2));
        gc.SetBrushColor(sel ? Sel() : Card());
        gc.DrawRoundRect(box, TSize(6, 6));
        gc.SetPenSize(TSize(1, 1));
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        TInt x = box.iTl.iX + KPad;
        TInt right = box.iBr.iX - KPad;
        TInt rw = right - x;
        if (r.iKind == ERsRowSwitch)
            {
            TInt sw = 36, sh = 18;
            TRect t(right - sw, box.Center().iY - sh / 2, right, box.Center().iY + sh / 2);
            gc.SetBrushColor(r.iNum ? Accent() : Off());
            gc.DrawRoundRect(t, TSize(9, 9));
            gc.SetBrushColor(TRgb(0xFF, 0xFF, 0xFF));
            TInt kx = r.iNum ? t.iBr.iX - sh + 2 : t.iTl.iX + 2;
            gc.DrawEllipse(TRect(kx, t.iTl.iY + 2, kx + sh - 4, t.iBr.iY - 2));
            rw -= sw + KPad;
            }
        if (r.iKind == ERsRowAction || r.iKind == ERsRowField)
            {
            _LIT(KChev, ">");
            Text(gc, iBold, KChev, right - iBold->TextWidthInPixels(KChev),
                 box.Center().iY + iBold->AscentInPixels() / 2, 0, Muted());
            rw -= iBold->TextWidthInPixels(KChev) + KPad;
            }
        if (r.iValue.Length() || r.iKind == ERsRowField)
            {
            Text(gc, iSmall, r.iLabel, x, y + KPad + iSmall->AscentInPixels(), rw, Muted());
            TPtrC v(r.iValue.Length() ? TPtrC(r.iValue) : TPtrC(_L("(not set)")));
            Text(gc, iBold, v, x, y + KPad + iSmall->HeightInPixels() + 2 + iBold->AscentInPixels(),
                 rw, Ink());
            }
        else
            Text(gc, iBold, r.iLabel, x, y + (h - iBold->HeightInPixels()) / 2 + iBold->AscentInPixels(),
                 rw, Ink());
        }
    gc.CancelClippingRect();
    // buttons
    if (iBtnId[0] || iBtnId[1])
        {
        TInt bh = iBold->HeightInPixels() + 3 * KPad;
        TInt by = s.iHeight - bh - KMargin;
        for (TInt b = 0; b < 2; b++)
            {
            if (!iBtnId[b])
                continue;
            TBool only = !(iBtnId[0] && iBtnId[1]);
            TInt bw = only ? w : (b == 0 ? w * 38 / 100 : w - w * 38 / 100 - KMargin);
            TInt bx = only ? KMargin : (b == 0 ? KMargin : KMargin + w * 38 / 100 + KMargin);
            TRect r(bx, by, bx + bw, by + bh);
            TBool primary = b == 1 || only;
            TBool sel = iFocus == iCount + b;
            gc.SetPenStyle(CGraphicsContext::ESolidPen);
            gc.SetPenSize(TSize(sel ? 3 : 2, sel ? 3 : 2));
            gc.SetPenColor(sel ? TRgb(0xFF, 0xFF, 0xFF) : (primary ? Accent() : TRgb(0xFF, 0x6F, 0x61)));
            gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
            gc.SetBrushColor(primary ? Accent() : Card());
            gc.DrawRoundRect(r, TSize(8, 8));
            gc.SetPenSize(TSize(1, 1));
            TBuf<24> t(iBtnText[b]);
            AknTextUtils::ClipToFit(t, *iBold, r.Width() - 2 * KPad);
            TInt tw = iBold->TextWidthInPixels(t);
            Text(gc, iBold, t, r.iTl.iX + (r.Width() - tw) / 2,
                 r.iTl.iY + (bh - iBold->HeightInPixels()) / 2 + iBold->AscentInPixels(), 0,
                 primary ? OnAcc() : TRgb(0xFF, 0x6F, 0x61));
            }
        }
    }

void CRsPage::MoveFocus(TInt aDir)
    {
    TInt n = FocusCount();
    TInt f = iFocus;
    for (TInt k = 0; k < n; k++)
        {
        f += aDir;
        if (f < 0 || f >= n)
            return;
        if (Focusable(f))
            {
            iFocus = f;
            return;
            }
        }
    }

void CRsPage::FireL(TInt aSlot, TInt aSegment)
    {
    if (aSlot >= iCount)
        {
        TInt id = iBtnId[aSlot - iCount];
        if (id)
            iObserver.PageActivateL(id);
        return;
        }
    const TRsPageRow& r = iRows[aSlot];
    if (r.iKind == ERsRowSegment)
        {
        if (aSegment >= 0)
            iObserver.PageSegmentL(aSegment);
        }
    else
        iObserver.PageActivateL(r.iId);
    }

void CRsPage::ActivateFocusL()
    {
    FireL(iFocus, -1);
    }

TKeyResponse CRsPage::OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType)
    {
    if (aType != EEventKey)
        return EKeyWasNotConsumed;
    switch (aKeyEvent.iCode)
        {
        case EKeyUpArrow:
            MoveFocus(-1);
            Layout();
            DrawNow();
            return EKeyWasConsumed;
        case EKeyDownArrow:
            MoveFocus(1);
            Layout();
            DrawNow();
            return EKeyWasConsumed;
        case EKeyLeftArrow:
        case EKeyRightArrow:
            {
            TInt d = aKeyEvent.iCode == EKeyLeftArrow ? -1 : 1;
            if (iFocus < iCount && iRows[iFocus].iKind == ERsRowSegment)
                {
                TInt k = iRows[iFocus].iNum + d;
                if (k >= 0 && k <= 2)
                    iObserver.PageSegmentL(k);
                }
            else if (iFocus >= iCount && iBtnId[0] && iBtnId[1])
                {
                iFocus = iCount + (d > 0 ? 1 : 0);
                DrawNow();
                }
            return EKeyWasConsumed;
            }
        case EKeyDevice3:
        case EKeyEnter:
            if (iFocus < iCount && iRows[iFocus].iKind == ERsRowSegment)
                return EKeyWasConsumed;
            ActivateFocusL();
            return EKeyWasConsumed;
        default:
            break;
        }
    return EKeyWasNotConsumed;
    }

void CRsPage::HandlePointerEventL(const TPointerEvent& aEvent)
    {
    TPoint at = aEvent.iPosition;
    if (aEvent.iType == TPointerEvent::EButton1Down)
        {
        iPenY = iPenStartY = at.iY;
        iDragged = EFalse;
        iPenSlot = -1;
        iPenSeg = -1;
        TInt bh = iBold->HeightInPixels() + 3 * KPad;
        TInt w = Size().iWidth - 2 * KMargin;
        if (at.iY >= iAreaBottom && (iBtnId[0] || iBtnId[1]))
            {
            if (at.iY < Size().iHeight)
                {
                TBool only = !(iBtnId[0] && iBtnId[1]);
                TInt b = only ? (iBtnId[0] ? 0 : 1) : (at.iX < KMargin + w * 38 / 100 + KMargin / 2 ? 0 : 1);
                iPenSlot = iCount + b;
                }
            (void)bh;
            }
        else
            {
            TInt cy = at.iY + iScroll;
            for (TInt i = 0; i < iCount; i++)
                {
                if (cy >= iY[i] && cy < iY[i] + iH[i] && Focusable(i))
                    {
                    iPenSlot = i;
                    if (iRows[i].iKind == ERsRowSegment)
                        iPenSeg = Min(2, Max(0, (at.iX - KMargin) * 3 / w));
                    }
                }
            }
        }
    else if (aEvent.iType == TPointerEvent::EDrag)
        {
        TInt dy = iPenY - at.iY;
        if (Abs(at.iY - iPenStartY) > 8)
            iDragged = ETrue;
        if (iDragged && dy)
            {
            iScroll += dy;
            iPenY = at.iY;
            Layout();
            DrawNow();
            }
        }
    else if (aEvent.iType == TPointerEvent::EButton1Up)
        {
        if (iDragged || iPenSlot < 0)
            return;
        iFocus = iPenSlot;
        FireL(iPenSlot, iPenSeg);
        }
    }
