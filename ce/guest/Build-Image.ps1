# SPDX-FileCopyrightText: 2026 syunnPC
# SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

[CmdletBinding()]
param(
    [string]$OutputDir = ($env:SystemDrive + '\CTR\out'),
    [string]$ReleaseDir = $env:_FLATRELEASEDIR,
    [string]$WinceRoot = $env:_WINCEROOT,
    [string]$CesysgenRoot = $env:_CESYSGENROOT,
    [switch]$LinkOnly,
    [switch]$Headless,
    [switch]$Gui,
    [switch]$Shell,
    [switch]$ExtendedDisplay
)

Set-StrictMode -Version 2
$ErrorActionPreference = 'Stop'
$sourceDir = Split-Path -Parent $MyInvocation.MyCommand.Path

function Find-Path([string]$path, [string]$description) {
    if (-not $path -or -not (Test-Path -LiteralPath $path)) {
        throw "$description was not found at '$path'."
    }
    (Resolve-Path -LiteralPath $path).ProviderPath
}

function Invoke-BuildTool([string]$tool, [string[]]$toolArguments) {
    & $tool @toolArguments
    if ($LASTEXITCODE -ne 0) {
        throw "$(Split-Path -Leaf $tool) failed with exit code $LASTEXITCODE."
    }
}

function Write-FontHeader([string]$fontPath) {
    $fontPath = Find-Path $fontPath 'Console font'
    $bytes = [IO.File]::ReadAllBytes($fontPath)
    if ($bytes.Length -ne 665) {
        throw "Expected 665 bytes in '$fontPath', found $($bytes.Length)."
    }

    $lines = New-Object 'System.Collections.Generic.List[string]'
    $lines.Add('/* SPDX-FileCopyrightText: 2026 syunnPC */')
    $lines.Add('/* SPDX-License-Identifier: MIT */')
    $lines.Add('static const unsigned char ConsoleFontRows[95][7] = {')
    for ($glyph = 0; $glyph -lt 95; $glyph++) {
        $row = @()
        for ($scan = 0; $scan -lt 7; $scan++) {
            $row += '0x{0:X2}' -f $bytes[$glyph * 7 + $scan]
        }
        $lines.Add(('    { ' + ($row -join ', ') + ' },'))
    }
    $lines.Add('};')
    [IO.File]::WriteAllLines((Join-Path $runDir 'ConsoleFontData.h'), $lines.ToArray(), [Text.Encoding]::ASCII)
}

function Get-StockOalLibraries([string]$logPath) {
    $found = $false
    $libraries = @()
    foreach ($line in [IO.File]::ReadAllLines($logPath)) {
        if ($line -match '(?:\[|:)PROGC\s*\]\s+Linking\b') {
            if ($found) {
                break
            }
            $found = $line -match '[\\/]oal\.exe(?:["\s]|$)'
        } elseif ($found -and $line -match '(?:\[|:)INFO\s*\]') {
            foreach ($match in [regex]::Matches($line, '(?i)(?:[A-Z]:\\|\\\\)[^"\r\n]*?\.lib(?=["\s]|$)')) {
                $library = $match.Value.Trim()
                if ($library -match '(?i)[\\/]cesysgen[\\/](?<relative>.+)$') {
                    $library = Join-Path $CesysgenRoot $Matches['relative']
                }
                $libraries += Find-Path $library 'Stock OAL library'
            }
        }
    }
    if (-not $found -or $libraries.Count -eq 0) {
        throw "No stock oal.exe library list was found in '$logPath'."
    }
    $libraries
}

function Compile-Source([string]$file, [string[]]$extraFlags = @()) {
    $inputPath = Find-Path (Join-Path $sourceDir $file) 'Guest source'
    $objectPath = Join-Path $runDir ([IO.Path]::GetFileNameWithoutExtension($file) + '.obj')
    Invoke-BuildTool $compiler ($compilerFlags + $extraFlags + @(('/Fo' + $objectPath), $inputPath))
}

