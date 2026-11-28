// SPDX-FileCopyrightText: 2026 syunnPC
// SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

#include <windows.h>
#include <nkintr.h>
#include "CtrConsole.h"
#include "DisplayMailbox.h"
#include "ConsoleFontData.h"

#define SCREEN_WIDTH 320
#define SCREEN_HEIGHT 240
#define CELL_WIDTH 6
#define CELL_HEIGHT 9
#define TEXT_COLUMNS 53
#define TEXT_ROWS 25
#define TEXT_BYTES (TEXT_COLUMNS * TEXT_ROWS)
#define VRAM_PHYSICAL 0x18000000UL
#define VRAM_BYTES 0x00600000UL
#define VRAM_UNCACHED 0xBF000000UL
#define FRAME_BYTES (SCREEN_WIDTH * SCREEN_HEIGHT * 3)

extern const DWORD g_ctrLowerPhysical[2];
static volatile BYTE *frames[2];
static unsigned column;
static unsigned row;
static BOOL initialized;
#ifndef CTR_EXTENDED_DISPLAY
static BYTE textCells[TEXT_BYTES];
#endif

void CtrDrainWrites(void);
DWORD CtrConsoleDisableIrq(void);
void CtrConsoleRestoreIrq(DWORD savedIrqMask);

#ifdef CTR_EXTENDED_DISPLAY
#define MAILBOX_UNCACHED (0xBD000000UL + (CTR_DISPLAY_MAILBOX_PHYSICAL & 0xFFFFFUL))
#define MAIL_WORD(offset) (*(volatile DWORD *)(MAILBOX_UNCACHED + (offset)))
#define textCells ((volatile BYTE *)(MAILBOX_UNCACHED + CTR_DISPLAY_MAILBOX_CELLS_OFFSET))
#endif

static void WriteConsolePixel(unsigned x, unsigned y, BYTE red, BYTE green, BYTE blue)
{
    volatile BYTE *pixel;
    unsigned bank;
    unsigned offset;

    offset = 3 * (x * SCREEN_HEIGHT + (SCREEN_HEIGHT - 1 - y));
    for (bank = 0; bank < 2; ++bank) {
        if (frames[bank] != NULL) {
            pixel = frames[bank] + offset;
            pixel[0] = blue;
            pixel[1] = green;
            pixel[2] = red;
        }
    }
}

static void PaintCharacter(unsigned cell, BYTE character)
{
    unsigned x;
    unsigned y;
    unsigned pixelX;
    unsigned pixelY;
    BYTE dots;
    BYTE intensity;

    x = (cell % TEXT_COLUMNS) * CELL_WIDTH;
    y = (cell / TEXT_COLUMNS) * CELL_HEIGHT;
    for (pixelY = 0; pixelY < CELL_HEIGHT; ++pixelY) {
        dots = 0;
        if (pixelY > 0 && pixelY < 8)
            dots = ConsoleFontRows[character - 32][pixelY - 1];

        for (pixelX = 0; pixelX < CELL_WIDTH; ++pixelX) {
            intensity = 0;
            if (pixelX > 0 && pixelX < 5 && (dots & (1 << (4 - pixelX))))
                intensity = 255;
            WriteConsolePixel(x + pixelX, y + pixelY, intensity, intensity, intensity);
        }
    }
}

static BOOL BeginPhysicalWrites(void)
{
#ifdef CTR_EXTENDED_DISPLAY
    if (MAIL_WORD(CTR_DISPLAY_MAILBOX_OWNER_OFFSET) == CTR_DISPLAY_MAILBOX_GDI_OWNER)
        return FALSE;
    MAIL_WORD(CTR_DISPLAY_MAILBOX_BUSY_OFFSET) = 1;
    CtrDrainWrites();
    if (MAIL_WORD(CTR_DISPLAY_MAILBOX_OWNER_OFFSET) == CTR_DISPLAY_MAILBOX_GDI_OWNER) {
        MAIL_WORD(CTR_DISPLAY_MAILBOX_BUSY_OFFSET) = 0;
        CtrDrainWrites();
        return FALSE;
    }
#endif
    return TRUE;
}

static void FinishPhysicalWrites(void)
{
    CtrDrainWrites();
#ifdef CTR_EXTENDED_DISPLAY
    MAIL_WORD(CTR_DISPLAY_MAILBOX_BUSY_OFFSET) = 0;
    CtrDrainWrites();
#endif
}

