// RetroSync native: the main screen, drawn by hand. Plain filled shapes and
// one font family: a full repaint of a 240x320 screen takes a few ms on the
// N79/N82, so every key press is answered with an immediate redraw.
#include "rsdashboard.h"

#include <aknutils.h>
#include <e32math.h>
#include <avkon.hrh>
#include <eikenv.h>
#include "rs_engine.h"
#include "rsworker.h"

// one spacing grid: 2 / 4 / 6 / 8 px
static const TInt KMargin = 6;
static const TInt KPad = 8;
static const TInt KIcon = 24;

static TRgb Bg()       { return TRgb(0x00, 0x00, 0x00); }
static TRgb Card()     { return TRgb(0x0D, 0x14, 0x18); }
static TRgb Shadow()   { return TRgb(0x00, 0x00, 0x00); }
static TRgb Border()   { return TRgb(0x2A, 0x3A, 0x42); }
static TRgb Ink()      { return TRgb(0xEA, 0xF6, 0xFB); }
static TRgb Muted()    { return TRgb(0x85, 0xA0, 0xAD); }
static TRgb Accent()   { return TRgb(0x22, 0xC3, 0xEE); }
static TRgb Selected() { return TRgb(0x14, 0x2A, 0x33); }
static TRgb Track()    { return TRgb(0x24, 0x32, 0x38); }
static TRgb Green()    { return TRgb(0x34, 0xC7, 0x59); }
static TRgb Amber()    { return TRgb(0xE0, 0x9A, 0x20); }
static TRgb Red()      { return TRgb(0xFF, 0x6F, 0x61); }
static TRgb Grey()     { return TRgb(0x8A, 0x8A, 0x8A); }
static TRgb White()    { return TRgb(0xFF, 0xFF, 0xFF); }

static TRgb KindColor(TInt aKind)
    {
    switch (aKind)
        {
        case ERsCardOk: return Green();
        case ERsCardWarn: return Amber();
        case ERsCardError: return Red();
        default: return Accent();
        }
    }

static TRgb ModeColor(TInt aMode)
    {
    if (aMode == RS_SENDONLY)
        return TRgb(0x0E, 0x93, 0x9F);
    if (aMode == RS_RECEIVEONLY)
        return TRgb(0x76, 0x58, 0xCF);
    return Accent();
    }

CRsDashboard* CRsDashboard::NewL(const TRect& aRect, MRsDashObserver& aObserver)
    {
    CRsDashboard* self = new (ELeave) CRsDashboard(aObserver);
    CleanupStack::PushL(self);
    self->ConstructL(aRect);
    CleanupStack::Pop(self);
    return self;
    }

CRsDashboard::CRsDashboard(MRsDashObserver& aObserver)
    : iObserver(aObserver), iFocus(0), iTop(0), iRowsTop(0), iCardBottom(0),
      iRingDone(0), iRingTotal(0), iRingMille(0), iWizard(0), iHitN(0), iGridTop(0),
      iGridBottom(0), iPenHit(-1), iPenY(0), iDragged(EFalse), iVisibleRows(4),
      iKind(ERsCardIdle), iProgress(-1), iTicks(0)
    {
    }

void CRsDashboard::ConstructL(const TRect& aRect)
    {
    iRows = new (ELeave) CArrayFixFlat<TRsRow>(8);
    iBig = AknLayoutUtils::FontFromId(EAknLogicalFontTitleFont);
    iBold = AknLayoutUtils::FontFromId(EAknLogicalFontPrimaryFont);
    iSmall = AknLayoutUtils::FontFromId(EAknLogicalFontSecondaryFont);
    CreateWindowL();
    EnableDragEvents();
    SetRect(aRect);
    ActivateL();
    }

CRsDashboard::~CRsDashboard()
    {
    delete iGc;
    delete iDev;
    delete iBmp;
    delete iRows;
    }

