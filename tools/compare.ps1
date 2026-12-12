# Cuts the same small part out of every screenshot, enlarges it, and puts all of them into
# one picture with their names below.
#
# Example:  powershell -ExecutionPolicy Bypass -File tools\compare.ps1 -Folder "D:\Far Cry 4\bin\screenshots" -X 1200 -Y 600
param(
    [Parameter(Mandatory)] [string] $Folder,     # where the screenshots are
    [Parameter(Mandatory)] [int] $X,             # left edge of the part to cut out, in pixels
    [Parameter(Mandatory)] [int] $Y,             # top edge
    [int] $Width = 160,                          # size of the part
    [int] $Height = 120,
    [int] $Zoom = 4,                             # how much larger it gets
    [int] $Columns = 3,                          # pictures next to each other
    [string] $Output = "comparison.png"
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

# Pictures with these names come first, in this order. All others follow.
$order = "No AA", "SMAA", "MSAA 2x", "MSAA 4x", "MSAA 8x", "TXAA", "TXAA 2x", "TXAA 4x", "DLAA", "DLSS Quality"
$files = @(Get-ChildItem -LiteralPath $Folder -Filter *.png | Sort-Object { $place = $order.IndexOf($_.BaseName); if ($place -lt 0) { 99 } else { $place } }, Name)
if ($files.Count -eq 0) { throw "There are no PNG files in $Folder" }

$gap = 8
$labelHeight = 36
$cellWidth = $Width * $Zoom
$cellHeight = $Height * $Zoom + $labelHeight
$Columns = [Math]::Min($Columns, $files.Count)
$rows = [Math]::Ceiling($files.Count / $Columns)

$comparison = New-Object System.Drawing.Bitmap ([int]($Columns * ($cellWidth + $gap) + $gap)), ([int]($rows * ($cellHeight + $gap) + $gap))
$canvas = [System.Drawing.Graphics]::FromImage($comparison)
$canvas.Clear([System.Drawing.Color]::FromArgb(24, 24, 24))
$canvas.InterpolationMode = "NearestNeighbor"  # keeps every pixel a sharp square, so nothing gets smoothed
$canvas.PixelOffsetMode = "Half"
$canvas.TextRenderingHint = "AntiAliasGridFit"
$font = New-Object System.Drawing.Font "Segoe UI", 20, "Regular", "Pixel"

for ($i = 0; $i -lt $files.Count; $i++) {
    $left = $gap + ($i % $Columns) * ($cellWidth + $gap)
    $top = $gap + [Math]::Floor($i / $Columns) * ($cellHeight + $gap)
    $screenshot = [System.Drawing.Image]::FromFile($files[$i].FullName)
    if ($X -lt 0 -or $Y -lt 0 -or $X + $Width -gt $screenshot.Width -or $Y + $Height -gt $screenshot.Height) { throw "That part is outside of $($files[$i].Name)" }

    $from = New-Object System.Drawing.Rectangle $X, $Y, $Width, $Height
    $to = New-Object System.Drawing.Rectangle $left, $top, $cellWidth, ($Height * $Zoom)
    $canvas.DrawImage($screenshot, $to, $from, "Pixel")
    $canvas.DrawString($files[$i].BaseName, $font, [System.Drawing.Brushes]::White, [float]$left, [float]($top + $Height * $Zoom + 4))
    $screenshot.Dispose()
}

$path = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
$comparison.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
$canvas.Dispose()
$comparison.Dispose()
Write-Output "Saved $path with $($files.Count) pictures"
