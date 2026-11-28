// SPDX-FileCopyrightText: 2026 syunnPC
// SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

#include <windows.h>
#include <ceddk.h>
#include <pkfuncs.h>
#include "CtrInputAdc.h"

#define HID_KEYS_PHYSICAL 0x10146000UL
#define HID_WHEEL_UP      (1U << 6)
#define HID_WHEEL_DOWN    (1U << 7)
#define HID_RIGHT         (1U << 8)
#define HID_LEFT          (1U << 9)

#define POINTER_POLL_MS 12
#define TOUCH_RELEASE_MS 60
#define CIRCLE_CENTER 2048
#define CIRCLE_DEADBAND 250

#ifdef CTR_EXTENDED_DISPLAY
#define DESKTOP_WIDTH 400
#define DESKTOP_HEIGHT 480
#define MCU_I2C_PHYSICAL 0x10144000UL
#define I2C_BUSY  0x80
#define I2C_READ  0x20
#define I2C_ACK   0x10
#define I2C_ERROR 0x04
#define I2C_START 0x02
#define I2C_STOP  0x01
#define I2C_POLL_LIMIT 10000U
#define HOME_POLL_MS 24
#else
#define DESKTOP_WIDTH 400
#define DESKTOP_HEIGHT 240
#endif

typedef struct _POINTER_CONTEXT {
    HANDLE stop;
    HANDLE worker;
} POINTER_CONTEXT;

static PVOID MapRegisters(DWORD physical, ULONG bytes)
{
    PHYSICAL_ADDRESS address;

    address.QuadPart = physical;
    return MmMapIoSpace(address, bytes, FALSE);
}

static int Clamp(int value, int maximum)
{
    if (value < 0)
        return 0;
    if (value > maximum)
        return maximum;
    return value;
}

static int CircleStep(WORD sample)
{
    int displacement;
    int magnitude;
    int step;

    displacement = CIRCLE_CENTER - (int)sample;
    magnitude = displacement < 0 ? -displacement : displacement;
    if (magnitude <= CIRCLE_DEADBAND)
        return 0;
    step = 1 + ((magnitude - CIRCLE_DEADBAND - 1) * 8) /
               (CIRCLE_CENTER - CIRCLE_DEADBAND);
    return displacement < 0 ? -step : step;
}

static void Move(int x, int y)
{
    mouse_event(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE,
                (DWORD)x * 65535UL / (DESKTOP_WIDTH - 1),
                (DWORD)y * 65535UL / (DESKTOP_HEIGHT - 1), 0, 0);
}

#ifdef CTR_EXTENDED_DISPLAY
static BOOL WaitI2c(volatile BYTE *registers)
{
    unsigned count;

    for (count = 0; count < I2C_POLL_LIMIT; ++count) {
        if ((registers[1] & I2C_BUSY) == 0)
            return TRUE;
    }
    return FALSE;
}

static BOOL I2cCommand(volatile BYTE *registers, BYTE command)
{
    registers[1] = (BYTE)(I2C_BUSY | command);
    return WaitI2c(registers) && (registers[1] & I2C_ERROR) == 0;
}

static BOOL SendI2c(volatile BYTE *registers, BYTE value, BYTE command)
{
    registers[0] = value;
    return I2cCommand(registers, command);
}

static BOOL ReadHome(volatile BYTE *registers, BOOL *pressed)
{
    unsigned index;
    BYTE received;

    received = 0;
    if (!WaitI2c(registers))
        return FALSE;
    if (!SendI2c(registers, 0x4A, I2C_START) ||
        !SendI2c(registers, 0x7F, 0) ||
        !SendI2c(registers, 0x4B, I2C_START)) {
        I2cCommand(registers, I2C_STOP);
        return FALSE;
    }

    for (index = 0; index < 19; ++index) {
        if (!I2cCommand(registers, (BYTE)(I2C_READ |
                         (index == 18 ? I2C_STOP : I2C_ACK)))) {
            I2cCommand(registers, I2C_STOP);
            return FALSE;
        }
        received = registers[0];
    }
    *pressed = (received & 2U) == 0;
    return TRUE;
}
#endif

