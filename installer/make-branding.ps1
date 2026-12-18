# Copyright (C) 2026 The Community Kingpin contributors
# GNU General Public License, version 2 or later (see LICENSE).
#
# Draws the installer's two pictures beside this script, from win32/kingpin.ico and fonts that come with Windows
# (Georgia, Bahnschrift):
#   banner.bmp  493x58,  across the top of the inner pages; WiX writes the page title on its white left part
#   dialog.bmp  493x312, the welcome and finish pages; the art is in the left 164 pixels, WiX writes on the rest
# The installer uses the committed pictures; run this only to change them:  powershell -File installer\make-branding.ps1
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$icon = Join-Path (Split-Path -Parent $PSScriptRoot) 'win32\kingpin.ico'

$ink   = [System.Drawing.Color]::FromArgb(22, 19, 16)		# near black, warm
$ink2  = [System.Drawing.Color]::FromArgb(44, 38, 32)
$red   = [System.Drawing.Color]::FromArgb(163, 22, 27)
$gold  = [System.Drawing.Color]::FromArgb(201, 169, 110)
$white = [System.Drawing.Color]::White

# the icon (black on transparent) at $size pixels, white on transparent
function Get-WhiteIcon([int]$size) {
	$src = (New-Object System.Drawing.Icon($icon, 256, 256)).ToBitmap()
	$bmp = New-Object System.Drawing.Bitmap($size, $size)
	$g = [System.Drawing.Graphics]::FromImage($bmp)
	$g.InterpolationMode = 'HighQualityBicubic'
	$m = New-Object System.Drawing.Imaging.ColorMatrix
	$m.Matrix00 = -1; $m.Matrix11 = -1; $m.Matrix22 = -1; $m.Matrix40 = 1; $m.Matrix41 = 1; $m.Matrix42 = 1
	$a = New-Object System.Drawing.Imaging.ImageAttributes
	$a.SetColorMatrix($m)
	$g.DrawImage($src, (New-Object System.Drawing.Rectangle(0, 0, $size, $size)), 0, 0, $src.Width, $src.Height, 'Pixel', $a)
	$g.Dispose()
	return $bmp
}

# a white 24-bit picture and its drawing surface
function New-Canvas([int]$w, [int]$h) {
	$b = New-Object System.Drawing.Bitmap($w, $h, [System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
	$g = [System.Drawing.Graphics]::FromImage($b)
	$g.SmoothingMode = 'AntiAlias'; $g.TextRenderingHint = 'AntiAliasGridFit'; $g.InterpolationMode = 'HighQualityBicubic'
	$g.Clear($white)
	return $b, $g
}

function New-Brush($color) { New-Object System.Drawing.SolidBrush($color) }

# $text centred on $cx, with $spacing extra pixels between the letters
function Write-Spaced($g, [string]$text, $font, $color, [float]$cx, [float]$y, [float]$spacing) {
	$fmt = [System.Drawing.StringFormat]::GenericTypographic
	$widths = $text.ToCharArray() | ForEach-Object { $g.MeasureString([string]$_, $font, 1000, $fmt).Width }
	$x = $cx - (($widths | Measure-Object -Sum).Sum + $spacing * ($text.Length - 1)) / 2
	for ($i = 0; $i -lt $text.Length; $i++) {
		$g.DrawString([string]$text[$i], $font, (New-Brush $color), $x, $y, $fmt)
		$x += $widths[$i] + $spacing
	}
}

# dialog.bmp: a dark panel with a red rule, the icon and the name
$dlg, $g = New-Canvas 493 312
$panel = New-Object System.Drawing.Rectangle(0, 0, 164, 312)
$g.FillRectangle((New-Object System.Drawing.Drawing2D.LinearGradientBrush($panel, $ink2, $ink, 90)), $panel)
$g.FillRectangle((New-Brush $red), 160, 0, 4, 312)
$g.DrawImage((Get-WhiteIcon 96), 32, 44, 96, 96)
Write-Spaced $g 'KINGPIN' (New-Object System.Drawing.Font('Georgia', 19, [System.Drawing.FontStyle]::Bold, 'Pixel')) $white 80 166 3
$g.FillRectangle((New-Brush $red), 50, 196, 60, 2)
$small = New-Object System.Drawing.Font('Bahnschrift SemiCondensed', 11, [System.Drawing.FontStyle]::Regular, 'Pixel')
Write-Spaced $g 'COMMUNITY' $small $gold 80 206 3
Write-Spaced $g 'EDITION' $small $gold 80 221 3
$g.Dispose()
$dlg.Save((Join-Path $PSScriptRoot 'dialog.bmp'), [System.Drawing.Imaging.ImageFormat]::Bmp)

# banner.bmp: white, with the icon on a dark block at the right
$ban, $g = New-Canvas 493 58
$g.FillRectangle((New-Brush $ink), 421, 0, 72, 58)
$g.FillRectangle((New-Brush $red), 417, 0, 4, 58)
$g.DrawImage((Get-WhiteIcon 44), 435, 7, 44, 44)
$g.Dispose()
$ban.Save((Join-Path $PSScriptRoot 'banner.bmp'), [System.Drawing.Imaging.ImageFormat]::Bmp)
