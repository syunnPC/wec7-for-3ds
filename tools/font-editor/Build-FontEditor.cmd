@echo off
rem SPDX-FileCopyrightText: 2026 syunnPC
rem SPDX-License-Identifier: LicenseRef-WEC7-for-3DS
setlocal
set "compiler=%WINDIR%\Microsoft.NET\Framework\v3.5\csc.exe"
if not exist "%compiler%" (
  echo .NET Framework 3.5 is required.
  exit /b 1
)
"%compiler%" /nologo /target:winexe /out:"%~dp0FontEditor.exe" /reference:System.Drawing.dll /reference:System.Windows.Forms.dll "%~dp0FontEditor.cs"
exit /b %errorlevel%
