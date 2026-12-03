param([string]$OutDir, [string]$RenderPreviews)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$src = Join-Path $root 'src'
$objDir = Join-Path $root 'obj\cpp-release'
$dist = if ($OutDir) { $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir) }
        else { Join-Path $root 'dist' }
$previewDir = if ($RenderPreviews) { $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($RenderPreviews) }
[void](New-Item -ItemType Directory -Force $objDir,$dist)
. "$PSScriptRoot\toolchain.ps1"

$flags = @('/nologo','/std:c++20','/O1','/Oi','/Os','/Ob1','/GL','/Gy','/Gw','/MT','/EHsc','/GR-','/W4','/WX','/utf-8',
           '/Zc:throwingNew','/Zc:threadSafeInit-','/D_USE_STD_VECTOR_ALGORITHMS=0',
           '/DUNICODE','/D_UNICODE','/DNOMINMAX','/DWIN32_LEAN_AND_MEAN','/DNDEBUG',"/I$src","/I$root\tests","/I$root")
$link = @('/nologo','/MACHINE:X64','/LTCG','/OPT:REF','/OPT:ICF=10','/INCREMENTAL:NO','/WX',
          '/NODEFAULTLIB:libucrt.lib','ucrt.lib','kernel32.lib','bcrypt.lib','winhttp.lib','dwrite.lib','ole32.lib','uuid.lib',
          'd2d1.lib','d3d11.lib','dxgi.lib','dcomp.lib','windowscodecs.lib','dwmapi.lib','shell32.lib',
          'user32.lib','gdi32.lib','advapi32.lib')
$portable = @('core','io','physics')
$sources = @()
$shared = @()
$appObjects = @()
$testObjects = @()
foreach ($layer in ($portable + @('platform','ui','app','tests'))) {
    $dir = if ($layer -eq 'tests') { Join-Path $root 'tests' } else { Join-Path $src $layer }
    if (!(Test-Path -LiteralPath $dir)) { continue }
    foreach ($file in (Get-ChildItem -LiteralPath $dir -Filter '*.cpp' -File)) {
        # Compile each source independently. The trailing check catches transitive SDK includes as well.
        $name = "$layer-$($file.BaseName)"
        $unit = Join-Path $objDir "$name.cpp"
        $content = '#include "' + $file.FullName.Replace('\','/') + '"'
        if ($layer -in $portable) {
            $content += [Environment]::NewLine + '#include "core/portable_check.h"'
        }
        [IO.File]::WriteAllText($unit,$content)
        $sources += $unit
        if ($layer -eq 'tests') { $testObjects += "$name.obj" }
        elseif ($layer -eq 'app' -and $file.Name -eq 'main.cpp') { $appObjects += "$name.obj" }
        else { $shared += "$name.obj" }
    }
}

Push-Location $objDir
try {
    & cl.exe @flags /MP /c @sources
    if ($LASTEXITCODE) { throw "Compilation failed ($LASTEXITCODE)" }
    & rc.exe /nologo /i "$root\resources" /fo ParamEx.res "$root\resources\ParamEx.rc"
    if ($LASTEXITCODE) { throw "Resource compilation failed ($LASTEXITCODE)" }
    & link.exe @link /SUBSYSTEM:CONSOLE /OUT:ParamExTests.exe ParamEx.res @shared @testObjects
    if ($LASTEXITCODE) { throw "Test link failed ($LASTEXITCODE)" }
    & .\ParamExTests.exe
    if ($LASTEXITCODE) { throw "Tests failed ($LASTEXITCODE)" }
    if ($previewDir) {
        [void](New-Item -ItemType Directory -Force $previewDir)
        & .\ParamExTests.exe --render-previews $previewDir
        if ($LASTEXITCODE) { throw "Preview generation failed ($LASTEXITCODE)" }
    }
    $exe = Join-Path $objDir 'ParamEx.exe'
    & link.exe @link /SUBSYSTEM:WINDOWS /ENTRY:wmainCRTStartup "/OUT:$exe" ParamEx.res @shared @appObjects
    if ($LASTEXITCODE) { throw "Application link failed ($LASTEXITCODE)" }
    $bytes = (Get-Item -LiteralPath $exe).Length
    $imports = & link.exe /dump /nologo /dependents $exe
    if ($LASTEXITCODE) { throw 'Cannot verify PE dependencies' }
    $dlls = @($imports | ForEach-Object { if ($_ -match '^\s+([\w.-]+\.dll)\s*$') { $matches[1] } })
    if (!$dlls) { throw 'No PE imports found' }
    foreach ($dll in $dlls) {
        if ($dll -notmatch '^(api-ms-win-crt-[a-z0-9-]+|ucrtbase|kernel32|bcrypt|winhttp|dwrite|ole32|user32|gdi32|dwmapi|comdlg32|shell32|advapi32|d2d1|d3d11|dxgi|dcomp|windowscodecs)\.dll$') {
            throw "Unexpected import $dll"
        }
    }
    Write-Host "ParamEx.exe $bytes bytes. Imports: $($dlls -join ', ')"
    # A fresh path keeps the Explorer icon cache from supplying an earlier build's image.
    $shellProbe = Join-Path $objDir ("icon-check-" + [guid]::NewGuid() + ".exe")
    Copy-Item -LiteralPath $exe -Destination $shellProbe
    try {
        & .\ParamExTests.exe --check-explorer-icon $shellProbe
        if ($LASTEXITCODE) { throw "Explorer icon check failed ($LASTEXITCODE)" }
    } finally { Remove-Item -LiteralPath $shellProbe }
    Copy-Item -LiteralPath $exe -Destination (Join-Path $dist 'ParamEx.exe') -Force
} finally { Pop-Location }
