// SPDX-FileCopyrightText: 2026 syunnPC
// SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

#include "CtrInputAdc.h"
#include <ceddk.h>

#define SPI_MUX_PHYSICAL   0x101401C0UL
#define CODEC_CLOCK_PHYSICAL 0x10141220UL
#define SPI_PHYSICAL       0x10142800UL
#define SPI_MAP_SIZE       0x20

#define SPI_CONTROL        0x00
#define SPI_SELECT         0x04
#define SPI_LENGTH         0x08
#define SPI_FIFO           0x0C
#define SPI_FIFO_STATUS    0x10
#define SPI_IRQ_MASK       0x18
#define SPI_IRQ_ACK        0x1C

#define SPI_START          0x8000UL
#define SPI_TRANSMIT       0x2000UL
#define SPI_SPEED_16MHZ    5UL
#define SPI_FIFO_BUSY      1UL
#define SPI_IRQ_ALL        7UL
#define SPI_FIFO_BLOCK     32
#define SPI_POLL_LIMIT     100000UL

#define ADC_SETUP_PAGE     0x67
#define ADC_DATA_PAGE      0xFB
#define ADC_DATA_REGISTER  0x01
#define ADC_DATA_SIZE      52
#define ADC_STATUS         0x26
#define ADC_NOT_READY      0x02
#define ADC_PEN_UP         0x1000
#define ADC_SAMPLE_MASK    0x0FFF

static volatile WORD *spiMux;
static volatile BYTE *codecClock;
static volatile DWORD *spiRegs;
static WORD savedMuxBit;
static BYTE savedClockBit;
static DWORD savedIrqMask;
static BOOL routingConfigured;
static BOOL adcRunning;

#define SPI_REG(offset) (spiRegs[(offset) / sizeof(DWORD)])

static PVOID MapRegister(DWORD physical, ULONG bytes)
{
    PHYSICAL_ADDRESS address;

    address.QuadPart = physical;
    return MmMapIoSpace(address, bytes, FALSE);
}

static BOOL WaitClear(unsigned offset, DWORD mask)
{
    DWORD attempts;

    for (attempts = 0; attempts < SPI_POLL_LIMIT; ++attempts) {
        if ((SPI_REG(offset) & mask) == 0)
            return TRUE;
    }
    return FALSE;
}

static void EndTransaction(void)
{
    SPI_REG(SPI_SELECT) = 0;
    SPI_REG(SPI_IRQ_ACK) = SPI_IRQ_ALL;
}

static BOOL Transfer(const BYTE *tx, BYTE *rx, unsigned count)
{
    unsigned base;
    unsigned slot;
    DWORD word;

    if (!WaitClear(SPI_CONTROL, SPI_START))
        return FALSE;

    SPI_REG(SPI_LENGTH) = count;
    SPI_REG(SPI_CONTROL) = SPI_START | SPI_SPEED_16MHZ |
                          (tx != NULL ? SPI_TRANSMIT : 0);

    for (base = 0; base < count; base += sizeof(DWORD)) {
        if (base % SPI_FIFO_BLOCK == 0 &&
            !WaitClear(SPI_FIFO_STATUS, SPI_FIFO_BUSY))
            return FALSE;

        if (tx != NULL) {
            word = 0;
            for (slot = 0; slot < sizeof(DWORD) && base + slot < count; ++slot)
                word |= (DWORD)tx[base + slot] << (slot * 8);
            SPI_REG(SPI_FIFO) = word;
        } else {
            word = SPI_REG(SPI_FIFO);
            for (slot = 0; slot < sizeof(DWORD) && base + slot < count; ++slot)
                rx[base + slot] = (BYTE)(word >> (slot * 8));
        }
    }

    return WaitClear(SPI_CONTROL, SPI_START);
}

static BOOL WriteRegister(BYTE reg, BYTE value)
{
    BYTE bytes[2];
    BOOL ok;

    bytes[0] = (BYTE)(reg << 1);
    bytes[1] = value;
    ok = Transfer(bytes, NULL, sizeof(bytes));
    EndTransaction();
    return ok;
}

static BOOL ReadRegisters(BYTE reg, BYTE *bytes, unsigned count)
{
    BYTE command;
    BOOL ok;

    command = (BYTE)((reg << 1) | 1);
    ok = Transfer(&command, NULL, 1) && Transfer(NULL, bytes, count);
    EndTransaction();
    return ok;
}

static BOOL UpdateRegister(BYTE reg, BYTE mask, BYTE desired)
{
    BYTE current;

    if (!ReadRegisters(reg, &current, 1))
        return FALSE;
    return WriteRegister(reg, (BYTE)((current & ~mask) | (desired & mask)));
}