function Find-SdkLibrary([string]$name) {
    foreach ($directory in @($sdkLibDir, $oakLibDir, $commonLibDir)) {
        $candidate = Join-Path $directory $name
        if (Test-Path -LiteralPath $candidate) {
            return $candidate
        }
    }
    throw "The ARMV6 library '$name' was not found in the SDK or CESYSGEN directories."
}

function Find-CoreLibrary([string]$name) {
    $candidate = Join-Path $commonLibDir $name
    if (Test-Path -LiteralPath $candidate) {
        return $candidate
    }
    Find-Path (Join-Path $oakLibDir $name) 'ARMV6 core library'
}

function Invoke-Link([string[]]$flags) {
    Invoke-BuildTool $linker ($imageLinkFlags + $flags)
}

function Build-GuestApp([string]$stem, [string[]]$extraFlags = @()) {
    Compile-Source ($stem + '.c') $extraFlags
    Invoke-Link @("/entry:$($stem)Start", "/out:$stem.exe", "/savebaserelocations:$stem.rel", "$stem.obj", $coredll)
}

function Build-Gwes {
    $sourceLists = @{}
    $previousList = ''
    foreach ($line in [IO.File]::ReadAllLines($stockLog)) {
        if ($line -match '^\s*SOURCELIBS:\s*(.*)$') {
            $previousList = $Matches[1]
        } elseif ($line -match '(?i)BUILD_MARKER:LINK_STATIC_LIBRARY_START.*[\\/]gwe([124])\.lib(?:\s|$)') {
            $group = [int]$Matches[1]
            if ($previousList -and -not $sourceLists.ContainsKey($group)) {
                $sourceLists[$group] = $previousList
            }
        }
    }
    foreach ($group in @(1, 2, 4)) {
        if (-not $sourceLists.ContainsKey($group)) {
            throw "Missing the stock gwe$group.lib source list in '$stockLog'."
        }
        $names = @()
        foreach ($item in [regex]::Matches($sourceLists[$group], '(?i)[\\/]([^\\/" \t]+\.lib)\b')) {
            $name = $item.Groups[1].Value
            if ($group -eq 4 -and $name -ieq 'gwescomposition_core.lib') {
                $name = 'gwesnocomposition_winmgr.lib'
            }
            $names += $name
            if ($group -eq 1 -and $name -ieq 'GwePerf.lib') {
                $names += @('gwesnocomposition_base.lib', 'gwesnocomposition_winmgr.lib')
            }
        }
        if ($group -eq 2) {
            $names += 'gwesnocomposition_gdi.lib'
        }
        $inputs = @(foreach ($name in $names) { Find-Path (Join-Path $commonLibDir $name) 'GWES component library' })
        Invoke-BuildTool $linker (@('/lib', '/nodefaultlib', '/machine:thumb', "/out:gwe$group.lib") + $inputs)
    }

    $libmerge = Find-Path (Join-Path $hostTools 'libmerge.exe') 'GWES library merger'
    $gwe3 = Find-Path (Join-Path $oakLibDir 'gwe3.lib') 'Stock gwe3.lib'
    $ceosutil = Find-SdkLibrary 'ceosutil.lib'
    $batch = @('/batch gwe1.lib', '/batch gwe2.lib', ('/batch "' + $gwe3 + '"'),
        '/batch gwe4.lib', ('"' + $ceosutil + '"'))
    [IO.File]::WriteAllLines((Join-Path $runDir 'gwes-merge.rsp'), $batch, [Text.Encoding]::ASCII)
    Invoke-BuildTool $libmerge @('/out:gwes_lib.lib', '/machine:thumb', '@gwes-merge.rsp')

    $touchPerf = Find-Path (Join-Path $commonLibDir 'TouchPerf.lib') 'Touch performance library'
    $touchUtil = Find-Path (Join-Path $commonLibDir 'TouchUtil.lib') 'Touch utility library'
    $gwesResource = Find-Path (Join-Path $CesysgenRoot 'oak\target\ARMV6\retail\0409\gwes.res') 'GWES resource'
    $gwesExports = Find-Path (Join-Path $oakLibDir 'gwes.exp') 'GWES exports'
    Invoke-Link @('/entry:_DllMainCRTStartup', '/include:DllMain', '/force:multiple', '/dll', '/profile',
        '/base:0x10000000', '/savebaserelocations:gwes.rel', '/out:gwes.dll', $coredll, 'gwes_lib.lib', $touchPerf, $touchUtil,
        (Find-SdkLibrary 'gwestubs.lib'), $gwesResource, (Find-CoreLibrary 'corelib0.lib'),
        (Find-CoreLibrary 'corelib1.lib'), $gwesExports)
}

