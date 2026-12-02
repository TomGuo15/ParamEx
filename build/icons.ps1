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

Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;

public static class SmoothTileRamp
{
    public static void CleanDither(Bitmap image, Color dark, Color light)
    {
        const double cos65 = 0.42261826174069944, sin65 = 0.9063077870366499;
        int size = image.Width;
        for (int y = 0; y < size; ++y)
        {
            for (int x = 0; x < size; ++x)
            {
                Color pixel = image.GetPixel(x, y);
                if (pixel.A == 0) continue;
                double u = (x + 0.5) / size, v = (y + 0.5) / size;
                double t = Math.Min(1.0, Math.Max(0.0, (u * cos65 + v * sin65) / (cos65 + sin65)));
                int r = (int)Math.Round(light.R + (dark.R - light.R) * t);
                int g = (int)Math.Round(light.G + (dark.G - light.G) * t);
                int b = (int)Math.Round(light.B + (dark.B - light.B) * t);
                int delta = Math.Max(Math.Abs(pixel.R - r), Math.Max(Math.Abs(pixel.G - g), Math.Abs(pixel.B - b)));
                if (pixel.R <= light.R + 2 && pixel.G <= light.G + 2 && pixel.B <= light.B + 2 &&
                    delta * pixel.A <= 6 * 255)
                {
                    // Shared shade boundaries keep each tile channel within one level of the ramp.
                    t = Math.Round(t * 30) / 30;
                    r = (int)Math.Round(light.R + (dark.R - light.R) * t);
                    g = (int)Math.Round(light.G + (dark.G - light.G) * t);
                    b = (int)Math.Round(light.B + (dark.B - light.B) * t);
                }
                else
                {
                    r = (pixel.R + 2) / 5 * 5;
                    g = (pixel.G + 2) / 5 * 5;
                    b = (pixel.B + 2) / 5 * 5;
                }
                image.SetPixel(x, y, Color.FromArgb(pixel.A, r, g, b));
            }
        }
    }
}
'@

function New-IconFrame([int]$size) {
    $pixels = $size * 4
    $hi = [Bitmap]::new($pixels, $pixels, [PixelFormat]::Format32bppPArgb)
    $g = [Graphics]::FromImage($hi)
    $g.SmoothingMode = [SmoothingMode]::AntiAlias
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
    [SmoothTileRamp]::CleanDither($lo, $tileDark, $tileLight)
    $stream = [MemoryStream]::new()
    $lo.Save($stream, [ImageFormat]::Png)
    $lo.Dispose()
    $data = $stream.ToArray()
    $stream.Dispose()
    return ,$data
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
    $frame = New-IconFrame $size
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

# Repeated RGBA pixels in each scanline compress well with PNG filter zero.
$python = @('D:\miniforge3\envs\device-processing\python.exe', 'python') |
    Where-Object { Get-Command $_ -ErrorAction SilentlyContinue } | Select-Object -First 1
if (!$python) { throw 'Python is required to optimize ParamEx.ico' }
& $python -c @"
import io, struct, zlib
from PIL import Image

path = r'$icoPath'
data = open(path, 'rb').read()
_, _, count = struct.unpack_from('<HHH', data, 0)
frames, meta = [], []
for i in range(count):
    w, h, c, r, planes, bpp, sz, off = struct.unpack_from('<BBBBHHII', data, 6 + 16 * i)
    im = Image.open(io.BytesIO(data[off:off + sz])).convert('RGBA')
    width, height = im.size
    raw = im.tobytes()
    stride = width * 4
    filtered = b''.join(b'\0' + raw[i:i + stride] for i in range(0, len(raw), stride))
    def chunk(tag, body):
        return struct.pack('>I', len(body)) + tag + body + struct.pack('>I', zlib.crc32(tag + body) & 0xffffffff)
    png = (b'\x89PNG\r\n\x1a\n' +
           chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)) +
           chunk(b'IDAT', zlib.compress(filtered, 9)) +
           chunk(b'IEND', b''))
    frames.append(png)
    meta.append((w, h, c, r, planes, bpp, len(png)))

out = bytearray(struct.pack('<HHH', 0, 1, count))
offset = 6 + 16 * count
for w, h, c, r, planes, bpp, length in meta:
    out.extend(struct.pack('<BBBBHHII', w, h, c, r, planes, bpp, length, offset))
    offset += length
for png in frames:
    out.extend(png)
if len(out) > 12500:
    raise RuntimeError(f'ParamEx.ico exceeds 12,500 bytes ({len(out)})')
open(path, 'wb').write(out)
"@
if ($LASTEXITCODE -ne 0) { throw "PNG optimization failed ($LASTEXITCODE)" }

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
