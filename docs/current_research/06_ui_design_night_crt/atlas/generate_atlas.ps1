# generate_atlas.ps1 — воспроизводимый генератор растровых атласов IBM Plex Sans
# для макетов 06_ui_design_night_crt (Windows PowerShell 5.1, System.Drawing/GDI+).
#
# Версия 2 (типографика/сглаживание): grayscale-антиалиасинг (0..255, R8) с хинтингом
# GDI+ AntiAliasGridFit, хинтованные pre-baked strikes 8/12/16/18/24 px, корректные
# ячейки по фактическим границам глифов (ascent/descent/overhang), baseline от ascent,
# advance из MeasureString (GenericTypographic, совпадает с hmtx TTF) + защита от
# наложения (advance >= правый край ink + 1), letter-spacing (0/1/2 px) в метриках.
#
# Вход: официальный TTF IBM Plex Sans Regular (OFL 1.1), скачанный ВНЕ репозитория.
# Выход: <name>.r8 (R8, 1 байт/пиксель, coverage 0..255), metrics.json.
# После этого запускается finalize_atlas.py: .r8 -> PNG (grayscale 8 bit) + metrics.js.
# В репозиторий TTF НЕ коммитится; коммитятся только производные растровые атласы.
param(
    [Parameter(Mandatory = $true)][string]$TtfPath,
    [string]$OutDir = $PSScriptRoot
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$utf8 = New-Object System.Text.UTF8Encoding($false)
$ic = [System.Globalization.CultureInfo]::InvariantCulture

# --- Набор символов (только реально присутствующие в cmap IBM Plex Sans Regular) ---
$cps = New-Object System.Collections.Generic.List[int]
for ($c = 0x20; $c -le 0x7E; $c++) { $cps.Add($c) }            # ASCII
for ($c = 0x0410; $c -le 0x044F; $c++) { $cps.Add($c) }        # А..я
$cps.Add(0x0401); $cps.Add(0x0451)                             # Ё ё
# знаки из ui_assets.md, присутствующие в TTF (U+2605/U+2606/U+2715 и геометрия отсутствуют в cmap шрифта)
$special = @(
    0x00AB, 0x00BB, # « »
    0x2014, 0x2013, # — –
    0x00B7, 0x2022, # · •
    0x00B0, 0x00B1, 0x00D7, 0x00F7, 0x2212, # ° ± × ÷ −
    0x2248, 0x2265, 0x2264, 0x2260, # ≈ ≥ ≤ ≠
    0x2116, 0x2713, # № ✓
    0x2192, 0x2190, 0x2191, 0x2193, 0x2194, # → ← ↑ ↓ ↔
    0x2026, 0x00B5, 0x00B2, 0x00B3, # … µ ² ³
    0x2039, 0x203A, 0x00A7, 0x00A9  # ‹ › § ©
)
foreach ($c in $special) { if (-not $cps.Contains($c)) { $cps.Add($c) } }
$cps.Sort()
if ($cps.Count -gt 256) { throw "charset $($cps.Count) > 256 cells" }

$pfc = New-Object System.Drawing.Text.PrivateFontCollection
$pfc.AddFontFile($TtfPath)
$fam = $pfc.Families[0]
$famName = $fam.Name
$em = $fam.GetEmHeight([System.Drawing.FontStyle]::Regular)
$cellAscent = $fam.GetCellAscent([System.Drawing.FontStyle]::Regular)
$cellDescent = $fam.GetCellDescent([System.Drawing.FontStyle]::Regular)

$ttfHash = (Get-FileHash -LiteralPath $TtfPath -Algorithm SHA256).Hash.ToLowerInvariant()
$fmt = [System.Drawing.StringFormat]::GenericTypographic

# Хинтованные strikes (px) и виртуальные line-height для ролей body (16->22) / small (12->18).
# letter_spacing_px — межбуквенный интервал в физических px данного strike (условие «не слипаются»).
# v2.1: добавлены страйки 2x/3x (2560x1440: 32/24 px, 3840x2160: 48/36 px) для 1:1 текста на больших
# разрешениях без ресайза глифов.
$fontsDef = @(
    @{ name = 'ui_font_xs';       size = 8;  role = 'body';  line_height = 11; letter_spacing = 0 },
    @{ name = 'ui_font_small';    size = 12; role = 'small'; line_height = 18; letter_spacing = 1 },
    @{ name = 'ui_font';          size = 16; role = 'body';  line_height = 22; letter_spacing = 1 },
    @{ name = 'ui_font_small_lg'; size = 18; role = 'small'; line_height = 27; letter_spacing = 1 },
    @{ name = 'ui_font_lg';       size = 24; role = 'body';  line_height = 33; letter_spacing = 2 },
    @{ name = 'ui_font_2x';       size = 32; role = 'body';  line_height = 44; letter_spacing = 2 },
    @{ name = 'ui_font_small_2x'; size = 24; role = 'small'; line_height = 36; letter_spacing = 2 },
    @{ name = 'ui_font_3x';       size = 48; role = 'body';  line_height = 66; letter_spacing = 3 },
    @{ name = 'ui_font_small_3x'; size = 36; role = 'small'; line_height = 54; letter_spacing = 3 }
)

function Next-Pow2([int]$n) {
    $p = 1
    while ($p -lt $n) { $p *= 2 }
    return $p
}

$fontBlocks = New-Object System.Collections.Generic.List[string]
$tierBlocks = New-Object System.Collections.Generic.List[string]
$summary = @()
$penX = 8
$penY = 8

foreach ($def in $fontsDef) {
    $size = [int]$def.size
    # Вспомогательный холст под кегль: для 48 px нужно > ascent+descent с запасом.
    $scratchSize = [int][Math]::Max(48, $size * 2 + 8)
    $rect = New-Object System.Drawing.Rectangle(0, 0, $scratchSize, $scratchSize)
    $font = New-Object System.Drawing.Font($fam, [single]$size, [System.Drawing.FontStyle]::Regular, [System.Drawing.GraphicsUnit]::Pixel)
    $scratch = New-Object System.Drawing.Bitmap($scratchSize, $scratchSize, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($scratch)
    $g.PageUnit = [System.Drawing.GraphicsUnit]::Pixel
    $g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAliasGridFit
    $brush = [System.Drawing.Brushes]::White

    $glyphs = New-Object System.Collections.Generic.List[object]
    $idx = 0
    foreach ($cp in $cps) {
        $ch = [string][char]$cp
        $g.Clear([System.Drawing.Color]::FromArgb(255, 0, 0, 0))
        $g.DrawString($ch, $font, $brush, [single]$penX, [single]$penY, $fmt)
        $data = $scratch.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $stride = $data.Stride
        $bytes = New-Object byte[] ($stride * $scratchSize)
        [System.Runtime.InteropServices.Marshal]::Copy($data.Scan0, $bytes, 0, $bytes.Length)
        $scratch.UnlockBits($data)

        $minX = 9999; $minY = 9999; $maxX = -9999; $maxY = -9999
        for ($y = 0; $y -lt $scratchSize; $y++) {
            $row = $y * $stride
            for ($x = 0; $x -lt $scratchSize; $x++) {
                if ($bytes[$row + $x * 4] -gt 0) {
                    if ($x -lt $minX) { $minX = $x }
                    if ($x -gt $maxX) { $maxX = $x }
                    if ($y -lt $minY) { $minY = $y }
                    if ($y -gt $maxY) { $maxY = $y }
                }
            }
        }
        $hasInk = ($maxX -ge 0)
        $relMinX = 0; $relMinY = 0; $pw = 0; $ph = 0
        $pix = $null
        if ($hasInk) {
            $relMinX = $minX - $penX
            $relMinY = $minY - $penY
            $relMaxX = $maxX - $penX
            $relMaxY = $maxY - $penY
            $pw = $maxX - $minX + 1
            $ph = $maxY - $minY + 1
            $pix = New-Object byte[] ($pw * $ph)
            for ($yy = 0; $yy -lt $ph; $yy++) {
                $srcRow = ($minY + $yy) * $stride
                $dstRow = $yy * $pw
                for ($xx = 0; $xx -lt $pw; $xx++) {
                    $pix[$dstRow + $xx] = $bytes[$srcRow + ($minX + $xx) * 4]
                }
            }
        } else {
            $relMaxX = -1
            $relMaxY = -1
        }
        $adv = [int][Math]::Round($g.MeasureString($ch, $font, 1000, $fmt).Width, [MidpointRounding]::AwayFromZero)
        if ($cp -eq 0x20) {
            # GenericTypographic не измеряет хвостовой пробел; advance пробела в TTF = 236/1000 em.
            $adv = [int][Math]::Round([double]$size * 0.236, [MidpointRounding]::AwayFromZero)
        }
        if ($adv -lt 1) { $adv = 1 }
        if ($hasInk -and ($relMaxX + 1) -gt $adv) { $adv = $relMaxX + 1 }
        $glyphs.Add([pscustomobject]@{ cp = $cp; adv = $adv; hasInk = $hasInk; minx = $relMinX; miny = $relMinY; maxx = $relMaxX; maxy = $relMaxY; w = $pw; h = $ph; pix = $pix })
        $idx++
    }

    # Глобальные границы ink относительно пера (pen origin) по всем глифам набора.
    $gMinX = 9999; $gMinY = 9999; $gMaxX = -9999; $gMaxY = -9999
    foreach ($gl in $glyphs) {
        if (-not $gl.hasInk) { continue }
        if ($gl.minx -lt $gMinX) { $gMinX = $gl.minx }
        if ($gl.miny -lt $gMinY) { $gMinY = $gl.miny }
        if ($gl.maxx -gt $gMaxX) { $gMaxX = $gl.maxx }
        if ($gl.maxy -gt $gMaxY) { $gMaxY = $gl.maxy }
    }
    $pad = 1
    $originX = $pad - $gMinX
    $originY = $pad - $gMinY
    $cellW = $originX + $gMaxX + 1 + $pad
    $cellH = $originY + $gMaxY + 1 + $pad

    # Выбор сетки: минимальная площадь POT-текстуры (WebGL1/GL2.1-safe), при равенстве — меньше cols.
    $bestCols = 16; $bestW = 0; $bestH = 0; $bestArea = [long]::MaxValue
    foreach ($cand in @(16, 20, 24, 28, 32)) {
        $r = [int][Math]::Floor(($cps.Count + $cand - 1) / $cand)
        $aw = Next-Pow2 ($cand * $cellW)
        $ah = Next-Pow2 ($r * $cellH)
        $area = [long]$aw * [long]$ah
        if ($area -lt $bestArea) { $bestArea = $area; $bestCols = $cand; $bestW = $aw; $bestH = $ah }
    }
    $cols = $bestCols
    $rowsNeeded = [int][Math]::Floor(($cps.Count + $cols - 1) / $cols)
    $rows = [int][Math]::Floor($bestH / $cellH)
    $atlasW = $bestW
    $atlasH = $bestH
    $atlas = New-Object byte[] ($atlasW * $atlasH)

    $glyphItems = New-Object System.Collections.Generic.List[string]
    $advItems = New-Object System.Collections.Generic.List[string]
    $i = 0
    foreach ($gl in $glyphs) {
        $col = $i % $cols
        $row = [int][Math]::Floor($i / $cols)
        $x0 = $col * $cellW
        $y0 = $row * $cellH
        if ($gl.hasInk) {
            for ($yy = 0; $yy -lt $gl.h; $yy++) {
                $cy = $y0 + $originY + $gl.miny + $yy
                for ($xx = 0; $xx -lt $gl.w; $xx++) {
                    $v = $gl.pix[$yy * $gl.w + $xx]
                    if ($v -ne 0) {
                        $cx = $x0 + $originX + $gl.minx + $xx
                        if ($cx -lt 0 -or $cx -ge $atlasW -or $cy -lt 0 -or $cy -ge $atlasH) {
                            throw "glyph U+$('{0:X4}' -f $gl.cp) out of atlas bounds"
                        }
                        $atlas[$cy * $atlasW + $cx] = $v
                    }
                }
            }
        }
        $glyphItems.Add(('"{0}":{{"cell":{1},"col":{2},"row":{3},"advance":{4}}}' -f $gl.cp, $i, $col, $row, $gl.adv))
        $advItems.Add(('"{0}":{1}' -f $gl.cp, $gl.adv))
        $i++
    }
    $g.Dispose(); $scratch.Dispose(); $font.Dispose()

    $name = $def.name
    $r8Path = Join-Path $OutDir ($name + '.r8')
    [System.IO.File]::WriteAllBytes($r8Path, $atlas)
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $hash = (($sha.ComputeHash($atlas) | ForEach-Object { $_.ToString('x2') }) -join '')
    $sha.Dispose()

    $ascPx = [double]$cellAscent * $size / [double]$em
    $desPx = [double]$cellDescent * $size / [double]$em
    $lineH = [double]$def.line_height
    $leadPx = $lineH - ($ascPx + $desPx)
    $baseY = $originY + $ascPx
    $ascS = ([Math]::Round($ascPx, 2)).ToString('0.##', $ic)
    $desS = ([Math]::Round($desPx, 2)).ToString('0.##', $ic)
    $leadS = ([Math]::Round($leadPx, 2)).ToString('0.##', $ic)
    $baseS = ([Math]::Round($baseY, 2)).ToString('0.##', $ic)

    $fontBlocks.Add(('"{0}":{{"size_px":{1},"role":"{2}","line_height":{3},"ascent_px":{4},"descent_px":{5},"leading_px":{6},"baseline_y":{7},"origin_x":{8},"origin_y":{9},"cell_w":{10},"cell_h":{11},"cols":{12},"rows":{13},"atlas_w":{14},"atlas_h":{15},"letter_spacing_px":{16},"glyph_count":{17},"r8":"{0}.r8","png":"{0}.png","r8_sha256":"{18}","glyphs":{{{19}}},"advance":{{{20}}}}}' -f `
        $name, $size, $def.role, $def.line_height, $ascS, $desS, $leadS, $baseS, $originX, $originY, $cellW, $cellH, $cols, $rows, $atlasW, $atlasH, $def.letter_spacing, $idx, $hash, ($glyphItems -join ','), ($advItems -join ',')))
    $summary += ("{0} {1}px cell={2}x{3} atlas={4}x{5} grid={6}x{7} adv[{8}] sha={9}" -f $name, $size, $cellW, $cellH, $atlasW, $atlasH, $cols, $rows, $def.letter_spacing, $hash.Substring(0, 12))
}

# Карта выбора strike по ui_ui_scale (информативно для ui_layer/рендерера; точные пороги — в отчёте).
$tiers = '{"max_scale":0.75,"body":"ui_font_xs","small":"ui_font_xs"},{"max_scale":1.25,"body":"ui_font","small":"ui_font_small"},{"max_scale":1.75,"body":"ui_font_lg","small":"ui_font_small_lg"},{"max_scale":2.5,"body":"ui_font_2x","small":"ui_font_small_2x"},{"max_scale":99,"body":"ui_font_3x","small":"ui_font_small_3x"}'

$cpsJson = ($cps | ForEach-Object { '"{0}"' -f $_ }) -join ','
$metrics = ('{{"format_version":"mt-ui-font-atlas-2","generator":"atlas/generate_atlas.ps1 v2.1 (System.Drawing/GDI+ AntiAliasGridFit), 9 strikes 8..48 px, IBM Plex Sans Regular","family":"{0}","style":"Regular","source_ttf":"IBMPlexSans-Regular.ttf","source_ttf_sha256":"{1}","license":"SIL OFL 1.1","raster":{{"antialias":"grayscale 0..255","hinting":"GDI+ AntiAliasGridFit (pre-baked hinted strikes)","coverage":"R8 (1 byte/px)","filter":"NEAREST 1:1 physical"}},"letter_spacing_px":{{"ui_font_xs":0,"ui_font_small":1,"ui_font":1,"ui_font_small_lg":1,"ui_font_lg":2,"ui_font_2x":2,"ui_font_small_2x":2,"ui_font_3x":3,"ui_font_small_3x":3}},"strike_tiers":[{2}],"glyph_count":{3},"charset":[{4}],"fonts":{{{5}}}}}' -f `
    $famName, $ttfHash, $tiers, $cps.Count, $cpsJson, ($fontBlocks -join ','))
[System.IO.File]::WriteAllText((Join-Path $OutDir 'metrics.json'), $metrics, $utf8)
$pfc.Dispose()
foreach ($line in $summary) { Write-Output ("atlas: " + $line) }

$py = Get-Command python -ErrorAction SilentlyContinue
if ($null -ne $py) {
    & $py.Source (Join-Path $PSScriptRoot 'finalize_atlas.py') $OutDir
} else {
    Write-Output "python not found: run 'python finalize_atlas.py <OutDir>' manually to create PNG and metrics.js"
}