static void PublishText(void)
{
#ifdef CTR_EXTENDED_DISPLAY
    CtrDrainWrites();
    ++MAIL_WORD(CTR_DISPLAY_MAILBOX_VERSION_OFFSET);
    CtrDrainWrites();
#endif
}

static void PaintText(void)
{
    unsigned index;

    for (index = 0; index < TEXT_BYTES; ++index)
        PaintCharacter(index, textCells[index]);
}

static void InitializeConsole(void)
{
    unsigned index;
    DWORD address;

    if (initialized)
        return;

    for (index = 0; index < 2; ++index) {
        address = g_ctrLowerPhysical[index];
        if (address >= VRAM_PHYSICAL &&
            address - VRAM_PHYSICAL <= VRAM_BYTES - FRAME_BYTES)
            frames[index] = (volatile BYTE *)(VRAM_UNCACHED + address - VRAM_PHYSICAL);
    }

    for (index = 0; index < TEXT_BYTES; ++index)
        textCells[index] = ' ';
    PublishText();
    if (BeginPhysicalWrites()) {
        PaintText();
        FinishPhysicalWrites();
    }
    initialized = TRUE;
}

void CtrConsoleMark(unsigned stage)
{
    static const BYTE colors[][3] = {{0, 255, 255}, {255, 0, 255}, {255, 255, 0}};
    unsigned x;
    unsigned y;
    DWORD savedIrqMask;

    if (stage >= sizeof(colors) / sizeof(colors[0]))
        return;
    savedIrqMask = CtrConsoleDisableIrq();
    InitializeConsole();
    if (BeginPhysicalWrites()) {
        for (x = stage * SCREEN_WIDTH / 3; x < (stage + 1) * SCREEN_WIDTH / 3; ++x) {
            for (y = TEXT_ROWS * CELL_HEIGHT; y < SCREEN_HEIGHT; ++y)
                WriteConsolePixel(x, y, colors[stage][0], colors[stage][1], colors[stage][2]);
        }
        FinishPhysicalWrites();
    }
    CtrConsoleRestoreIrq(savedIrqMask);
}

static void WriteCharacter(BYTE character)
{
    unsigned index;
    int changed;
    BOOL scroll;

    changed = -1;
    scroll = FALSE;
    if (character == '\r') {
        column = 0;
    } else if (character == '\n') {
        column = 0;
        ++row;
    } else {
        if (character < 32 || character > 126)
            character = '?';
        changed = row * TEXT_COLUMNS + column;
        textCells[changed] = character;
        if (++column == TEXT_COLUMNS) {
            column = 0;
            ++row;
        }
    }

    if (row == TEXT_ROWS) {
        for (index = 0; index < TEXT_BYTES - TEXT_COLUMNS; ++index)
            textCells[index] = textCells[index + TEXT_COLUMNS];
        for (; index < TEXT_BYTES; ++index)
            textCells[index] = ' ';
        --row;
        scroll = TRUE;
    }

    if (scroll || changed >= 0) {
        PublishText();
        if (BeginPhysicalWrites()) {
            if (scroll)
                PaintText();
            else
                PaintCharacter((unsigned)changed, character);
            FinishPhysicalWrites();
        }
    }
}

void OEMInitDebugSerial(void)
{
    CtrConsoleMark(0);
}

void OEMWriteDebugByte(BYTE character)
{
    DWORD savedIrqMask;

    savedIrqMask = CtrConsoleDisableIrq();
    InitializeConsole();
    WriteCharacter(character);
    CtrConsoleRestoreIrq(savedIrqMask);
}

void OEMWriteDebugString(unsigned short *message)
{
    DWORD savedIrqMask;

    if (message == NULL)
        return;
    savedIrqMask = CtrConsoleDisableIrq();
    InitializeConsole();
    while (*message != 0) {
        WriteCharacter(*message <= 126 ? (BYTE)*message : '?');
        ++message;
    }
    CtrConsoleRestoreIrq(savedIrqMask);
}

int OEMReadDebugByte(void)
{
    return -1;
}

void OEMWriteDebugLED(WORD index, DWORD pattern)
{
    UNREFERENCED_PARAMETER(index);
    UNREFERENCED_PARAMETER(pattern);
}