static DWORD WINAPI PointerThread(LPVOID parameter)
{
    POINTER_CONTEXT *context;
    volatile WORD *keys;
    CTR_INPUT_ADC_STATE sample;
    BOOL adcReady;
    BOOL touch;
    BOOL left;
    BOOL right;
    BOOL nextLeft;
    BOOL nextRight;
    WORD nowKeys;
    WORD oldKeys;
    WORD wheelEdges;
    DWORD tick;
    DWORD lastTouch;
    DWORD lastAdcAttempt;
    DWORD flags;
    int x;
    int y;
    int nextX;
    int nextY;
#ifdef CTR_EXTENDED_DISPLAY
    volatile BYTE *i2c;
    HANDLE keyboardToggle;
    DWORD lastHome;
    BOOL homeSample;
    BOOL previousHome;
    BOOL havePreviousHome;
    BOOL stableHome;
#endif

    context = (POINTER_CONTEXT *)parameter;
    do {
        if (WaitForSingleObject(context->stop, 0) != WAIT_TIMEOUT)
            return 0;
    } while (WaitForAPIReady(SH_WMGR, 100) != WAIT_OBJECT_0);

    keys = (volatile WORD *)MapRegisters(HID_KEYS_PHYSICAL, sizeof(*keys));
    adcReady = CtrInputAdcInit();
    x = 200;
    y = 120;
    touch = FALSE;
    left = FALSE;
    right = FALSE;
    oldKeys = 0;
    lastTouch = GetTickCount();
    lastAdcAttempt = lastTouch;
#ifdef CTR_EXTENDED_DISPLAY
    i2c = (volatile BYTE *)MapRegisters(MCU_I2C_PHYSICAL, 2);
    keyboardToggle = CreateEvent(NULL, FALSE, FALSE, L"CTRKeyboardToggle");
    lastHome = lastTouch - HOME_POLL_MS;
    previousHome = FALSE;
    havePreviousHome = FALSE;
    stableHome = FALSE;
#endif
    Move(x, y);

    while (WaitForSingleObject(context->stop, POINTER_POLL_MS) == WAIT_TIMEOUT) {
        tick = GetTickCount();
        nowKeys = keys != NULL ? (WORD)~*keys : 0;
        if (!adcReady && tick - lastAdcAttempt >= 1000) {
            lastAdcAttempt = tick;
            adcReady = CtrInputAdcInit();
        }

        nextX = x;
        nextY = y;
        if (adcReady && CtrInputAdcRead(&sample)) {
            lastTouch = tick;
            touch = sample.TouchPressed;
            if (touch) {
#ifdef CTR_EXTENDED_DISPLAY
                nextX = 40 + ((DWORD)sample.TouchX * 320 >> 12);
                nextY = 240 + ((DWORD)sample.TouchY * 240 >> 12);
#else
                nextX = (DWORD)sample.TouchX * DESKTOP_WIDTH >> 12;
                nextY = (DWORD)sample.TouchY * DESKTOP_HEIGHT >> 12;
#endif
            } else {
                nextX += CircleStep(sample.CircleX);
                nextY += CircleStep(sample.CircleY);
            }
        } else if (tick - lastTouch >= TOUCH_RELEASE_MS) {
            touch = FALSE;
        }

        nextX = Clamp(nextX, DESKTOP_WIDTH - 1);
        nextY = Clamp(nextY, DESKTOP_HEIGHT - 1);
        if (nextX != x || nextY != y) {
            x = nextX;
            y = nextY;
            Move(x, y);
        }

        nextLeft = touch || (nowKeys & HID_LEFT) != 0;
        nextRight = (nowKeys & HID_RIGHT) != 0;
        flags = 0;
        if (nextLeft != left)
            flags |= nextLeft ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
        if (nextRight != right)
            flags |= nextRight ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
        if (flags != 0)
            mouse_event(flags, 0, 0, 0, 0);
        left = nextLeft;
        right = nextRight;

        wheelEdges = (WORD)(nowKeys & ~oldKeys);
        if ((wheelEdges & HID_WHEEL_UP) != 0)
            mouse_event(MOUSEEVENTF_WHEEL, 0, 0, WHEEL_DELTA, 0);
        if ((wheelEdges & HID_WHEEL_DOWN) != 0)
            mouse_event(MOUSEEVENTF_WHEEL, 0, 0, (DWORD)-WHEEL_DELTA, 0);
        oldKeys = nowKeys;
#ifdef CTR_EXTENDED_DISPLAY
        if (i2c != NULL && keyboardToggle != NULL &&
            tick - lastHome >= HOME_POLL_MS) {
            lastHome = tick;
            if (ReadHome(i2c, &homeSample)) {
                if (havePreviousHome && homeSample == previousHome &&
                    homeSample != stableHome) {
                    stableHome = homeSample;
                    if (stableHome)
                        SetEvent(keyboardToggle);
                }
                havePreviousHome = TRUE;
                previousHome = homeSample;
            } else {
                havePreviousHome = FALSE;
            }
        }
#endif
    }

    flags = (left ? MOUSEEVENTF_LEFTUP : 0) |
            (right ? MOUSEEVENTF_RIGHTUP : 0);
    if (flags != 0)
        mouse_event(flags, 0, 0, 0, 0);
#ifdef CTR_EXTENDED_DISPLAY
    if (keyboardToggle != NULL)
        CloseHandle(keyboardToggle);
    if (i2c != NULL)
        MmUnmapIoSpace((PVOID)i2c, 2);
#endif
    CtrInputAdcDeinit();
    if (keys != NULL)
        MmUnmapIoSpace((PVOID)keys, sizeof(*keys));
    return 0;
}

DWORD PTR_Init(LPCTSTR activeKey, DWORD busContext)
{
    POINTER_CONTEXT *context;

    UNREFERENCED_PARAMETER(activeKey);
    UNREFERENCED_PARAMETER(busContext);
    context = (POINTER_CONTEXT *)LocalAlloc(LPTR, sizeof(*context));
    if (context == NULL)
        return 0;

    context->stop = CreateEvent(NULL, TRUE, FALSE, NULL);
    if (context->stop != NULL)
        context->worker = CreateThread(NULL, 0, PointerThread, context, 0, NULL);
    if (context->worker == NULL) {
        if (context->stop != NULL)
            CloseHandle(context->stop);
        LocalFree(context);
        return 0;
    }
    return (DWORD)context;
}

BOOL PTR_Deinit(DWORD deviceContext)
{
    POINTER_CONTEXT *context;

    context = (POINTER_CONTEXT *)deviceContext;
    if (context == NULL)
        return FALSE;

    if (!SetEvent(context->stop) ||
        WaitForSingleObject(context->worker, INFINITE) != WAIT_OBJECT_0)
        return FALSE;
    CloseHandle(context->worker);
    CloseHandle(context->stop);
    LocalFree(context);
    return TRUE;
}

BOOL WINAPI DllMain(HANDLE instance, DWORD reason, LPVOID reserved)
{
    UNREFERENCED_PARAMETER(instance);
    UNREFERENCED_PARAMETER(reason);
    UNREFERENCED_PARAMETER(reserved);
    return TRUE;
}
