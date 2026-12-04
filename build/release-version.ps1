param([string]$Executable)
$ErrorActionPreference = 'Stop'
$header = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot '../src/core/version.h')
$number = '(0|[1-9][0-9]*)'
$pattern = "(?m)^#define PX_RELEASE_VERSION\(format\)[ \t]+format\($number,\s*$number,\s*$number\)[ \t]*\r?$"
if ($header -notmatch $pattern) { throw 'Cannot read PX_RELEASE_VERSION from src/core/version.h' }
$version = "$($Matches[1]).$($Matches[2]).$($Matches[3])"
if ($Executable) {
    $actual = (Get-Item -LiteralPath $Executable).VersionInfo.ProductVersion
    if ($actual -cne $version) { throw "$Executable ProductVersion '$actual' does not match '$version'" }
}
$version
