// SPDX-FileCopyrightText: 2026 syunnPC
// SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

#include <windows.h>
#include <nkintr.h>
#include <pkfuncs.h>
#include <nkglobal.h>
#include "BoardHardware.h"
#include "CtrConsole.h"

#define GIC_UNCACHED_SECTION  0xBE000000UL
#define GIC_PHYSICAL_SECTION  0x17E00000UL
#define GIC_REG(base, offset) \
    (*(volatile DWORD *)(GIC_UNCACHED_SECTION + ((base) - GIC_PHYSICAL_SECTION) + (offset)))
#define CPU_REG(offset) GIC_REG(CTR_ARM11_GIC_CPU_PHYSICAL, (offset))
#define DIST_REG(offset) GIC_REG(CTR_ARM11_GIC_DIST_PHYSICAL, (offset))
#define TIMER_REG(offset) GIC_REG(CTR_ARM11_TIMER_PHYSICAL, (offset))

#define CPU_CONTROL      0x00
#define CPU_PRIORITY     0x04
#define CPU_ACKNOWLEDGE  0x0C
#define CPU_EOI          0x10
#define DIST_CONTROL     0x000
#define DIST_TYPE        0x004
#define DIST_ENABLE      0x100
#define DIST_DISABLE     0x180
#define DIST_CLEAR_PENDING 0x280
#define DIST_PRIORITIES  0x400
#define TIMER_LOAD       0x00
#define TIMER_CONTROL    0x08
#define TIMER_STATUS     0x0C

#define GIC_ID_MASK      0x3FFUL
#define GIC_FIRST_SPURIOUS_ID 1020
#define GIC_TIMER_MASK   (1UL << CTR_ARM11_TIMER_INTERRUPT)
#define GIC_TIMER_PRIORITY_SHIFT ((CTR_ARM11_TIMER_INTERRUPT % 4) * 8)
#define GIC_TIMER_PRIORITY_OFFSET (DIST_PRIORITIES + (CTR_ARM11_TIMER_INTERRUPT & ~3UL))

#define TIMER_PERIODIC_IRQ_ENABLED 7
#define MS_PER_SECOND 1000UL
#define MS_PER_MINUTE (60UL * MS_PER_SECOND)
#define MS_PER_HOUR   (60UL * MS_PER_MINUTE)
#define MS_PER_DAY    (24UL * MS_PER_HOUR)

#define RTC_FIRST_YEAR 1601
#define RTC_LAST_YEAR  9999
#define RTC_EPOCH_DAY  145731UL
#define DAYS_PER_400_YEARS 146097UL

static volatile DWORD rtcDay = RTC_EPOCH_DAY;
static volatile DWORD rtcMillisecond;
static volatile DWORD alarmDay;
static volatile DWORD alarmMillisecond;
static volatile BOOL alarmArmed;
static volatile BOOL alarmEnabled;

void OALCacheGlobalsInit(void);
void VfpOemInit(POEMGLOBAL oem, DWORD flags);
void CtrEnableVfpAccess(void);
void CtrDrainWrites(void);
void CtrWaitForInterrupt(void);

static void InitializeTimer(void)
{
    unsigned registerCount;
    unsigned i;
    DWORD priorities;

    CPU_REG(CPU_CONTROL) = 0;
    DIST_REG(DIST_CONTROL) = 0;
    TIMER_REG(TIMER_CONTROL) = 0;
    TIMER_REG(TIMER_STATUS) = 1;

    registerCount = (DIST_REG(DIST_TYPE) & 31U) + 1;
    for (i = 0; i < registerCount; ++i) {
        DIST_REG(DIST_DISABLE + 4 * i) = 0xFFFFFFFFUL;
        DIST_REG(DIST_CLEAR_PENDING + 4 * i) = 0xFFFFFFFFUL;
    }

    priorities = DIST_REG(GIC_TIMER_PRIORITY_OFFSET);
    priorities &= ~(0xFFUL << GIC_TIMER_PRIORITY_SHIFT);
    priorities |= 0xA0UL << GIC_TIMER_PRIORITY_SHIFT;
    DIST_REG(GIC_TIMER_PRIORITY_OFFSET) = priorities;
    DIST_REG(DIST_ENABLE) = GIC_TIMER_MASK;

    CPU_REG(CPU_PRIORITY) = 0xF0;
    DIST_REG(DIST_CONTROL) = 1;
    CPU_REG(CPU_CONTROL) = 1;
    TIMER_REG(TIMER_LOAD) = (CTR_ARM11_TIMER_HZ + MS_PER_SECOND / 2) / MS_PER_SECOND;
    TIMER_REG(TIMER_CONTROL) = TIMER_PERIODIC_IRQ_ENABLED;
    CtrDrainWrites();
}

