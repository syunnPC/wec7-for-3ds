# wec7-for-3ds

<img width="25%" alt="WEC7 is running on new Nintendo 3DS XL" src="https://github.com/user-attachments/assets/e3e2dfa5-2e75-4091-8399-dbc2a90b1430" />

> [!NOTE]
> This project is using LLMs.

## Overview
This independent project provides board support code, drivers, and build scripts for running Windows Embedded Compact 7 on Nintendo 3DS family systems.  
Building an OS image requires a separately licensed installation of Windows Embedded Compact 7 and Platform Builder.

## Build & boot  requirements

### For Windows build
- Visual Studio 2008 (Professional) SP1
- Windows Embedded Compact 7
- Platform Builder

### UEFI firmware for 3DS
- [ctr-uefi](https://github.com/syunnPC/ctr-uefi)
- [ctrboot](https://github.com/syunnPC/ctrboot)

## How to boot
1. Setup ctr-uefi and ctrboot.
2. Copy `NK.bin`, and `CTRBOOT.CFG` to `\EFI\BOOT` on the SD card.
3. Boot from ctr-uefi.

## License

You must accept the [wec7-for-3ds Source License](LICENSE) before
exercising any permission it grants to use, copy, modify, or distribute
the source code it covers.

Before redistributing code covered by section 3 of that license, you
must require your distributors and external end users to agree to terms
that protect the covered code at least as much as the applicable
Microsoft Windows Embedded Compact 7 license agreement does.

The bitmap font is available under the [MIT License](Licenses/MIT-font.txt).
See [NOTICE](NOTICE) for third-party components and their license terms.

## Legal disclaimer
This project is not affiliated with, endorsed by, sponsored by, or supported by  
Microsoft Corporation or Nintendo Co., Ltd.  

Microsoft, Visual Studio, and Windows are trademarks of the Microsoft group of companies.


