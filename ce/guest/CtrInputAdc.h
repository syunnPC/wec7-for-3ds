// SPDX-FileCopyrightText: 2026 syunnPC
// SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

#ifndef CTR_INPUT_ADC_H
#define CTR_INPUT_ADC_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _CTR_INPUT_ADC_STATE {
    BOOL TouchPressed;
    WORD TouchX;
    WORD TouchY;
    WORD CircleX;
    WORD CircleY;
} CTR_INPUT_ADC_STATE;

BOOL CtrInputAdcInit(void);
BOOL CtrInputAdcRead(CTR_INPUT_ADC_STATE *state);
void CtrInputAdcDeinit(void);

#ifdef __cplusplus
}
#endif

#endif
