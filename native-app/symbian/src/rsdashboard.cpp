// RetroSync native: the main screen, drawn by hand. Plain filled shapes and
// one font family: a full repaint of a 240x320 screen takes a few ms on the
// N79/N82, so every key press is answered with an immediate redraw.
#include "rsdashboard.h"

#include <aknutils.h>
#include <avkon.hrh>
#include <eikenv.h>
#include "rs_engine.h"
#include "rsworker.h"

// one spacing grid: 2 / 4 / 6 / 8 px
static const TInt KMargin = 6;
static const TInt KPad = 8;
static const TInt KIcon = 24;

static TRgb Bg()       { return TRgb(0xF0, 0xF3, 0xF7); }
static TRgb Card()     { return TRgb(0xFF, 0xFF, 0xFF); }
static TRgb Shadow()   { return TRgb(0xD5, 0xDB, 0xE3); }
static TRgb Border()   { return TRgb(0xE1, 0xE6, 0xEC); }
static TRgb Ink()      { return TRgb(0x1B, 0x25, 0x31); }
static TRgb Muted()    { return TRgb(0x66, 0x72, 0x80); }
static TRgb Accent()   { return TRgb(0x14, 0x6E, 0xDC); }
static TRgb Selected() { return TRgb(0xE2, 0xED, 0xFC); }
static TRgb Track()    { return TRgb(0xDD, 0xE4, 0xEC); }
static TRgb Green()    { return TRgb(0x1E, 0x9E, 0x4A); }
static TRgb Amber()    { return TRgb(0xE0, 0x8A, 0x00); }
static TRgb Red()      { return TRgb(0xD0, 0x30, 0x30); }
static TRgb Grey()     { return TRgb(0x9A, 0xA4, 0xB0); }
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
    : iObserver(aObserver), iFocus(0), iTop(0), iRowsTop(0), iVisibleRows(4),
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
    if (iFocus > iRows->Count())
        iFocus = iRows->Count();
    KeepVisible();
    }

void CRsDashboard::SetFocusIndex(TInt aFocus)
    {
    if (aFocus < 0)
        aFocus = 0;
    if (aFocus > iRows->Count())
        aFocus = iRows->Count();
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

TInt CRsDashboard::RowHeight() const
    {
    TInt h = iBold->HeightInPixels() + 2 + iSmall->HeightInPixels() + 2 * KPad;
    if (h < KIcon + 2 * KPad)
        h = KIcon + 2 * KPad;
    return h;
    }

void CRsDashboard::KeepVisible()
    {
    if (iFocus == 0)
        {
        iTop = 0;
        return;
        }
    TInt idx = iFocus - 1;
    if (idx < iTop)
        iTop = idx;
    if (iVisibleRows < 1)
        iVisibleRows = 1;
    if (idx >= iTop + iVisibleRows)
        iTop = idx - iVisibleRows + 1;
    }

TKeyResponse CRsDashboard::OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType)
    {
    if (aType != EEventKey)
        return EKeyWasNotConsumed;
    switch (aKeyEvent.iCode)
        {
        case EKeyUpArrow:
            if (iFocus > 0)
                {
                iFocus--;
                KeepVisible();
                Render();
                DrawNow();
                }
            return EKeyWasConsumed;
        case EKeyDownArrow:
            if (iFocus < iRows->Count())
                {
                iFocus++;
                KeepVisible();
                Render();
                DrawNow();
                }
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

void CRsDashboard::Render()
    {
    if (!iGc || !iBmp)
        return;
    CFbsBitGc& gc = *iGc;
    TSize s = Size();
    TRect all(TPoint(0, 0), s);
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(Bg());
    gc.DrawRect(all);

    TInt y = 0;
    DrawCard(gc, y);

    // section label
    y += KPad;
    _LIT(KFolders, "FOLDERS");
    Text(gc, iSmall, KFolders, KMargin + 2, y + iSmall->AscentInPixels(), 0, Muted());
    y += iSmall->HeightInPixels() + 4;
    iRowsTop = y;
    TInt rh = RowHeight();
    iVisibleRows = (s.iHeight - y) / rh;
    if (iVisibleRows < 1)
        iVisibleRows = 1;
    KeepVisible();

    TInt w = s.iWidth - 2 * KMargin;
    if (iRows->Count() == 0)
        {
        TRect box(KMargin, y, KMargin + w, y + rh + KPad);
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(Card());
        gc.DrawRect(box);
        _LIT(KNone, "No folders yet");
        _LIT(KHint, "Options > Add folder");
        TInt ty = y + KPad;
        Text(gc, iBold, KNone, KMargin + KPad, ty + iBold->AscentInPixels(), w - 2 * KPad, Ink());
        ty += iBold->HeightInPixels() + 2;
        Text(gc, iSmall, KHint, KMargin + KPad, ty + iSmall->AscentInPixels(), w - 2 * KPad,
             Muted());
        return;
        }

    TInt last = iTop + iVisibleRows;          // draw one partial row too
    if (last >= iRows->Count())
        last = iRows->Count() - 1;
    for (TInt i = iTop; i <= last && y < s.iHeight; i++)
        {
        TRect r(KMargin, y, KMargin + w, y + rh);
        DrawRow(gc, r, (*iRows)[i], iFocus == i + 1);
        y += rh;
        }
    // thin scroll indicator when not everything fits
    if (iRows->Count() > iVisibleRows)
        {
        TInt areaH = s.iHeight - iRowsTop - 4;
        TInt thumbH = areaH * iVisibleRows / iRows->Count();
        if (thumbH < 12)
            thumbH = 12;
        TInt maxTop = iRows->Count() - iVisibleRows;
        TInt thumbY = iRowsTop + (areaH - thumbH) * iTop / (maxTop > 0 ? maxTop : 1);
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushColor(Grey());
        gc.DrawRect(TRect(s.iWidth - 3, thumbY, s.iWidth - 1, thumbY + thumbH));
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
    TBool focused = iFocus == 0;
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

void CRsDashboard::DrawRow(CFbsBitGc& gc, const TRect& aRect, const TRsRow& aRow, TBool aSel)
    {
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(aSel ? Selected() : Card());
    gc.DrawRect(aRect);
    if (aSel)
        {
        gc.SetBrushColor(Accent());
        gc.DrawRect(TRect(aRect.iTl.iX, aRect.iTl.iY, aRect.iTl.iX + 3, aRect.iBr.iY));
        }
    TInt rh = aRect.Height();
    TPoint ic(aRect.iTl.iX + KPad, aRect.iTl.iY + (rh - KIcon) / 2);
    DrawIcon(gc, ic, aRow.iMode, aRow.iState);
    TInt x = ic.iX + KIcon + KPad;
    TInt tw = aRect.iBr.iX - KPad - x;
    TInt block = iBold->HeightInPixels() + 2 + iSmall->HeightInPixels();
    TInt y = aRect.iTl.iY + (rh - block) / 2;
    Text(gc, iBold, aRow.iName, x, y + iBold->AscentInPixels(), tw, Ink());
    y += iBold->HeightInPixels() + 2;
    TRgb subc = Muted();
    if (aRow.iState == ERsResFail)
        subc = Red();
    else if (aRow.iState == ERsResWarn)
        subc = Amber();
    Text(gc, iSmall, aRow.iSub, x, y + iSmall->AscentInPixels(), tw, subc);
    // hairline between rows
    gc.SetBrushColor(Border());
    gc.DrawRect(TRect(x, aRect.iBr.iY - 1, aRect.iBr.iX, aRect.iBr.iY));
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