void CRsDashboard::MakeBufferL()
    {
    delete iGc;
    iGc = 0;
    delete iDev;
    iDev = 0;
    delete iBmp;
    iBmp = 0;
    TSize s = Size();
    if (s.iWidth <= 0 || s.iHeight <= 0)
        return;
    iBmp = new (ELeave) CFbsBitmap;
    User::LeaveIfError(iBmp->Create(s, ControlEnv()->ScreenDevice()->DisplayMode()));
    iDev = CFbsBitmapDevice::NewL(iBmp);
    User::LeaveIfError(iDev->CreateContext(iGc));
    }

void CRsDashboard::SizeChanged()
    {
    TRAPD(err, MakeBufferL());
    if (err != KErrNone)
        {
        delete iGc;
        iGc = 0;
        }
    Render();
    }

void CRsDashboard::HandleResourceChange(TInt aType)
    {
    CCoeControl::HandleResourceChange(aType);
    if (aType == KEikDynamicLayoutVariantSwitch)
        {
        iBig = AknLayoutUtils::FontFromId(EAknLogicalFontTitleFont);
        iBold = AknLayoutUtils::FontFromId(EAknLogicalFontPrimaryFont);
        iSmall = AknLayoutUtils::FontFromId(EAknLogicalFontSecondaryFont);
        }
    }

void CRsDashboard::SetCard(TInt aKind, const TDesC& aTitle, const TDesC& aLine2,
                           const TDesC& aLine3, TInt aProgress)
    {
    iKind = aKind;
    iRingTotal = 0;
    iWizard = 0;
    iTitle.Copy(aTitle.Left(iTitle.MaxLength()));
    iLine2.Copy(aLine2.Left(iLine2.MaxLength()));
    iLine3.Copy(aLine3.Left(iLine3.MaxLength()));
    iProgress = aProgress;
    }

void CRsDashboard::SetRowsL(const CArrayFix<TRsRow>& aRows)
    {
    iRows->Reset();
    for (TInt i = 0; i < aRows.Count(); i++)
        iRows->AppendL(aRows[i]);
    if (iFocus > iRows->Count() + 2)
        iFocus = iRows->Count() + 2;
    KeepVisible();
    }

void CRsDashboard::SetFocusIndex(TInt aFocus)
    {
    if (aFocus < 0)
        aFocus = 0;
    if (aFocus > iRows->Count() + 2)
        aFocus = iRows->Count() + 2;
    iFocus = aFocus;
    KeepVisible();
    }

void CRsDashboard::Tick()
    {
    iTicks++;
    }

void CRsDashboard::Refresh()
    {
    Render();
    DrawDeferred();
    }

void CRsDashboard::Hit(const TRect& aRect, TInt aFocus)
    {
    if (iHitN < 40)
        {
        iHitR[iHitN] = aRect;
        iHitF[iHitN] = aFocus;
        iHitN++;
        }
    }

TInt CRsDashboard::HitTest(const TPoint& aAt) const
    {
    for (TInt i = 0; i < iHitN; i++)
        {
        if (iHitR[i].Contains(aAt))
            return iHitF[i];
        }
    return -1;
    }

TInt CRsDashboard::RowHeight() const
    {
    return iBold->HeightInPixels() + 2 * iSmall->HeightInPixels() + 3 * KPad;
    }

void CRsDashboard::KeepVisible()
    {
    TInt n = iRows->Count();
    TInt row;
    if (iFocus >= 1 && iFocus <= n)
        row = (iFocus - 1) / 2;
    else if (iFocus == n + 1)
        row = (n + 1) / 2;
    else
        return;
    if (iVisibleRows < 1)
        iVisibleRows = 1;
    if (row < iTop)
        iTop = row;
    if (row >= iTop + iVisibleRows)
        iTop = row - iVisibleRows + 1;
    }

