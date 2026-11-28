// SPDX-FileCopyrightText: 2026 syunnPC
// SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

#define DDI 1
#include <windows.h>
#include <winddi.h>
#include <gpe.h>
#include <ceddk.h>

#ifdef CTR_EXTENDED_DISPLAY
#include "ConsoleFontData.h"
#endif

namespace
{
const int DesktopWidth = 400;
const int LcdHeight = 240;
const int BottomWidth = 320;
const int BottomLeft = (DesktopWidth - BottomWidth) / 2;
#ifdef CTR_EXTENDED_DISPLAY
const int DesktopHeight = 480;
#else
const int DesktopHeight = 240;
#endif
const int Pitch = DesktopWidth * sizeof(WORD);
const DWORD MailPage = 0x1FFEF000;
const unsigned MailOffset = 0x200;
const DWORD FrameMagic = 0x31424643;
const DWORD VideoStart = 0x18000000;
const DWORD VideoEnd = 0x18600000;
const int CursorLimit = 64;
const DWORD FrameInterval = 33;

ULONG ColorMasks[] = { 0xF800, 0x07E0, 0x001F };

void *MapPhysical(DWORD address, DWORD bytes)
{
    PHYSICAL_ADDRESS physical;
    physical.QuadPart = address;
    return MmMapIoSpace(physical, bytes, FALSE);
}

void WritePixel(volatile BYTE *pixel, WORD value)
{
    unsigned blue = value & 31;
    unsigned green = (value >> 5) & 63;
    unsigned red = value >> 11;
    pixel[0] = (BYTE)((blue << 3) | (blue >> 2));
    pixel[1] = (BYTE)((green << 2) | (green >> 4));
    pixel[2] = (BYTE)((red << 3) | (red >> 2));
}

class CtrDisplay : public GPE
{
public:
    CtrDisplay();
    virtual ~CtrDisplay();
    virtual SCODE BltPrepare(GPEBltParms *parms);
    virtual SCODE BltComplete(GPEBltParms *parms);
    virtual SCODE Line(GPELineParms *parms, EGPEPhase phase);
    virtual SCODE AllocSurface(GPESurf **surface, int width, int height, EGPEFormat format, int flags);
    virtual SCODE SetPointerShape(GPESurf *mask, GPESurf *color, int xHot, int yHot, int width, int height);
    virtual SCODE MovePointer(int x, int y);
    virtual SCODE SetPalette(const PALETTEENTRY *, unsigned short, unsigned short);
    virtual SCODE GetModeInfo(GPEMode *mode, int number);
    virtual int NumModes();
    virtual SCODE SetMode(int number, HPALETTE *palette);
    virtual int InVBlank();
    virtual BOOL DisablePrimary();
    virtual ULONG *GetClearTypeRGBMasks();

private:
    SCODE BltLocked(GPEBltParms *parms);
    SCODE LineLocked(GPELineParms *parms);
    void StopRefresh();
    void Flush();
    void TakeSnapshot();
    void CopyToLcd(volatile BYTE *lcd, const WORD *image, int width, int stride);
    volatile BYTE *FrameBuffer(DWORD address, int width);
    static DWORD WINAPI RefreshEntry(void *context);
    void Refresh();
#ifdef CTR_EXTENDED_DISPLAY
    void RefreshLogText();
    void BuildLogImage();
    void DrawLogCharacter(int x, int y, BYTE character, WORD foreground, int scale);
#endif