void OEMInit(void)
{
    OEMInitDebugSerial();
    OALCacheGlobalsInit();
    CtrEnableVfpAccess();
    VfpOemInit(g_pOemGlobal, 0);
    CtrConsoleMark(1);
    InitializeTimer();
}

DWORD OEMInterruptHandler(DWORD returnAddress)
{
    DWORD token;
    DWORD id;
    DWORD now;
    DWORD result;

    UNREFERENCED_PARAMETER(returnAddress);
    token = CPU_REG(CPU_ACKNOWLEDGE);
    id = token & GIC_ID_MASK;
    if (id >= GIC_FIRST_SPURIOUS_ID)
        return SYSINTR_NOP;

    result = SYSINTR_NOP;
    if (id == CTR_ARM11_TIMER_INTERRUPT) {
        TIMER_REG(TIMER_STATUS) = 1;
        now = ++g_pNKGlobal->dwCurMSec;
        if (++rtcMillisecond == MS_PER_DAY) {
            rtcMillisecond = 0;
            ++rtcDay;
        }
        if ((LONG)(now - g_pNKGlobal->dwNextReschedTime) >= 0)
            result = SYSINTR_RESCHED;
        if (alarmEnabled && alarmArmed &&
            (rtcDay > alarmDay || (rtcDay == alarmDay && rtcMillisecond >= alarmMillisecond))) {
            alarmArmed = FALSE;
            result = SYSINTR_RTC_ALARM;
        }
    } else {
        DIST_REG(DIST_DISABLE + (id / 32) * 4) = 1UL << (id % 32);
    }

    CtrDrainWrites();
    CPU_REG(CPU_EOI) = token;
    return result;
}

void OEMInterruptHandlerFIQ(void)
{
}

BOOL OEMInterruptEnable(DWORD id, LPVOID data, DWORD bytes)
{
    UNREFERENCED_PARAMETER(data);
    UNREFERENCED_PARAMETER(bytes);
    if (id != SYSINTR_RTC_ALARM)
        return FALSE;
    alarmEnabled = TRUE;
    return TRUE;
}

void OEMInterruptDisable(DWORD id)
{
    if (id == SYSINTR_RTC_ALARM)
        alarmEnabled = FALSE;
}

void OEMInterruptDone(DWORD id)
{
    UNREFERENCED_PARAMETER(id);
}

void OEMInterruptMask(DWORD id, BOOL disable)
{
    if (id == SYSINTR_RTC_ALARM)
        alarmEnabled = !disable;
}

DWORD OEMGetTickCount(void)
{
    return g_pNKGlobal->dwCurMSec;
}

void OEMIdle(DWORD idleParameter)
{
    UNREFERENCED_PARAMETER(idleParameter);
    CtrDrainWrites();
    CtrWaitForInterrupt();
}

void OEMPowerOff(void)
{
    OEMIdle(0);
}

BOOL OEMGetExtensionDRAM(LPDWORD start, LPDWORD length)
{
    if (start != NULL)
        *start = 0;
    if (length != NULL)
        *length = 0;
    return FALSE;
}