function Build-Registry {
    $inputRegistry = Find-Path (Join-Path $ReleaseDir 'reginit.ini') 'Stock registry input'
    $encoding = [Text.Encoding]::GetEncoding(1252)
    $result = New-Object 'System.Collections.Generic.List[string]'
    $discard = $false
    $key = ''
    foreach ($line in [IO.File]::ReadAllLines($inputRegistry, $encoding)) {
        if ($line -match '^\s*\[(?<key>[^]]+)\]') {
            $key = $Matches['key']
            $discard = $key -match '^HKEY_LOCAL_MACHINE\\(?:Init$|Drivers\\(?:Resources|PCI|USB)(?:\\|$)|System\\(?:GDI\\(?:Drivers|Rotation|DisplayCandidates)|Gwe\\Compositor)(?:\\|$)|System\\StorageManager\\(?:AutoLoad\\(?!ObjectStore(?:\\|$))[^\\]+|Profiles\\MSFlash)(?:\\|$))'
            if ($key -match '^HKEY_LOCAL_MACHINE\\Drivers\\BuiltIn\\') {
                $discard = -not ($Shell -and $key -match '^HKEY_LOCAL_MACHINE\\Drivers\\BuiltIn\\ALPCD(?:\\|$)')
            }
            if ($key -match '^HKEY_LOCAL_MACHINE\\Services\\') {
                $discard = -not ($Shell -and $key -match '^HKEY_LOCAL_MACHINE\\Services\\(?:LPCD|DCOMSSD|LASSD)(?:\\|$)')
            }
            if ($Headless -and $key -match '^HKEY_LOCAL_MACHINE\\System\\(?:GDI|GWE)(?:\\|$)') {
                $discard = $true
            }
        }
        if ($discard -and $line -notmatch '^\s*(?:;|$)') {
            continue
        }
        if ($key -ieq 'HKEY_LOCAL_MACHINE\System\ObjectStore' -and $line -match '^\s*"DefaultDBVol"=') {
            continue
        }
        if ($key -ieq 'HKEY_LOCAL_MACHINE\init\BootVars' -and $line -match '^\s*"Flags"\s*=') {
            $result.Add('   "Flags"=dword:1')
            continue
        }
        $result.Add($line)
    }

    $result.AddRange([string[]]@('', '[HKEY_LOCAL_MACHINE\init]', '"Launch10"="shell.exe"'))
    if ($Gui) {
        $result.AddRange([string[]]@('"Launch20"="device.dll"', '"Depend20"=hex:0a,00',
            '"Launch30"="gwes.dll"', '"Depend30"=hex:14,00'))
        if ($Shell) {
            $result.AddRange([string[]]@('"Launch50"="explorer.exe"', '"Depend50"=hex:14,00,1e,00',
                '"Launch60"="servicesStart.exe"', '"Depend60"=hex:14,00'))
        } else {
            $result.AddRange([string[]]@('"Launch100"="CtrGuiProof.exe"', '"Depend100"=hex:1e,00'))
        }
        if ($ExtendedDisplay) {
            $result.AddRange([string[]]@('"Launch101"="CtrKeyboard.exe"', '"Depend101"=hex:32,00'))
        }

        $height = 'f0'
        if ($ExtendedDisplay) {
            $height = '1e0'
        }
        $result.AddRange([string[]]@('', '[HKEY_LOCAL_MACHINE\System\GDI\Drivers]',
            '"Display"="ctr_display.dll"', '"colorDepth"=dword:10', '"ScreenWidth"=dword:190',
            ('"ScreenHeight"=dword:' + $height), '"AlphaBit"=dword:0', '',
            '[HKEY_LOCAL_MACHINE\System\GDI\Rotation]', '"ANGLE"=dword:0', '',
            '[HKEY_LOCAL_MACHINE\Drivers\BuiltIn\CtrPointer]', '"Dll"="CtrPointer.dll"',
            '"Flags"=dword:8', '"Order"=dword:32'))
    } else {
        $result.Add('"Launch100"="CtrUserProof.exe"')
    }

    $registryPath = Join-Path $runDir 'reginit.ini'
    [IO.File]::WriteAllLines($registryPath, $result.ToArray(), $encoding)
    $regcomp = Find-Path (Join-Path $hostTools 'regcomp.exe') 'Registry compiler'
    Invoke-BuildTool $regcomp @($registryPath, $runDir)
    foreach ($hive in @('boot.hv', 'default.hv', 'user.hv')) {
        [void](Find-Path (Join-Path $runDir $hive) 'Compiled registry hive')
    }
}