static BOOL SetUpAdc(void)
{
    static const BYTE writes[][2] = {
        {0x24, 0x98}, {0x26, 0x00}, {0x25, 0x43}, {0x24, 0x18},
        {0x17, 0x43}, {0x19, 0x69}, {0x1B, 0x80}, {0x27, 0x11},
        {0x26, 0xEC}, {0x24, 0x18}, {0x25, 0x53}
    };
    unsigned i;

    if (!WriteRegister(0, ADC_SETUP_PAGE))
        return FALSE;
    for (i = 0; i < sizeof(writes) / sizeof(writes[0]); ++i) {
        if (!WriteRegister(writes[i][0], writes[i][1]))
            return FALSE;
    }

    return UpdateRegister(0x26, 0x80, 0x80) &&
           UpdateRegister(0x24, 0x80, 0x00) &&
           UpdateRegister(0x25, 0x3C, 0x10);
}

void CtrInputAdcDeinit(void)
{
    adcRunning = FALSE;
    if (routingConfigured) {
        EndTransaction();
        SPI_REG(SPI_IRQ_MASK) =
            (SPI_REG(SPI_IRQ_MASK) & ~SPI_IRQ_ALL) | savedIrqMask;
        *codecClock = (BYTE)((*codecClock & ~2U) | savedClockBit);
        *spiMux = (WORD)((*spiMux & ~2U) | savedMuxBit);
        routingConfigured = FALSE;
    }

    if (spiRegs != NULL) {
        MmUnmapIoSpace((PVOID)spiRegs, SPI_MAP_SIZE);
        spiRegs = NULL;
    }
    if (codecClock != NULL) {
        MmUnmapIoSpace((PVOID)codecClock, sizeof(*codecClock));
        codecClock = NULL;
    }
    if (spiMux != NULL) {
        MmUnmapIoSpace((PVOID)spiMux, sizeof(*spiMux));
        spiMux = NULL;
    }
}

BOOL CtrInputAdcInit(void)
{
    if (adcRunning)
        return TRUE;

    spiMux = (volatile WORD *)MapRegister(SPI_MUX_PHYSICAL, sizeof(*spiMux));
    codecClock = (volatile BYTE *)MapRegister(CODEC_CLOCK_PHYSICAL, sizeof(*codecClock));
    spiRegs = (volatile DWORD *)MapRegister(SPI_PHYSICAL, SPI_MAP_SIZE);

    if (spiMux == NULL || codecClock == NULL || spiRegs == NULL) {
        CtrInputAdcDeinit();
        return FALSE;
    }

    savedMuxBit = (WORD)(*spiMux & 2U);
    savedClockBit = (BYTE)(*codecClock & 2U);
    *spiMux = (WORD)(*spiMux | 2U);
    *codecClock = (BYTE)(*codecClock | 2U);
    routingConfigured = TRUE;

    savedIrqMask = SPI_REG(SPI_IRQ_MASK) & SPI_IRQ_ALL;
    SPI_REG(SPI_IRQ_MASK) |= SPI_IRQ_ALL;
    EndTransaction();
    if (!SetUpAdc()) {
        CtrInputAdcDeinit();
        return FALSE;
    }

    adcRunning = TRUE;
    return TRUE;
}

static WORD ReadBigEndian(const BYTE *bytes)
{
    return (WORD)(((WORD)bytes[0] << 8) | bytes[1]);
}

BOOL CtrInputAdcRead(CTR_INPUT_ADC_STATE *state)
{
    BYTE status;
    BYTE samples[ADC_DATA_SIZE];
    WORD touchX;
    CTR_INPUT_ADC_STATE next;

    if (!adcRunning || state == NULL)
        return FALSE;

    if (!WriteRegister(0, ADC_SETUP_PAGE) ||
        !ReadRegisters(ADC_STATUS, &status, 1) ||
        (status & ADC_NOT_READY) != 0)
        return FALSE;

    if (!WriteRegister(0, ADC_DATA_PAGE) ||
        !ReadRegisters(ADC_DATA_REGISTER, samples, sizeof(samples)))
        return FALSE;

    touchX = ReadBigEndian(samples);
    next.TouchPressed = (touchX & ADC_PEN_UP) == 0;
    next.TouchX = touchX & ADC_SAMPLE_MASK;
    next.TouchY = ReadBigEndian(samples + 10) & ADC_SAMPLE_MASK;
    next.CircleX = ReadBigEndian(samples + 36) & ADC_SAMPLE_MASK;
    next.CircleY = ReadBigEndian(samples + 20) & ADC_SAMPLE_MASK;
    *state = next;
    return TRUE;
}
