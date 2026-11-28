; SPDX-FileCopyrightText: 2026 syunnPC
; SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

        AREA    |.astart|, CODE, READONLY
        CODE32
        EXPORT  StartUp
        EXPORT  g_oalAddressTable
        EXPORT  CtrDrainWrites
        EXPORT  CtrConsoleDisableIrq
        EXPORT  CtrConsoleRestoreIrq
        EXPORT  CtrWaitForInterrupt
        EXPORT  CtrEnableVfpAccess
        IMPORT  KernelStart
        EXPORT  g_ctrLowerPhysical

StartUp
        DCD     0xEA000003
        DCB     "CTR3DS WEC7 BSP!"
        B       Initialize
        NOP
Initialize
        ADR     r2, g_ctrLowerPhysical
        STMIA   r2, {r0-r1}
        MOV     r8, r1
        BL      PaintOrange
        MOV     r0, r8
        BL      PaintOrange

        IF :DEF:CTR_EXTENDED_DISPLAY
        LDR     r1, =0x1FFEF220
        MOV     r0, #0
        STR     r0, [r1]
        STR     r0, [r1, #4]
        STR     r0, [r1, #8]
        ENDIF

        MOV     r1, #0
        MCR     p15, 0, r1, c7, c10, 4
        MCR     p15, 0, r1, c2, c0, 2
        MRC     p15, 0, r2, c1, c0, 0
        BIC     r2, r2, #0x10000000
        MCR     p15, 0, r2, c1, c0, 0
        MCR     p15, 0, r1, c7, c5, 4
        ADR     r0, g_oalAddressTable
        MOV     r11, r0
        B       KernelStart

PaintOrange
        CMP     r0, #0
        BXEQ    lr
        MOV     r1, #0
        MOV     r2, #128
        MOV     r3, #255
        LDR     r12, =76800
PaintPixel
        STRB    r1, [r0], #1
        STRB    r2, [r0], #1
        STRB    r3, [r0], #1
        SUBS    r12, r12, #1
        BNE     PaintPixel
        BX      lr

CtrConsoleDisableIrq
        MRS     r0, CPSR
        ORR     r1, r0, #0x80
        MSR     CPSR_c, r1
        AND     r0, r0, #0x80
        BX      lr

CtrConsoleRestoreIrq
        MRS     r1, CPSR
        BIC     r1, r1, #0x80
        AND     r0, r0, #0x80
        ORR     r1, r1, r0
        MSR     CPSR_c, r1
        BX      lr

CtrDrainWrites
        MOV     r0, #0
        MCR     p15, 0, r0, c7, c10, 4
        BX      lr

CtrWaitForInterrupt
        MOV     r0, #0
        MCR     p15, 0, r0, c7, c0, 4
        BX      lr

CtrEnableVfpAccess
        MRC     p15, 0, r0, c1, c0, 2
        ORR     r0, r0, #0x00F00000
        MCR     p15, 0, r0, c1, c0, 2
        MOV     r0, #0
        MCR     p15, 0, r0, c7, c5, 4
        BX      lr

g_oalAddressTable
        DCD     0x80000000, 0x21400000, 100
        DCD     0x9F000000, 0x18000000, 6
        DCD     0x9E000000, 0x17E00000, 1
        IF :DEF:CTR_EXTENDED_DISPLAY
        DCD     0x9D000000, 0x1FF00000, 1
        ENDIF
        DCD     0, 0, 0
g_ctrLowerPhysical
        DCD     0, 0
        LTORG
        END