void CRsDashboard::Move(TInt aDx, TInt aDy)
    {
    TInt n = iRows->Count();
    TInt f = iFocus;
    TInt col = (f - 1) % 2;
    if (f == 0)
        {
        if (aDy > 0)
            f = n > 0 ? 1 : n + 1;
        }
    else if (f <= n)
        {
        if (aDx < 0 && col == 1)
            f--;
        else if (aDx > 0 && col == 0 && f + 1 <= n)
            f++;
        else if (aDy < 0)
            f = f - 2 >= 1 ? f - 2 : 0;
        else if (aDy > 0)
            f = f + 2 <= n ? f + 2 : n + 1;
        }
    else if (f == n + 1)
        {
        if (aDy < 0)
            f = n > 0 ? n : 0;
        else if (aDy > 0)
            f = n + 2;
        }
    else if (aDy < 0)
        f = n + 1;
    if (iWizard)
        f = 0;
    if (f != iFocus)
        {
        iFocus = f;
        KeepVisible();
        Render();
        DrawNow();
        }
    }

TKeyResponse CRsDashboard::OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType)
    {
    if (aType != EEventKey)
        return EKeyWasNotConsumed;
    switch (aKeyEvent.iCode)
        {
        case EKeyUpArrow:
            Move(0, -1);
            return EKeyWasConsumed;
        case EKeyDownArrow:
            Move(0, 1);
            return EKeyWasConsumed;
        case EKeyLeftArrow:
            Move(-1, 0);
            return EKeyWasConsumed;
        case EKeyRightArrow:
            Move(1, 0);
            return EKeyWasConsumed;
        case EKeyDevice3:
        case EKeyEnter:
            iObserver.DashActivateL(iFocus);
            return EKeyWasConsumed;
        default:
            break;
        }
    return EKeyWasNotConsumed;
    }

// Tap: highlight; tap on the highlighted item: the same as OK (the card and
// the buttons are one tap, since they start focused or are buttons). Drag
// scrolls the folder tiles.
void CRsDashboard::HandlePointerEventL(const TPointerEvent& aEvent)
    {
    TPoint at = aEvent.iPosition;
    TInt rowH = RowHeight();
    if (aEvent.iType == TPointerEvent::EButton1Down)
        {
        iPenHit = HitTest(at);
        iPenY = at.iY;
        iDragged = EFalse;
        }
    else if (aEvent.iType == TPointerEvent::EDrag)
        {
        TInt steps = (iPenY - at.iY) / rowH;
        if (!steps || at.iY < iGridTop || at.iY > iGridBottom)
            return;
        iPenY -= steps * rowH;
        iDragged = ETrue;
        TInt maxTop = Max(0, (iRows->Count() + 1) / 2 + 1 - iVisibleRows);
        TInt top = Max(0, Min(maxTop, iTop + steps));
        if (top == iTop)
            return;
        iTop = top;
        Render();
        DrawNow();
        }
    else if (aEvent.iType == TPointerEvent::EButton1Up)
        {
        TInt hit = HitTest(at);
        if (iDragged || hit < 0 || hit != iPenHit)
            return;
        if (hit == iFocus || hit == 0 || hit == BarIndex() || hit == AddIndex())
            {
            iFocus = hit;
            iObserver.DashActivateL(hit);
            return;
            }
        SetFocusIndex(hit);
        Render();
        DrawNow();
        }
    }

void CRsDashboard::SetRing(TInt aDone, TInt aTotal, TInt aPerMille)
    {
    iRingDone = aDone;
    iRingTotal = aTotal;
    iRingMille = aPerMille;
    }

void CRsDashboard::SetWizard(TInt aStep, const TDesC& aButton)
    {
    iWizard = aStep;
    iWizBtn.Copy(aButton.Left(iWizBtn.MaxLength()));
    if (aStep)
        iFocus = 0;
    }

void CRsDashboard::Draw(const TRect& aRect) const
    {
    CWindowGc& gc = SystemGc();
    if (iBmp && iGc)
        gc.BitBlt(aRect.iTl, iBmp, aRect);
    else
        {
        gc.SetBrushColor(Bg());
        gc.Clear(aRect);
        }
    }