function Write-ShellShortcut {
    $inputObjects = Find-Path (Join-Path $ReleaseDir 'initobj.dat') 'Stock object store input'
    $lines = [IO.File]::ReadAllLines($inputObjects, [Text.Encoding]::Unicode)
    $lines += @('', 'Directory("\Windows\Desktop"):-File("CTR GUI Proof.lnk", "\Windows\CtrGuiProof.lnk")',
        'Directory("\Windows\Programs"):-File("CTR GUI Proof.lnk", "\Windows\CtrGuiProof.lnk")')
    [IO.File]::WriteAllLines((Join-Path $runDir 'initobj.dat'), $lines, [Text.Encoding]::Unicode)

    $target = '\Windows\CtrGuiProof.exe'
    [IO.File]::WriteAllText((Join-Path $runDir 'CtrGuiProof.lnk'), ($target.Length.ToString() + '#' + $target), [Text.Encoding]::ASCII)
}

function Format-BibPath([string]$path) {
    if ($path -match '\s') {
        return '"' + $path + '"'
    }
    $path
}

function Write-GuestBib([string]$stockBib, [string[]]$guestModules) {
    $result = New-Object 'System.Collections.Generic.List[string]'
    $replacedKernel = $false
    $replacedRam = $false
    $filesHeader = $false
    $localFiles = @()
    if ($Headless -or $Gui) {
        $localFiles += @('boot.hv', 'default.hv', 'user.hv')
    }
    if ($replaceGwes) {
        $localFiles += 'gwes.dll'
    }
    if ($Shell) {
        $localFiles += 'initobj.dat'
    }
    foreach ($stockLine in [IO.File]::ReadAllLines($stockBib)) {
        $line = $stockLine
        if ($line -match '^\s*(?:kitl\.dll|nk\.exe:fOalMpEnable)\s') {
            continue
        }
        if (($Gui -or $Headless) -and $line -match '^\s*(?:ne1\S*\.dll|pcibus\.dll|ohci2\.dll|ehci\.dll|compositor\.exe|gdicompositor\.dll|gles2compositor\.dll)\s') {
            continue
        }
        if ($line -match '^\s*FILES\s*(?:;.*)?$') {
            foreach ($module in $guestModules) {
                $result.Add($module)
            }
            $filesHeader = $true
            $result.Add($line)
            if ($Shell) {
                $result.Add(('    CtrGuiProof.lnk    {0}    NK  SH' -f (Format-BibPath (Join-Path $runDir 'CtrGuiProof.lnk'))))
            }
            continue
        }
        if ($line -match '^(?<before>\s*(?<file>[^;\s]+)\s+)(?<path>"[^"]+"|.+?)(?<after>\s+NK(?:\s|$).*)$') {
            $file = $Matches['file']
            $before = $Matches['before']
            $after = $Matches['after']
            $path = $Matches['path'].Trim().Trim('"')
            if ($file -ieq 'nk.exe' -and $path -match '(?:^|[\\/])oal\.exe$') {
                $path = Join-Path $runDir 'oal.exe'
                $replacedKernel = $true
            } elseif ($localFiles -contains $file) {
                $path = Join-Path $runDir $file
            } elseif ($path -match '(?i)(?:^|[\\/])RelDir[\\/][^\\/]+[\\/](?<relative>.+)$') {
                $path = Join-Path $ReleaseDir $Matches['relative']
            } elseif ($path -match '(?i)^.*?[\\/](?<relative>public[\\/]common[\\/]oak[\\/].+)$') {
                $path = Join-Path $WinceRoot $Matches['relative']
            } else {
                $path = $path.Replace('$(_FLATRELEASEDIR)', $ReleaseDir).Replace('%_FLATRELEASEDIR%', $ReleaseDir)
            }
            $line = $before + (Format-BibPath $path) + $after
        }
        if ($line -match '(?i)^(?<prefix>\s*\S+\s+(?:0x)?83100000\s+)(?<hex>0x)?08f00000(?<suffix>\s+RAM\b.*)$') {
            $line = $Matches['prefix'] + $Matches['hex'] + '03300000' + $Matches['suffix']
            $replacedRam = $true
        }
        $result.Add($line)
    }
    if (-not $replacedKernel -or -not $replacedRam -or ($guestModules.Count -gt 0 -and -not $filesHeader)) {
        throw "The stock BIB '$stockBib' does not contain the expected kernel, RAM, and module layout."
    }
    [IO.File]::WriteAllLines((Join-Path $runDir 'ce.bib'), $result.ToArray(), [Text.Encoding]::ASCII)
}