    GPEMode mode_;
    CRITICAL_SECTION lock_;
    BYTE *mailPage_;
    volatile DWORD *mailbox_;
    volatile BYTE *video_;
    WORD *primary_;
    WORD *snapshot_;
    HANDLE thread_;
    HANDLE stop_;
    int cursorX_;
    int cursorY_;
    int hotX_;
    int hotY_;
    int cursorWidth_;
    int cursorHeight_;
    WORD cursorAnd_[CursorLimit * CursorLimit];
    WORD cursorXor_[CursorLimit * CursorLimit];
#ifdef CTR_EXTENDED_DISPLAY
    HANDLE showLogs_;
    WORD *logImage_;
    BYTE logText_[53 * 25];
    DWORD logRevision_;
    bool haveLogRevision_;
    bool logVisible_;
#endif
};

CtrDisplay::CtrDisplay()
    : mailPage_(NULL), mailbox_(NULL), video_(NULL), primary_(NULL), snapshot_(NULL),
      thread_(NULL), stop_(NULL), cursorX_(-1), cursorY_(-1), hotX_(0), hotY_(0),
      cursorWidth_(0), cursorHeight_(0)
#ifdef CTR_EXTENDED_DISPLAY
      , showLogs_(NULL), logImage_(NULL), logRevision_(0), haveLogRevision_(false), logVisible_(false)
#endif
{
    InitializeCriticalSection(&lock_);
    mode_.modeId = 0;
    mode_.width = DesktopWidth;
    mode_.height = DesktopHeight;
    mode_.Bpp = 16;
    mode_.frequency = 30;
    mode_.format = gpe16Bpp;
    m_pMode = &mode_;
    m_pPrimarySurface = NULL;
    m_nScreenWidth = m_nScreenWidthSave = DesktopWidth;
    m_nScreenHeight = m_nScreenHeightSave = DesktopHeight;
    m_iRotate = DMDO_0;
#ifdef CTR_EXTENDED_DISPLAY
    ZeroMemory(logText_, sizeof(logText_));
#endif
}

CtrDisplay::~CtrDisplay()
{
    DisablePrimary();
    DeleteCriticalSection(&lock_);
}

SCODE CtrDisplay::GetModeInfo(GPEMode *mode, int number)
{
    if (!mode || number != 0)
        return E_INVALIDARG;
    *mode = mode_;
    return S_OK;
}

int CtrDisplay::NumModes()
{
    return 1;
}

SCODE CtrDisplay::SetMode(int number, HPALETTE *palette)
{
    if (number != 0 || !palette)
        return E_INVALIDARG;
    *palette = NULL;
    if (!m_pPrimarySurface)
    {
        mailPage_ = (BYTE *)MapPhysical(MailPage, 0x1000);
        if (!mailPage_)
            return E_FAIL;
        mailbox_ = (volatile DWORD *)(mailPage_ + MailOffset);
        video_ = (volatile BYTE *)MapPhysical(VideoStart, VideoEnd - VideoStart);
        primary_ = (WORD *)VirtualAlloc(NULL, Pitch * DesktopHeight, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        snapshot_ = (WORD *)VirtualAlloc(NULL, Pitch * DesktopHeight, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        stop_ = CreateEvent(NULL, TRUE, FALSE, NULL);
#ifdef CTR_EXTENDED_DISPLAY
        showLogs_ = CreateEvent(NULL, TRUE, FALSE, L"CTRShowLogs");
        logImage_ = (WORD *)VirtualAlloc(NULL, BottomWidth * LcdHeight * sizeof(WORD),
            MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!showLogs_ || !logImage_)
        {
            DisablePrimary();
            return E_OUTOFMEMORY;
        }
#endif
        if (!video_ || mailbox_[0] != FrameMagic || !primary_ || !snapshot_ || !stop_)
        {
            DisablePrimary();
            return E_FAIL;
        }
        m_pPrimarySurface = new GPESurf(DesktopWidth, DesktopHeight, primary_, Pitch, gpe16Bpp);
        if (!m_pPrimarySurface)
        {
            DisablePrimary();
            return E_OUTOFMEMORY;
        }
    }

    const bool starting = !thread_;
    if (starting)
    {
        thread_ = CreateThread(NULL, 0, RefreshEntry, this, 0, NULL);
        if (!thread_)
        {
            DisablePrimary();
            return E_FAIL;
        }
    }
    *palette = EngCreatePalette(PAL_BITFIELDS, 0, NULL, ColorMasks[0], ColorMasks[1], ColorMasks[2]);
    if (!*palette)
    {
        if (starting)
            DisablePrimary();
        return E_FAIL;
    }
    if (starting)
        RETAILMSG(1, (L"CTR: Display mode ready\r\n"));
    return S_OK;
}

void CtrDisplay::StopRefresh()
{
    if (!thread_)
        return;
    SetEvent(stop_);
    WaitForSingleObject(thread_, INFINITE);
    CloseHandle(thread_);
    thread_ = NULL;
}

BOOL CtrDisplay::DisablePrimary()
{
    StopRefresh();
#ifdef CTR_EXTENDED_DISPLAY
    if (mailbox_ && mailbox_[0] == FrameMagic && mailbox_[8] == 0x31494447)
        mailbox_[8] = 0;
    if (showLogs_)
        CloseHandle(showLogs_);
    if (logImage_)
        VirtualFree(logImage_, 0, MEM_RELEASE);
    showLogs_ = NULL;
    logImage_ = NULL;
    haveLogRevision_ = false;
    logVisible_ = false;
#endif
    delete m_pPrimarySurface;
    m_pPrimarySurface = NULL;
    if (stop_)
        CloseHandle(stop_);
    if (snapshot_)
        VirtualFree(snapshot_, 0, MEM_RELEASE);
    if (primary_)
        VirtualFree(primary_, 0, MEM_RELEASE);
    if (video_)
        MmUnmapIoSpace((void *)video_, VideoEnd - VideoStart);
    if (mailPage_)
        MmUnmapIoSpace(mailPage_, 0x1000);
    stop_ = NULL;
    snapshot_ = NULL;
    primary_ = NULL;
    video_ = NULL;
    mailbox_ = NULL;
    mailPage_ = NULL;
    return TRUE;
}

SCODE CtrDisplay::AllocSurface(GPESurf **surface, int width, int height, EGPEFormat format, int flags)
{
    if (!surface)
        return E_INVALIDARG;
    *surface = NULL;
    if (width <= 0 || height <= 0 || format < gpe1Bpp || format >= gpeUndefined)
        return E_INVALIDARG;
    if (flags & GPE_REQUIRE_VIDEO_MEMORY)
        return E_OUTOFMEMORY;
    if (format == gpeDeviceCompatible)
        format = gpe16Bpp;
    GPESurf *allocated = new GPESurf(width, height, format);
    if (!allocated || !allocated->Buffer())
    {
        delete allocated;
        return E_OUTOFMEMORY;
    }
    *surface = allocated;
    return S_OK;
}

SCODE CtrDisplay::SetPalette(const PALETTEENTRY *, unsigned short, unsigned short)
{
    return E_NOTIMPL;
}

int CtrDisplay::InVBlank()
{
    return 0;
}

ULONG *CtrDisplay::GetClearTypeRGBMasks()
{
    return ColorMasks;
}

SCODE CtrDisplay::BltLocked(GPEBltParms *parms)
{
    EnterCriticalSection(&lock_);
    SCODE result = EmulatedBlt(parms);
    LeaveCriticalSection(&lock_);
    return result;
}

SCODE CtrDisplay::BltPrepare(GPEBltParms *parms)
{
    parms->pBlt = static_cast<SCODE (GPE::*)(GPEBltParms *)>(&CtrDisplay::BltLocked);
    return S_OK;
}

SCODE CtrDisplay::BltComplete(GPEBltParms *)
{
    return S_OK;
}

SCODE CtrDisplay::LineLocked(GPELineParms *parms)
{
    EnterCriticalSection(&lock_);
    SCODE result = EmulatedLine(parms);
    LeaveCriticalSection(&lock_);
    return result;
}

SCODE CtrDisplay::Line(GPELineParms *parms, EGPEPhase phase)
{
    if (phase == gpeSingle)
        return LineLocked(parms);
    if (phase == gpePrepare)
        parms->pLine = static_cast<SCODE (GPE::*)(GPELineParms *)>(&CtrDisplay::LineLocked);
    return S_OK;
}

SCODE CtrDisplay::SetPointerShape(GPESurf *mask, GPESurf *color, int xHot, int yHot, int width, int height)
{
    if (mask && (width <= 0 || width > CursorLimit || height <= 0 || height > CursorLimit ||
        mask->Format() != gpe1Bpp || !mask->Buffer() || mask->Width() < width ||
        mask->Height() < height * (color ? 1 : 2)))
        return E_INVALIDARG;
    if (mask && color && (!color->Buffer() || color->Width() < width || color->Height() < height ||
        (color->Format() != gpe16Bpp && color->Format() != gpe24Bpp && color->Format() != gpe32Bpp)))
        return E_NOTIMPL;
    EnterCriticalSection(&lock_);
    cursorWidth_ = mask ? width : 0;
    cursorHeight_ = mask ? height : 0;
    hotX_ = xHot;
    hotY_ = yHot;
    if (mask)
    {
        const BYTE *maskBits = (const BYTE *)mask->Buffer();
        for (int y = 0; y < height; ++y)
        {
            const BYTE *andRow = maskBits + y * mask->Stride();
            const BYTE *xorRow = color ? NULL : maskBits + (y + height) * mask->Stride();
            const BYTE *colorRow = color ? (const BYTE *)color->Buffer() + y * color->Stride() : NULL;
            for (int x = 0; x < width; ++x)
            {
                int i = y * CursorLimit + x;
                BYTE bit = (BYTE)(0x80 >> (x & 7));
                cursorAnd_[i] = (andRow[x >> 3] & bit) ? 0xFFFF : 0;
                if (!color)
                    cursorXor_[i] = (xorRow[x >> 3] & bit) ? 0xFFFF : 0;
                else if (color->Format() == gpe16Bpp)
                    cursorXor_[i] = ((const WORD *)colorRow)[x];
                else
                {
                    const BYTE *pixel = colorRow + x * color->BytesPerPixel();
                    cursorXor_[i] = (WORD)(((pixel[2] & 0xF8) << 8) |
                        ((pixel[1] & 0xFC) << 3) | (pixel[0] >> 3));
                }
            }
        }
    }
    LeaveCriticalSection(&lock_);
    return S_OK;
}

SCODE CtrDisplay::MovePointer(int x, int y)
{
    EnterCriticalSection(&lock_);
    cursorX_ = x;
    cursorY_ = y;
    LeaveCriticalSection(&lock_);
    return S_OK;
}

void CtrDisplay::TakeSnapshot()
{
    EnterCriticalSection(&lock_);
    CopyMemory(snapshot_, primary_, Pitch * DesktopHeight);
    if (cursorX_ != -1 && cursorY_ != -1)
    {
        for (int y = 0; y < cursorHeight_; ++y)
        {
            int screenY = cursorY_ - hotY_ + y;
            if (screenY < 0 || screenY >= DesktopHeight)
                continue;
            for (int x = 0; x < cursorWidth_; ++x)
            {
                int screenX = cursorX_ - hotX_ + x;
                if (screenX < 0 || screenX >= DesktopWidth)
                    continue;
                int cursorPixel = y * CursorLimit + x;
                WORD &pixel = snapshot_[screenY * DesktopWidth + screenX];
                pixel = (pixel & cursorAnd_[cursorPixel]) ^ cursorXor_[cursorPixel];
            }
        }
    }
    LeaveCriticalSection(&lock_);
}

volatile BYTE *CtrDisplay::FrameBuffer(DWORD address, int width)
{
    DWORD bytes = width * LcdHeight * 3;
    if (address < VideoStart || address > VideoEnd - bytes)
        return NULL;
    return video_ + (address - VideoStart);
}

void CtrDisplay::CopyToLcd(volatile BYTE *lcd, const WORD *image, int width, int stride)
{
    if (!lcd)
        return;
    for (int x = 0; x < width; ++x)
    {
        volatile BYTE *column = lcd + x * LcdHeight * 3;
        for (int y = LcdHeight - 1; y >= 0; --y)
        {
            WritePixel(column, image[y * stride + x]);
            column += 3;
        }
    }
}

#ifdef CTR_EXTENDED_DISPLAY
void CtrDisplay::RefreshLogText()
{
    BYTE text[sizeof logText_];
    DWORD revision = mailbox_[10];
    if (haveLogRevision_ && revision == logRevision_)
        return;
    const volatile BYTE *cells = (const volatile BYTE *)mailbox_ + 0x40;
    for (unsigned i = 0; i < sizeof(text); ++i)
        text[i] = cells[i];
    if (mailbox_[10] != revision)
        return;
    CopyMemory(logText_, text, sizeof(text));
    logRevision_ = revision;
    haveLogRevision_ = true;
    BuildLogImage();
}

void CtrDisplay::DrawLogCharacter(int x, int y, BYTE character, WORD foreground, int scale)
{
    if (character < 32 || character > 126)
        return;
    const BYTE *rows = ConsoleFontRows[character - 32];
    for (int row = 0; row < 7; ++row)
        for (int column = 0; column < 4; ++column)
            if (rows[row] & (8 >> column))
                for (int dy = 0; dy < scale; ++dy)
                    for (int dx = 0; dx < scale; ++dx)
                        logImage_[(y + row * scale + dy) * BottomWidth + x + column * scale + dx] = foreground;
}

void CtrDisplay::BuildLogImage()
{
    const int textColumns = 53;
    const int textRows = 25;
    ZeroMemory(logImage_, BottomWidth * LcdHeight * sizeof(WORD));
    for (int y = 1; y < 27; ++y)
        for (int x = 1; x < 93; ++x)
            logImage_[y * BottomWidth + x] = 0x4208;

    static const char desktop[] = "Desktop";
    for (unsigned i = 0; i < sizeof(desktop) - 1; ++i)
        DrawLogCharacter(7 + i * 12, 7, desktop[i], 0xFFFF, 2);
    for (int row = 0; row < textRows; ++row)
        for (int column = 0; column < textColumns; ++column)
            DrawLogCharacter(1 + column * 6, 32 + row * 8, logText_[row * textColumns + column], 0xFFFF, 1);
}
#endif

void CtrDisplay::Flush()
{
    if (mailbox_[0] != FrameMagic)
        return;
    TakeSnapshot();

    DWORD rendered[6];
    int renderedCount = 0;
    for (int bank = 0; bank < 2; ++bank)
    {
        for (int eye = 0; eye < 2; ++eye)
        {
            DWORD address = mailbox_[1 + bank * 3 + eye];
            volatile BYTE *lcd = FrameBuffer(address, DesktopWidth);
            if (!lcd)
                continue;
            int index;
            for (index = 0; index < renderedCount; ++index)
                if (rendered[index] == address)
                    break;
            if (index == renderedCount)
            {
                CopyToLcd(lcd, snapshot_, DesktopWidth, DesktopWidth);
                rendered[renderedCount++] = address;
            }
        }
    }

#ifdef CTR_EXTENDED_DISPLAY
    const DWORD owner = 0x31494447;
    if (mailbox_[8] != owner)
    {
        mailbox_[8] = owner;
        for (int attempt = 0; attempt < 8 && mailbox_[9]; ++attempt)
            Sleep(1);
    }
    if (mailbox_[9])
        return;
    bool showLog = WaitForSingleObject(showLogs_, 0) == WAIT_OBJECT_0;
    if (showLog)
    {
        if (!logVisible_)
            BuildLogImage();
        RefreshLogText();
    }

    for (int bank = 0; bank < 2; ++bank)
    {
        DWORD address = mailbox_[3 + bank * 3];
        volatile BYTE *lcd = FrameBuffer(address, BottomWidth);
        if (!lcd)
            continue;
        int index;
        for (index = 0; index < renderedCount; ++index)
            if (rendered[index] == address)
                break;
        if (index != renderedCount)
            continue;
        rendered[renderedCount++] = address;

        if (showLog)
            CopyToLcd(lcd, logImage_, BottomWidth, BottomWidth);
        else
            CopyToLcd(lcd, snapshot_ + LcdHeight * DesktopWidth + BottomLeft, BottomWidth, DesktopWidth);
    }
    logVisible_ = showLog;
#endif
}

DWORD WINAPI CtrDisplay::RefreshEntry(void *context)
{
    ((CtrDisplay *)context)->Refresh();
    return 0;
}

void CtrDisplay::Refresh()
{
    while (WaitForSingleObject(stop_, 0) == WAIT_TIMEOUT)
    {
        DWORD started = GetTickCount();
        Flush();
        DWORD elapsed = GetTickCount() - started;
        if (WaitForSingleObject(stop_, elapsed < FrameInterval ? FrameInterval - elapsed : 1) != WAIT_TIMEOUT)
            break;
    }
}

CtrDisplay *display = NULL;
}

GPE *GetGPE()
{
    if (!display)
    {
        CtrDisplay *instance = new CtrDisplay;
        CtrDisplay *existing = (CtrDisplay *)InterlockedCompareExchangePointer(
            (void *volatile *)&display, instance, NULL);
        if (existing)
            delete instance;
    }
    return display;
}

ULONG *APIENTRY DrvGetMasks(DHPDEV)
{
    return ColorMasks;
}

BOOL DisplayInit(LPCTSTR, DWORD)
{
    return GetGPE() != NULL;
}

BOOL GPEEnableDriver(ULONG version, ULONG size, DRVENABLEDATA *out, PENGCALLBACKS callbacks);

extern "C" BOOL APIENTRY DrvEnableDriver(ULONG version, ULONG size, DRVENABLEDATA *out,
    PENGCALLBACKS callbacks)
{
    return GPEEnableDriver(version, size, out, callbacks);
}

void RegisterDDHALAPI()
{
}