void CRsDashboard::Text(CFbsBitGc& gc, const CFont* aFont, const TDesC& aText, TInt aX,
                        TInt aBaseline, TInt aMaxWidth, TRgb aColor)
    {
    TBuf<160> t;
    t.Copy(aText.Left(t.MaxLength()));
    if (aMaxWidth > 0)
        AknTextUtils::ClipToFit(t, *aFont, aMaxWidth);
    gc.UseFont(aFont);
    gc.SetPenStyle(CGraphicsContext::ESolidPen);
    gc.SetPenColor(aColor);
    gc.SetBrushStyle(CGraphicsContext::ENullBrush);
    gc.DrawText(t, TPoint(aX, aBaseline));
    gc.DiscardFont();
    }

static TRgb StateColor(TInt aState)
    {
    switch (aState)
        {
        case ERsResOk: return Green();
        case ERsResWarn: return Amber();
        case ERsResFail: return Red();
        case -1: return Accent();
        default: return Grey();
        }
    }

void CRsDashboard::DrawButton(CFbsBitGc& gc, const TRect& aRect, const TDesC& aText,
                              TBool aSel, TBool aStop)
    {
    TRgb col = aStop ? Red() : Accent();
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(aStop ? Card() : col);
    if (aSel || aStop)
        {
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenSize(TSize(aSel ? 3 : 2, aSel ? 3 : 2));
        gc.SetPenColor(aSel ? White() : col);
        }
    gc.DrawRoundRect(aRect, TSize(8, 8));
    gc.SetPenSize(TSize(1, 1));
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    TBuf<60> t;
    t.Copy(aText.Left(t.MaxLength()));
    AknTextUtils::ClipToFit(t, *iBold, aRect.Width() - 2 * KPad);
    TInt tw = iBold->TextWidthInPixels(t);
    TInt x = aRect.iTl.iX + (aRect.Width() - tw) / 2;
    TInt base = aRect.iTl.iY + (aRect.Height() - iBold->HeightInPixels()) / 2 +
                iBold->AscentInPixels();
    Text(gc, iBold, t, x, base, 0, aStop ? Red() : TRgb(0x00, 0x16, 0x1D));
    }

void CRsDashboard::DrawRing(CFbsBitGc& gc, TInt& aY)
    {
    TSize s = Size();
    TInt d = Min(s.iWidth * 5 / 10, s.iHeight * 32 / 100);
    TInt cx = s.iWidth / 2;
    TInt top = aY + KPad;
    TRect box(TPoint(cx - d / 2, top), TSize(d, d));
    TInt thick = Max(8, d / 9);
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(Track());
    gc.DrawEllipse(box);
    TInt permille = iRingTotal > 0 ? (iRingDone * 1000 + iRingMille) / iRingTotal : 0;
    if (permille > 1000)
        permille = 1000;
    gc.SetBrushColor(Accent());
    if (permille >= 1000)
        gc.DrawEllipse(box);
    else if (permille > 0)
        {
        // DrawPie runs counter-clockwise from its first point to its second:
        // from the end of the arc back to 12 o'clock
        TReal ang = 6.283185307 * permille / 1000.0;
        TReal sn = 0, cs = 0;
        Math::Sin(sn, ang);
        Math::Cos(cs, ang);
        TInt r = d / 2;
        TPoint c(box.Center());
        TPoint end(c.iX + (TInt)(sn * r * 2), c.iY - (TInt)(cs * r * 2));
        gc.DrawPie(box, end, TPoint(c.iX, c.iY - r * 2));
        }
    TRect inner(box);
    inner.Shrink(thick, thick);
    gc.SetBrushColor(Bg());
    gc.DrawEllipse(inner);
    TBuf<24> big;
    TInt cur = iRingDone + 1 > iRingTotal ? iRingTotal : iRingDone + 1;
    if (iRingTotal > 1)
        big.Format(_L("%d / %d"), cur, iRingTotal);
    else
        big.Format(_L("%d%%"), Min(100, iRingMille / 10));
    TInt tw = iBig->TextWidthInPixels(big);
    Text(gc, iBig, big, cx - tw / 2, box.Center().iY + iBig->AscentInPixels() / 2 - 2, 0,
         Ink());
    if (iRingTotal > 1)
        {
        _LIT(KFold, "folders");
        TInt fw = iSmall->TextWidthInPixels(KFold);
        Text(gc, iSmall, KFold, cx - fw / 2,
             box.Center().iY + iBig->AscentInPixels() / 2 + iSmall->HeightInPixels(), 0,
             Muted());
        }
    TInt y = box.iBr.iY + KPad;
    TInt w = s.iWidth - 2 * KMargin;
    const TDesC* lines[3] = { &iTitle, &iLine2, &iLine3 };
    const CFont* fonts[3] = { iBold, iSmall, iSmall };
    for (TInt i = 0; i < 3; i++)
        {
        if (!lines[i]->Length())
            continue;
        TBuf<160> t;
        t.Copy(lines[i]->Left(t.MaxLength()));
        AknTextUtils::ClipToFit(t, *fonts[i], w);
        TInt tw2 = fonts[i]->TextWidthInPixels(t);
        Text(gc, fonts[i], t, cx - tw2 / 2, y + fonts[i]->AscentInPixels(), 0,
             i == 0 ? Ink() : Muted());
        y += fonts[i]->HeightInPixels() + 2;
        }
    TRect card(KMargin, aY, KMargin + w, y);
    Hit(card, 0);
    aY = y + 2;
    }

