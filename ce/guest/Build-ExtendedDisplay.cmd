@echo off
rem SPDX-FileCopyrightText: 2026 syunnPC
rem SPDX-License-Identifier: LicenseRef-WEC7-for-3DS
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Build-Image.ps1" -ExtendedDisplay %*
exit /b %ERRORLEVEL%
