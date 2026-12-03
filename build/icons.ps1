# Generate the TFT gate and channel assets in a shared 100-unit coordinate space.
using namespace System.Drawing
using namespace System.Drawing.Drawing2D
using namespace System.Drawing.Imaging
using namespace System.IO

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$assets = Join-Path (Split-Path $PSScriptRoot) 'resources'
$tileLight = [ColorTranslator]::FromHtml('#253149')
$tileDark = [ColorTranslator]::FromHtml('#141821')

function New-IconFrame([int]$size) {
    $pixels = if ($size -eq 256) { $size } else { $size * 4 }
    $hi = [Bitmap]::new($pixels, $pixels, [PixelFormat]::Format32bppPArgb)
    $g = [Graphics]::FromImage($hi)
    $g.SmoothingMode = [SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [PixelOffsetMode]::Half
    $g.ScaleTransform($pixels / 100.0, $pixels / 100.0)
    $tile = [GraphicsPath]::new()
    $tile.AddArc(1,1,43,43,180,90)
    $tile.AddArc(56,1,43,43,270,90)
    $tile.AddArc(56,56,43,43,0,90)
    $tile.AddArc(1,56,43,43,90,90)
    $tile.CloseFigure()
    $background = [LinearGradientBrush]::new([Rectangle]::new(0,0,100,100), $tileLight, $tileDark, 65.0)
    $g.FillPath($background, $tile)
    $background.Dispose()
    $tile.Dispose()

    $gradient = [LinearGradientBrush]::new([Point]::new(14,84), [Point]::new(86,16), [Color]::Blue, [Color]::Cyan)
    $blend = [ColorBlend]::new(3)
    $blend.Colors = [Color[]](@('#2563EB','#38BDF8','#BAE6FD') | ForEach-Object { [ColorTranslator]::FromHtml($_) })
    $blend.Positions = [single[]]@(0,0.55,1)
    $gradient.InterpolationColors = $blend
    $rail = [Pen]::new([Color]::FromArgb(46,255,255,255), 7.0)
    $active = [Pen]::new($gradient, 7.0)
    $gate = [Pen]::new([Color]::White, 7.0)
    foreach ($pen in $rail,$active,$gate) {
        $pen.StartCap = $pen.EndCap = [LineCap]::Round
        $pen.LineJoin = [LineJoin]::Round
    }
    foreach ($pen in $rail,$active) {
        $path = [GraphicsPath]::new()
        if ($pen -eq $rail) { $path.AddLine(78,76,59,76) }
        $path.AddArc(49,56,20,20,90,90)
        $path.AddLine(49,66,49,34)
        $path.AddArc(49,24,20,20,180,90)
        $end = if ($pen -eq $rail) { 78 } else { 70 }
        $path.AddLine(59,24,$end,24)
        $g.DrawPath($pen, $path)
        $path.Dispose()
    }
    $g.DrawLine($gate,33,28,33,72)
    $g.DrawLine($gate,19,50,33,50)
    $gate.Dispose()
    $active.Dispose()
    $rail.Dispose()
    $gradient.Dispose()
    $g.Dispose()

    $lo = [Bitmap]::new($size, $size, [PixelFormat]::Format32bppArgb)
    $down = [Graphics]::FromImage($lo)
    $down.InterpolationMode = [InterpolationMode]::HighQualityBicubic
    $down.PixelOffsetMode = [PixelOffsetMode]::Half
    $down.DrawImage($hi, [Rectangle]::new(0,0,$size,$size), 0,0,$pixels,$pixels, [GraphicsUnit]::Pixel)
    $down.Dispose()
    $hi.Dispose()
    return $lo
}

$sizes = @(16,24,32,48,256)
$icoPath = Join-Path $assets 'ParamEx.ico'
$stream = [MemoryStream]::new()
$writer = [BinaryWriter]::new($stream)
$writer.Write([uint16]0)
$writer.Write([uint16]1)
$writer.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
$frames = foreach ($size in $sizes) {
    $bitmap = New-IconFrame $size
    $payload = [MemoryStream]::new()
    $bitmap.Save($payload, [ImageFormat]::Png)
    $bitmap.Dispose()
    $frame = $payload.ToArray()
    $payload.Dispose()
    $writer.Write([byte]($size % 256))
    $writer.Write([byte]($size % 256))
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]32)
    $writer.Write([uint32]$frame.Length)
    $writer.Write([uint32]$offset)
    $offset += $frame.Length
    ,$frame
}
foreach ($frame in $frames) { $writer.Write([byte[]]$frame) }
[File]::WriteAllBytes($icoPath, $stream.ToArray())
$writer.Dispose()
$stream.Dispose()

$svg = @'
<svg xmlns="http://www.w3.org/2000/svg" width="96" height="96" viewBox="0 0 100 100">
  <defs>
    <linearGradient id="tile" gradientUnits="userSpaceOnUse" x1="21.92" y1="-10.22" x2="78.08" y2="110.22">
      <stop stop-color="#253149"/><stop offset="1" stop-color="#141821"/>
    </linearGradient>
    <linearGradient id="active" gradientUnits="userSpaceOnUse" x1="14" y1="84" x2="86" y2="16">
      <stop stop-color="#2563EB"/><stop offset="0.55" stop-color="#38BDF8"/><stop offset="1" stop-color="#BAE6FD"/>
    </linearGradient>
  </defs>
  <rect x="1" y="1" width="98" height="98" rx="21.5" fill="url(#tile)"/>
  <g fill="none" stroke-width="7" stroke-linecap="round" stroke-linejoin="round">
    <path stroke="#fff" stroke-opacity="0.18" d="M78 76H59A10 10 0 0 1 49 66V34A10 10 0 0 1 59 24H78"/>
    <path stroke="url(#active)" d="M59 76A10 10 0 0 1 49 66V34A10 10 0 0 1 59 24H70"/>
    <path stroke="#fff" d="M33 28V72M19 50H33"/>
  </g>
</svg>
'@
[File]::WriteAllText((Join-Path $assets 'ParamEx.svg'), $svg.Replace("`r`n", "`n") + "`n")