if ($ExtendedDisplay) {
    $Shell = $true
}
if ($Shell) {
    $Gui = $true
}
if ($Headless -and $Gui) {
    throw 'Headless cannot be combined with Gui, Shell, or ExtendedDisplay.'
}

if (-not $WinceRoot) {
    $WinceRoot = $env:SystemDrive + '\WINCE700'
}
$WinceRoot = Find-Path $WinceRoot 'Windows CE installation'
if (-not $ReleaseDir) {
    $design = Join-Path $WinceRoot 'OSDesigns\WinCE7ForCtr'
    $releases = @()
    if ([IO.Directory]::Exists($design)) {
        $releases = @(foreach ($bibPath in [IO.Directory]::GetFiles($design, 'ce.bib', [IO.SearchOption]::AllDirectories)) {
            $directory = [IO.Path]::GetDirectoryName($bibPath)
            if ($directory -match '[\\/]RelDir[\\/]NE1TB_ARMV6_Release$' -and [IO.File]::Exists((Join-Path $directory 'build.log'))) {
                $directory
            }
        })
    }
    if ($releases.Count -ne 1) {
        throw "Found $($releases.Count) built NE1TB_ARMV6_Release directories under '$design'. Supply -ReleaseDir."
    }
    $ReleaseDir = $releases[0]
}
$ReleaseDir = Find-Path $ReleaseDir 'Platform Builder flat release directory'
$stockLog = Find-Path (Join-Path $ReleaseDir 'build.log') 'Stock build log'
if (-not $CesysgenRoot) {
    foreach ($line in [IO.File]::ReadAllLines($stockLog)) {
        if ($line -match '(?i)(?:\[|:)PROGC\s*\]\s+Linking\s+"?(?<path>.*[\\/]cesysgen)[\\/].*[\\/]oal\.exe(?:["\s]|$)') {
            $CesysgenRoot = $Matches['path']
            $relativeMatch = [regex]::Match($CesysgenRoot, '(?i)[\\/]OSDesigns[\\/](.+)$')
            if ($relativeMatch.Success) {
                $CesysgenRoot = Join-Path (Join-Path $WinceRoot 'OSDesigns') $relativeMatch.Groups[1].Value
            }
            break
        }
    }
}
$CesysgenRoot = Find-Path $CesysgenRoot 'Platform Builder CESYSGEN directory'