static unsigned IsLeapYear(unsigned year)
{
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

static unsigned DaysInMonth(unsigned year, unsigned month)
{
    static const BYTE lengths[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

    return lengths[month - 1] + (month == 2 ? IsLeapYear(year) : 0);
}

static DWORD DaysBeforeYear(unsigned year)
{
    unsigned preceding;

    preceding = year - 1;
    return (DWORD)(year - RTC_FIRST_YEAR) * 365 +
           preceding / 4 - preceding / 100 + preceding / 400 - 388;
}

static BOOL ConvertTime(const SYSTEMTIME *value, DWORD *day, DWORD *ms)
{
    unsigned month;

    if (value == NULL || value->wYear < RTC_FIRST_YEAR || value->wYear > RTC_LAST_YEAR ||
        value->wMonth < 1 || value->wMonth > 12 ||
        value->wDay < 1 || value->wDay > DaysInMonth(value->wYear, value->wMonth) ||
        value->wHour >= 24 || value->wMinute >= 60 ||
        value->wSecond >= 60 || value->wMilliseconds >= MS_PER_SECOND)
        return FALSE;

    *day = DaysBeforeYear(value->wYear) + value->wDay - 1;
    for (month = 1; month < value->wMonth; ++month)
        *day += DaysInMonth(value->wYear, month);
    *ms = value->wHour * MS_PER_HOUR + value->wMinute * MS_PER_MINUTE +
          value->wSecond * MS_PER_SECOND + value->wMilliseconds;
    return TRUE;
}

BOOL OEMGetRealTime(LPSYSTEMTIME value)
{
    DWORD day;
    DWORD ms;
    unsigned year;
    unsigned month;
    unsigned span;
    BOOL wasEnabled;

    if (value == NULL)
        return FALSE;

    wasEnabled = INTERRUPTS_ENABLE(FALSE);
    day = rtcDay;
    ms = rtcMillisecond;
    INTERRUPTS_ENABLE(wasEnabled);

    if (day >= DaysBeforeYear(RTC_LAST_YEAR + 1))
        return FALSE;
    value->wDayOfWeek = (WORD)((day + 1) % 7);
    year = RTC_FIRST_YEAR + (unsigned)(day / DAYS_PER_400_YEARS) * 400;
    day %= DAYS_PER_400_YEARS;
    while ((span = 365 + IsLeapYear(year)) <= day) {
        day -= span;
        ++year;
    }

    month = 1;
    while ((span = DaysInMonth(year, month)) <= day) {
        day -= span;
        ++month;
    }
    value->wYear = (WORD)year;
    value->wMonth = (WORD)month;
    value->wDay = (WORD)(day + 1);
    value->wHour = (WORD)(ms / MS_PER_HOUR);
    value->wMinute = (WORD)((ms / MS_PER_MINUTE) % 60);
    value->wSecond = (WORD)((ms / MS_PER_SECOND) % 60);
    value->wMilliseconds = (WORD)(ms % MS_PER_SECOND);
    return TRUE;
}

BOOL OEMSetRealTime(LPSYSTEMTIME value)
{
    DWORD day;
    DWORD ms;
    BOOL wasEnabled;

    if (!ConvertTime(value, &day, &ms))
        return FALSE;
    wasEnabled = INTERRUPTS_ENABLE(FALSE);
    rtcDay = day;
    rtcMillisecond = ms;
    INTERRUPTS_ENABLE(wasEnabled);
    return TRUE;
}

BOOL OEMSetAlarmTime(LPSYSTEMTIME value)
{
    DWORD day;
    DWORD ms;
    BOOL wasEnabled;

    if (!ConvertTime(value, &day, &ms))
        return FALSE;
    wasEnabled = INTERRUPTS_ENABLE(FALSE);
    alarmDay = day;
    alarmMillisecond = ms;
    alarmArmed = TRUE;
    INTERRUPTS_ENABLE(wasEnabled);
    return TRUE;
}

BOOL OEMIoControl(DWORD code, VOID *input, DWORD inputSize, VOID *output,
                  DWORD outputSize, DWORD *written)
{
    UNREFERENCED_PARAMETER(input);
    UNREFERENCED_PARAMETER(inputSize);
    if (written != NULL)
        *written = 0;

    switch (code) {
    case IOCTL_HAL_INITREGISTRY:
        return TRUE;
    case IOCTL_HAL_POSTINIT:
        CtrConsoleMark(2);
        OEMWriteDebugString(L"CTR: HAL post-init reached\r\n");
#ifndef CTR_HEADLESS
        INTERRUPTS_ENABLE(FALSE);
        for (;;)
            CtrWaitForInterrupt();
#endif
        return TRUE;
    case IOCTL_HAL_GET_POWER_DISPOSITION:
        if (written != NULL)
            *written = sizeof(POWER_DISPOSITION);
        if (output == NULL || outputSize < sizeof(POWER_DISPOSITION)) {
            g_pNKGlobal->pfnSetLastError(ERROR_INSUFFICIENT_BUFFER);
            return FALSE;
        }
        *(POWER_DISPOSITION *)output = POWER_DISPOSITION_ALWAYS_ON_IDLE_ONLY;
        return TRUE;
    default:
        g_pNKGlobal->pfnSetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
}
