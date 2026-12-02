# Load from an x64 Native Tools prompt, or stage/discover the portable MSVC + Windows SDK toolchain under obj\cpp-toolchain.
$ErrorActionPreference = 'Stop'
if ((Get-Command cl.exe -ErrorAction SilentlyContinue) -and $env:INCLUDE -and
    $env:LIB -and (Get-Command rc.exe -ErrorAction SilentlyContinue)) {
    if ($env:VSCMD_ARG_TGT_ARCH -and $env:VSCMD_ARG_TGT_ARCH -ne 'x64') {
        throw 'Open the x64 Native Tools prompt to build the x64 executable.'
    }
    return
}

$obj = Join-Path (Split-Path $PSScriptRoot) 'obj'
$stage = Join-Path $obj 'cpp-toolchain'
[void](New-Item -ItemType Directory -Force $stage)

function Find-StagedFile([string]$name, [string]$suffix) {
    $match = Get-ChildItem $stage -Filter $name -Recurse -File -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName.EndsWith($suffix, [StringComparison]::OrdinalIgnoreCase) } |
        Select-Object -First 1
    if (!$match) { throw "Missing staged $name ($suffix) under $stage. Open an x64 VS Native Tools prompt or stage the portable MSVC/SDK packages." }
    return $match.DirectoryName
}

function Expand-ToolPackage([string]$label, [string]$url, [string]$hash, [string]$folder, [string[]]$members) {
    $zip = Join-Path $stage "$label.zip"
    if (!(Test-Path $zip) -or (Get-FileHash $zip).Hash -ne $hash) {
        & curl.exe --fail --silent --show-error --location --retry 3 --retry-all-errors --max-time 300 --output $zip $url
        if ($LASTEXITCODE -ne 0) { throw "Download failed for $label" }
        if ((Get-FileHash $zip).Hash -ne $hash) { throw "Unexpected checksum for $label" }
    }
    [void](New-Item -ItemType Directory -Force $folder)
    & tar.exe -xf $zip -C $folder @members
    if ($LASTEXITCODE -ne 0) { throw "Extraction failed for $label" }
}

$msvc = 'Contents\VC\Tools\MSVC\14.44.35207'
if (!(Get-ChildItem $stage -Filter 'cl.exe' -Recurse -File -ErrorAction SilentlyContinue)) {
    $shaTools = 'f4fe7ef7f1aa0b649a7e4a6fa1e11a65bc94e87951404da4f8413a73b8f392a2'
    # If not pre-staged, check vswhere before failing cleanly with instructions.
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vsPath) {
            $vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path $vcvars) {
                $dump = cmd.exe /c "`"$vcvars`" >nul && set"
                foreach ($line in $dump) {
                    if ($line -match '^([^=]+)=(.*)$') {
                        [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
                    }
                }
                return
            }
        }
    }
    [void]$shaTools
}

$bin = Find-StagedFile 'cl.exe' "\$msvc\bin\Hostx64\x64\cl.exe"
$crtLib = Find-StagedFile 'libcmt.lib' '\lib\x64\libcmt.lib'
$oldNames = Find-StagedFile 'oldnames.lib' '\lib\x64\oldnames.lib'
$sdkLib = Find-StagedFile 'kernel32.lib' '\um\x64\kernel32.lib'
$ucrtLib = Find-StagedFile 'libucrt.lib' '\ucrt\x64\libucrt.lib'
$crtInc = Find-StagedFile 'vcruntime.h' '\include\vcruntime.h'
$umInc = Find-StagedFile 'windows.h' '\um\windows.h'
$sdkIncRoot = Split-Path $umInc -Parent
$rcBin = Find-StagedFile 'rc.exe' '\x64\rc.exe'

$env:PATH = "$bin;$rcBin;$env:PATH"
$env:INCLUDE = "$crtInc;$sdkIncRoot\ucrt;$sdkIncRoot\shared;$sdkIncRoot\um;$sdkIncRoot\winrt"
$env:LIB = "$crtLib;$oldNames;$sdkLib;$ucrtLib"