void CRsDashboard::DrawWizard(CFbsBitGc& gc, TInt& aY)
    {
    TSize s = Size();
    TInt w = s.iWidth - 2 * KMargin;
    TInt segW = (w - 2 * 6) / 3;
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    for (TInt i = 0; i < 3; i++)
        {
        gc.SetBrushColor(i < iWizard ? Accent() : Track());
        TInt x = KMargin + i * (segW + 6);
        gc.DrawRoundRect(TRect(x, aY + KPad, x + segW, aY + KPad + 6), TSize(3, 3));
        }
    TBuf<24> st;
    st.Format(_L("Step %d of 3"), iWizard);
    Text(gc, iSmall, st, KMargin + 2, aY + KPad + 6 + 4 + iSmall->AscentInPixels(), 0, Muted());
    aY += KPad + 6 + 4 + iSmall->HeightInPixels();
    DrawCard(gc, aY);
    TInt bh = iBold->HeightInPixels() + 4 * KPad;
    TRect b(KMargin, aY + KPad, KMargin + w, aY + KPad + bh);
    DrawButton(gc, b, iWizBtn, iFocus == 0, EFalse);
    Hit(b, 0);
    aY = b.iBr.iY;
    }

void CRsDashboard::DrawTile(CFbsBitGc& gc, const TRect& aRect, const TRsRow& aRow, TBool aSel)
    {
    gc.SetPenStyle(aSel ? CGraphicsContext::ESolidPen : CGraphicsContext::ENullPen);
    gc.SetPenSize(TSize(2, 2));
    gc.SetPenColor(Accent());
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(aSel ? Selected() : Card());
    gc.DrawRoundRect(aRect, TSize(6, 6));
    gc.SetPenSize(TSize(1, 1));
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushColor(StateColor(aRow.iState));
    gc.DrawRect(TRect(aRect.iTl.iX + 3, aRect.iTl.iY + 6, aRect.iTl.iX + 7, aRect.iBr.iY - 6));
    TInt x = aRect.iTl.iX + 7 + 4;
    TInt gl = 14;                                   // direction glyph
    TInt tw = aRect.iBr.iX - KPad / 2 - gl - 4 - x;
    TInt y = aRect.iTl.iY + KPad / 2 + 1;
    Text(gc, iBold, aRow.iName, x, y + iBold->AscentInPixels(), tw, Ink());
    // glyph: up = phone to computer, down = computer to phone, both = two-way
    gc.SetPenStyle(CGraphicsContext::ESolidPen);
    gc.SetPenSize(TSize(2, 2));
    gc.SetPenColor(ModeColor(aRow.iMode));
    TInt gx = aRect.iBr.iX - KPad / 2 - gl / 2;
    TInt gy = y + iBold->HeightInPixels() / 2;
    if (aRow.iMode == RS_SENDONLY || aRow.iMode == RS_RECEIVEONLY)
        {
        TInt d = aRow.iMode == RS_SENDONLY ? -1 : 1;
        gc.DrawLine(TPoint(gx, gy - 6 * d), TPoint(gx, gy + 6 * d));
        gc.DrawLine(TPoint(gx, gy + 6 * d), TPoint(gx - 4, gy + 2 * d));
        gc.DrawLine(TPoint(gx, gy + 6 * d), TPoint(gx + 4, gy + 2 * d));
        }
    else
        {
        gc.DrawLine(TPoint(gx - 6, gy - 3), TPoint(gx + 6, gy - 3));
        gc.DrawLine(TPoint(gx + 6, gy - 3), TPoint(gx + 3, gy - 6));
        gc.DrawLine(TPoint(gx - 6, gy + 3), TPoint(gx + 6, gy + 3));
        gc.DrawLine(TPoint(gx - 6, gy + 3), TPoint(gx - 3, gy + 6));
        }
    gc.SetPenSize(TSize(1, 1));
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    y += iBold->HeightInPixels() + 2;
    // "<time>  <result>" on two small lines
    TInt split = aRow.iSub.Find(_L("  "));
    TPtrC l1(aRow.iSub);
    TPtrC l2;
    if (split > 0)
        {
        l1.Set(aRow.iSub.Left(split));
        l2.Set(aRow.iSub.Mid(split + 2));
        }
    TRgb c2 = Muted();
    if (aRow.iState == ERsResFail)
        c2 = Red();
    else if (aRow.iState == ERsResWarn)
        c2 = Amber();
    TInt w2 = aRect.iBr.iX - KPad / 2 - x;
    Text(gc, iSmall, l1, x, y + iSmall->AscentInPixels(), w2, Muted());
    y += iSmall->HeightInPixels();
    Text(gc, iSmall, l2, x, y + iSmall->AscentInPixels(), w2, c2);
    if (aRow.iState == -1)
        {
        TRect bar(x, aRect.iBr.iY - 6, aRect.iBr.iX - KPad / 2, aRect.iBr.iY - 3);
        gc.SetBrushColor(Track());
        gc.DrawRect(bar);
        gc.SetBrushColor(Accent());
        TInt seg = bar.Width() / 4;
        TInt pos = iTicks % 16;
        pos = pos < 8 ? pos : 16 - pos;
        TInt sx = bar.iTl.iX + (bar.Width() - seg) * pos / 8;
        gc.DrawRect(TRect(sx, bar.iTl.iY, sx + seg, bar.iBr.iY));
        }
    }

