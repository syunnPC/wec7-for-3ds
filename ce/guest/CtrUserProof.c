// SPDX-FileCopyrightText: 2026 syunnPC
// SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

#include <windows.h>

void WINAPI CtrUserProofStart(void)
{
    OutputDebugString(L"CTR: user process reached\r\n");
    SignalStarted(100);
    ExitProcess(0);
}