$sdkRoot = Join-Path $WinceRoot 'sdk'
$sdkHostTools = Join-Path $sdkRoot 'bin\i386'
$hostTools = Join-Path $WinceRoot 'public\common\oak\bin\i386'
$toolDir = Join-Path $sdkHostTools 'arm'
$assembler = Find-Path (Join-Path $toolDir 'armasm.exe') 'ARM assembler'
$compiler = Find-Path (Join-Path $toolDir 'cl.exe') 'ARM compiler'
$linker = Find-Path (Join-Path $toolDir 'link.exe') 'ARM linker'
$sdkLibDir = Join-Path $CesysgenRoot 'sdk\lib\ARMV6\retail'
$oakLibDir = Join-Path $CesysgenRoot 'oak\lib\ARMV6\retail'
$commonLibDir = Join-Path $WinceRoot 'public\common\oak\lib\ARMV6\retail'
$oalLibraries = @(Get-StockOalLibraries $stockLog)

$runName = 'build-{0}-{1}' -f (Get-Date -Format 'yyyyMMdd-HHmmss'), [Guid]::NewGuid().ToString('N').Substring(0, 8)
$runDir = (New-Item -ItemType Directory -Force -Path (Join-Path $OutputDir $runName)).FullName
Write-Host "Building into $runDir"

$compilerFlags = @('/nologo', '/c', '/QRarch6', '/O2', '/GS-', '/Zl',
    '/D_ARM_', '/DARM', '/DARMV6', '/DUNDER_CE=700', '/D_WIN32_WCE=0x700', '/DUNICODE', '/D_UNICODE')
foreach ($includePath in @('public\common\sdk\inc', 'public\common\oak\inc', 'public\common\ddk\inc', 'sdk\inc')) {
    $compilerFlags += '/I' + (Join-Path $WinceRoot $includePath)
}
$compilerFlags += '/I' + $runDir
if ($Headless -or $Gui) {
    $compilerFlags += '/DCTR_HEADLESS'
}
if ($ExtendedDisplay) {
    $compilerFlags += '/DCTR_EXTENDED_DISPLAY'
}
$imageLinkFlags = @('/nologo', '/machine:thumb', '/nodefaultlib', '/largeaddressaware',
    '/filealign:0x1000', '/subsystem:windowsce,7.00', '/fixed:no', '/incremental:no', '/opt:ref')