void CRsDashboard::Render()
    {
    if (!iGc || !iBmp)
        return;
    CFbsBitGc& gc = *iGc;
    TSize s = Size();
    iHitN = 0;
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(Bg());
    gc.DrawRect(TRect(TPoint(0, 0), s));

    TInt y = 0;
    if (iWizard)
        {
        DrawWizard(gc, y);
        return;
        }
    if (iRingTotal > 0)
        DrawRing(gc, y);
    else
        {
        DrawCard(gc, y);
        Hit(TRect(KMargin, 0, s.iWidth - KMargin, y), 0);
        }
    iCardBottom = y;

    // bottom bar: Sync all now, or Stop while something runs
    TInt n = iRows->Count();
    TInt bh = iBold->HeightInPixels() + 3 * KPad;
    TRect bar(KMargin, s.iHeight - bh - KMargin, s.iWidth - KMargin, s.iHeight - KMargin);
    TBool busy = iKind == ERsCardBusy;
    _LIT(KSyncAll, "Sync all now");
    _LIT(KStop, "Stop");
    DrawButton(gc, bar, busy ? KStop() : KSyncAll(), iFocus == n + 2, busy);
    Hit(bar, n + 2);

    // tiles: two columns, scroll by rows; "+ Add folder" is the last row
    iGridTop = y + KPad;
    iGridBottom = bar.iTl.iY - KPad;
    TInt th = RowHeight();
    TInt gap = KMargin;
    iVisibleRows = (iGridBottom - iGridTop + gap) / (th + gap);
    if (iVisibleRows < 1)
        iVisibleRows = 1;
    KeepVisible();
    iRowsTop = iGridTop;
    TInt tw = (s.iWidth - 3 * KMargin) / 2;
    TInt ah = iBold->HeightInPixels() + 3 * KPad;
    TInt tileRows = (n + 1) / 2;
    TInt py = iGridTop;
    for (TInt r = iTop; r <= tileRows; r++)
        {
        if (r < tileRows)
            {
            if (py + th > iGridBottom + 1)
                break;
            for (TInt c = 0; c < 2; c++)
                {
                TInt idx = r * 2 + c;
                if (idx >= n)
                    break;
                TRect t(KMargin + c * (tw + KMargin), py, KMargin + c * (tw + KMargin) + tw,
                        py + th);
                DrawTile(gc, t, (*iRows)[idx], iFocus == idx + 1);
                Hit(t, idx + 1);
                }
            py += th + gap;
            }
        else
            {
            if (py + ah > iGridBottom + 1)
                break;
            TRect t(KMargin, py, s.iWidth - KMargin, py + ah);
            gc.SetPenStyle(CGraphicsContext::ESolidPen);
            gc.SetPenColor(iFocus == n + 1 ? Accent() : Border());
            gc.SetPenSize(TSize(2, 2));
            gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
            gc.SetBrushColor(iFocus == n + 1 ? Selected() : Bg());
            gc.DrawRoundRect(t, TSize(6, 6));
            gc.SetPenSize(TSize(1, 1));
            gc.SetPenStyle(CGraphicsContext::ENullPen);
            _LIT(KAdd, "+ Add folder");
            TInt aw = iBold->TextWidthInPixels(KAdd);
            Text(gc, iBold, KAdd, t.iTl.iX + (t.Width() - aw) / 2,
                 t.iTl.iY + (ah - iBold->HeightInPixels()) / 2 + iBold->AscentInPixels(), 0,
                 iFocus == n + 1 ? Accent() : Muted());
            Hit(t, n + 1);
            }
        }
    }

