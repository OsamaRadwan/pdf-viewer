# Generate the original folded-paper bookmark icon from paths. No runtime library is added.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$iconPath = Join-Path $PSScriptRoot '..\assets\viewer.ico'
$stream = [IO.File]::Create($iconPath)
$writer = [IO.BinaryWriter]::new($stream)
$sizes = 16,20,24,32,40,48,64,80,96,128,256
$writer.Write([uint16]0)
$writer.Write([uint16]1)
$writer.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
$images = @()
function Draw-SheetPath([string]$color,[int[]]$coords) {
    $points = [System.Collections.Generic.List[System.Drawing.Point]]::new()
    for ($i=0; $i -lt $coords.Length; $i+=2) {
        $points.Add([System.Drawing.Point]::new($coords[$i],$coords[$i+1]))
    }
    $brush = [System.Drawing.SolidBrush]::new([System.Drawing.ColorTranslator]::FromHtml($color))
    $g.FillPolygon($brush,$points.ToArray())
    $brush.Dispose()
}
try {
    foreach ($size in $sizes) {
        $bmp = [System.Drawing.Bitmap]::new($size,$size)
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.SmoothingMode = 'AntiAlias'
        $g.PixelOffsetMode = 'HighQuality'
        $g.ScaleTransform($size/256.0,$size/256.0)
        Draw-SheetPath '#0B525D' @(34,26,155,26,219,90,219,226,214,236,204,241,34,241,23,236,19,225,19,41,24,31)
        Draw-SheetPath '#07847F' @(54,10,166,10,236,80,236,208,232,218,221,222,54,222,43,218,39,207,39,25,43,14)
        Draw-SheetPath '#F4FFFD' @(58,29,157,29,217,89,217,203,58,203)
        Draw-SheetPath '#80D6C4' @(154,18,164,18,228,82,228,91,165,91,157,88,154,81)
        Draw-SheetPath '#07565E' @(80,74,129,74,129,85,80,85)
        Draw-SheetPath '#07565E' @(80,105,194,105,194,116,80,116)
        Draw-SheetPath '#07565E' @(80,137,130,137,130,148,80,148)
        Draw-SheetPath '#07565E' @(80,168,130,168,130,179,80,179)
        Draw-SheetPath '#FFB44A' @(146,133,196,133,196,246,171,225,146,246)
        $ms = [IO.MemoryStream]::new()
        $bmp.Save($ms,[System.Drawing.Imaging.ImageFormat]::Png)
        $images += ,$ms.ToArray()
        $writer.Write([byte]($size%256)); $writer.Write([byte]($size%256))
        $writer.Write([uint16]0); $writer.Write([uint16]1); $writer.Write([uint16]32)
        $writer.Write([uint32]$ms.Length); $writer.Write([uint32]$offset)
        $offset += $ms.Length
        $ms.Dispose(); $g.Dispose(); $bmp.Dispose()
    }
    foreach ($png in $images) { $writer.Write([byte[]]$png) }
} finally { $writer.Dispose(); $stream.Dispose() }