$oldFlatRelease = $env:_FLATRELEASEDIR
$oldPath = $env:PATH
$env:PATH = $toolDir + ';' + $sdkHostTools + ';' + $hostTools + ';' + $oldPath
Push-Location -LiteralPath $runDir
try {
    Write-FontHeader (Join-Path $sourceDir '..\..\fonts\ConsoleFont.bin')
    $asmFlags = @('-arch', '6', '-cr')
    if ($ExtendedDisplay) {
        $asmFlags += @('-pd', 'CTR_EXTENDED_DISPLAY SETL {TRUE}')
    }
    $asmFlags += @((Find-Path (Join-Path $sourceDir 'CtrStartUp.s') 'Guest startup source'), 'CtrStartUp.obj')
    Invoke-BuildTool $assembler $asmFlags
    Compile-Source 'CtrOal.c' @('/QRimplicit-import-')
    Compile-Source 'CtrConsole.c' @('/QRimplicit-import-')
    $oalLinkFlags = @('/entry:StartUp', '/debug', '/savebaserelocations:oal.rel', '/base:0x00010000',
        '/merge:.astart=.text', '/merge:.rdata=.text', '/pdbaltpath:oal.pdb', '/out:oal.exe', '/map:oal.map',
        'CtrStartUp.obj', 'CtrOal.obj', 'CtrConsole.obj')
    Invoke-Link ($oalLinkFlags + $oalLibraries)

    $modules = @()
    $replaceGwes = $false
    if ($Gui -or -not $LinkOnly) {
        $stockBib = Find-Path (Join-Path $ReleaseDir 'ce.bib') 'Stock image BIB'
    }
    if ($Headless -or $Gui) {
        $coredll = Find-SdkLibrary 'coredll.lib'
    }
    if ($Headless) {
        Build-GuestApp 'CtrUserProof'
        $modules += ('    CtrUserProof.exe  {0}  NK  SH' -f (Format-BibPath (Join-Path $runDir 'CtrUserProof.exe')))
    }
    if ($Gui) {
        $ceddk = Find-SdkLibrary 'ceddk.lib'
        Compile-Source 'CtrPointer.c'
        Compile-Source 'CtrInputAdc.c'
        $pointerDef = Find-Path (Join-Path $sourceDir 'CtrPointer.def') 'Pointer exports'
        Invoke-Link @('/dll', '/entry:DllMain', '/out:CtrPointer.dll', '/savebaserelocations:CtrPointer.rel', "/def:$pointerDef",
            'CtrPointer.obj', 'CtrInputAdc.obj', $coredll, $ceddk)

        Compile-Source 'CtrDisplay.cpp' @('/GR-')
        $displayDef = Find-Path (Join-Path $sourceDir 'CtrDisplay.def') 'Display exports'
        Invoke-Link @('/dll', '/entry:_DllMainCRTStartup', '/include:DllMain', '/out:ctr_display.dll', '/savebaserelocations:ctr_display.rel',
            "/def:$displayDef", 'CtrDisplay.obj', (Find-SdkLibrary 'gpe.lib'), $coredll, $ceddk,
            (Find-CoreLibrary 'corelib0.lib'), (Find-CoreLibrary 'corelib1.lib'))
        $guiProofFlags = @()
        if ($Shell) {
            $guiProofFlags += '/DCTR_GUI_SHELL'
        }
        Build-GuestApp 'CtrGuiProof' $guiProofFlags
        $modules += @(
            ('    CtrPointer.dll   {0}  NK  SHK' -f (Format-BibPath (Join-Path $runDir 'CtrPointer.dll'))),
            ('    ctr_display.dll  {0}  NK  SHK' -f (Format-BibPath (Join-Path $runDir 'ctr_display.dll'))),
            ('    CtrGuiProof.exe  {0}  NK  SH' -f (Format-BibPath (Join-Path $runDir 'CtrGuiProof.exe')))
        )
        if ($ExtendedDisplay) {
            Build-GuestApp 'CtrKeyboard'
            $modules += ('    CtrKeyboard.exe  {0}  NK  SH' -f (Format-BibPath (Join-Path $runDir 'CtrKeyboard.exe')))
        }
        $replaceGwes = [regex]::IsMatch([IO.File]::ReadAllText($stockBib), '(?im)^[ \t]*compositor\.exe[ \t]')
        if ($replaceGwes) {
            Build-Gwes
        }
    }

    if (-not $LinkOnly) {
        $oalMap = Find-Path (Join-Path $runDir 'oal.map') 'OAL linker map'
        if (-not [regex]::IsMatch([IO.File]::ReadAllText($oalMap), '(?m)^[ \t]*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}[ \t]+pTOC[ \t]+[0-9a-fA-F]{8}[ \t]')) {
            throw "OAL linker map '$oalMap' is missing the public pTOC symbol required by ROMIMAGE."
        }
        $romimage = Find-Path (Join-Path $hostTools 'romimage.exe') 'ROM image builder'
        $bootConfig = Find-Path (Join-Path $sourceDir '..\..\EFI\BOOT\CTRBOOT.CFG') 'CTR boot configuration'
        if ($Headless -or $Gui) {
            Build-Registry
        }
        if ($Shell) {
            Write-ShellShortcut
        }
        Write-GuestBib $stockBib $modules
        $env:_FLATRELEASEDIR = $runDir
        Invoke-BuildTool $romimage @('ce.bib')
        $image = Find-Path (Join-Path $runDir 'NK.bin') 'Built Windows CE image'
        $outputConfig = Join-Path $runDir 'CTRBOOT.CFG'
        Copy-Item -LiteralPath $bootConfig -Destination $outputConfig
        Write-Host "Image available at $image"
        Write-Host "Boot configuration available at $outputConfig"
    }
} finally {
    Pop-Location
    $env:_FLATRELEASEDIR = $oldFlatRelease
    $env:PATH = $oldPath
}