void CRsDashboard::DrawCard(CFbsBitGc& gc, TInt& aBottom)
    {
    TSize s = Size();
    TInt w = s.iWidth - 2 * KMargin;
    TInt tH = iBig->HeightInPixels();
    TInt sH = iSmall->HeightInPixels();
    TInt h = KPad + tH + 4 + sH;
    if (iProgress != -1)
        h += KPad + 6;
    if (iLine3.Length())
        h += 4 + sH;
    h += KPad + 2;
    TRect card(KMargin, KMargin, KMargin + w, KMargin + h);
    TBool focused = iFocus == 0 && !iWizard;
    TRgb accent = KindColor(iKind);

    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    // a one-pixel shadow is all the depth this needs
    gc.SetBrushColor(Shadow());
    TRect sh(card);
    sh.Move(0, 2);
    gc.DrawRoundRect(sh, TSize(6, 6));
    gc.SetBrushColor(Card());
    if (focused)
        {
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenSize(TSize(2, 2));
        gc.SetPenColor(accent);
        }
    gc.DrawRoundRect(card, TSize(6, 6));
    gc.SetPenSize(TSize(1, 1));
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushColor(accent);
    gc.DrawRect(TRect(card.iTl.iX + 3, card.iTl.iY + KPad, card.iTl.iX + 7,
                      card.iBr.iY - KPad));

    TInt x = card.iTl.iX + 7 + KPad;
    TInt tw = card.iBr.iX - KPad - x;
    TInt y = card.iTl.iY + KPad;
    Text(gc, iBig, iTitle, x, y + iBig->AscentInPixels(), tw, Ink());
    y += tH + 4;
    Text(gc, iSmall, iLine2, x, y + iSmall->AscentInPixels(), tw, Muted());
    y += sH;
    if (iProgress != -1)
        {
        y += KPad;
        TRect bar(x, y, card.iBr.iX - KPad, y + 6);
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(Track());
        gc.DrawRoundRect(bar, TSize(3, 3));
        gc.SetBrushColor(accent);
        TInt bw = bar.Width();
        if (iProgress >= 0)
            {
            TInt fw = bw * (iProgress > 1000 ? 1000 : iProgress) / 1000;
            if (fw > 0)
                {
                if (fw < 6)
                    fw = 6;
                gc.DrawRoundRect(TRect(bar.iTl.iX, bar.iTl.iY, bar.iTl.iX + fw, bar.iBr.iY),
                                 TSize(3, 3));
                }
            }
        else
            {
            // size not known yet: a short segment sweeps across
            TInt seg = bw / 4;
            TInt span = bw - seg;
            TInt phase = iTicks % 16;
            TInt pos = phase < 8 ? phase : 16 - phase;
            TInt sx = bar.iTl.iX + span * pos / 8;
            gc.DrawRoundRect(TRect(sx, bar.iTl.iY, sx + seg, bar.iBr.iY), TSize(3, 3));
            }
        y += 6;
        }
    if (iLine3.Length())
        {
        y += 4;
        Text(gc, iSmall, iLine3, x, y + iSmall->AscentInPixels(), tw, Ink());
        }
    aBottom = card.iBr.iY + 2;
    }

void CRsDashboard::DrawIcon(CFbsBitGc& gc, const TPoint& aAt, TInt aMode, TInt aState)
    {
    TRect box(aAt, TSize(KIcon, KIcon));
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(ModeColor(aMode));
    gc.DrawRoundRect(box, TSize(5, 5));
    gc.SetPenStyle(CGraphicsContext::ESolidPen);
    gc.SetPenSize(TSize(2, 2));
    gc.SetPenColor(White());
    TInt cx = box.iTl.iX + KIcon / 2;
    TInt cy = box.iTl.iY + KIcon / 2;
    if (aMode == RS_SENDONLY || aMode == RS_RECEIVEONLY)
        {
        // up = phone to computer, down = computer to phone
        TInt d = aMode == RS_SENDONLY ? -1 : 1;
        gc.DrawLine(TPoint(cx, cy - 6 * d), TPoint(cx, cy + 6 * d));
        gc.DrawLine(TPoint(cx, cy + 6 * d), TPoint(cx - 4, cy + 2 * d));
        gc.DrawLine(TPoint(cx, cy + 6 * d), TPoint(cx + 4, cy + 2 * d));
        }
    else
        {
        gc.DrawLine(TPoint(cx - 6, cy - 3), TPoint(cx + 6, cy - 3));
        gc.DrawLine(TPoint(cx + 6, cy - 3), TPoint(cx + 3, cy - 6));
        gc.DrawLine(TPoint(cx - 6, cy + 3), TPoint(cx + 6, cy + 3));
        gc.DrawLine(TPoint(cx - 6, cy + 3), TPoint(cx - 3, cy + 6));
        }
    gc.SetPenSize(TSize(1, 1));
    TRgb dot;
    TBool show = ETrue;
    switch (aState)
        {
        case ERsResOk: dot = Green(); break;
        case ERsResWarn: dot = Amber(); break;
        case ERsResFail: dot = Red(); break;
        case ERsResStopped: dot = Grey(); break;
        case -1: dot = Accent(); break;
        default: show = EFalse; break;
        }
    if (show)
        {
        TRect d(box.iBr.iX - 7, box.iBr.iY - 7, box.iBr.iX + 2, box.iBr.iY + 2);
        gc.SetPenColor(White());
        gc.SetBrushColor(dot);
        gc.DrawEllipse(d);
        }
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    }
