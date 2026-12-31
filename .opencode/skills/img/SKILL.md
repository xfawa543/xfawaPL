---
name: img
description: Analyze images as pure TEXT output (crop, ascii preview, color grid, exact pixel RGB, A/B diff) — use whenever you need to inspect, crop, compare or diff ANY image file (PNG/BMP/JPG, incl. Mine-imator 4K frame BMPs). Replaces the Read tool for images: Read on images is FORBIDDEN here because the provider rejects image attachments ("输入内容不合法") and forces context compaction. Triggers: 图片/截图/帧/BMP/PNG 查看、对比、裁剪、diff、眼睛、剑、画质.
---

# img — text-only image analysis (never attach images)

HARD RULE: NEVER use the Read tool on an image file (`*.png *.bmp *.jpg *.jpeg *.webp *.gif`). NEVER paste base64 or attach images to the conversation. ALL visual information must come from `img.ps1` text output.

Script: `img.ps1` in this folder (PowerShell 7 + System.Drawing only, no external deps). Opens files even when held/locked by the Mine-imator dll (`FileShare.ReadWrite`).

```
& "C:\Users\Administrator\Desktop\xfawaPL\.opencode\skills\img\img.ps1" <cmd> -Src <img> [opts]
```

## Commands

| cmd | output |
|-----|--------|
| `info` | dims / pixel format / file size |
| `crop -X -Y -W -H [-Scale n] [-Out f.png]` | nearest-neighbor crop → PNG + ascii preview on stdout |
| `grid -X -Y -W -H [-Cols n] [-Rows n]` | area-averaged mean-color `#RRGGBB` matrix ("see" colors) |
| `ascii -X -Y -W -H [-Cols n]` | luminance ascii art ("see" shapes) |
| `rgb -X -Y [-W -H]` | exact point/region mean + min/max per channel |
| `diff -Src A -Other B [-Thr n] [-Cols n] [-Sample n]` | changed%, bbox of changes, heat grid, worst cells (source coords + hex of both sides); `-Sample n` adds a full-res random-pixel diff |

Region coords default to the whole image when omitted. Keep analysis regions tight (≤ ~400 px) and `-Cols ≤ 96`.

## Method

1. Two same-size frames (native vs bridge render)? Run `diff` first — the heat grid + bbox localizes all defect regions with source coordinates. This replaces "looking" at full frames entirely.
2. Zoom into a bbox: `ascii` (shape) and `grid` (color) on both images over the same tight region.
3. Confirm exact values with `rgb` (e.g. is the eye actually red `#FF0008` emissive).
4. No reference frame? `ascii` + `grid` on a tight region replaces viewing.

## Examples

```powershell
$I = "C:\Users\Administrator\Desktop\xfawaPL\.opencode\skills\img\img.ps1"
& $I diff -Src C:\Users\Administrator\Desktop\mineimator\runs\feel_runs\bridge_s53c\xr_000330.bmp -Other $env:TEMP\opencode\m25_f330.png -Cols 96 -Sample 30000
& $I ascii -Src <bmp> -X 1800 -Y 1050 -W 360 -H 240 -Cols 72
& $I grid -Src <bmp> -X 1800 -Y 1050 -W 360 -H 240 -Cols 48
& $I rgb   -Src <bmp> -X 1900 -Y 1120 -W 8 -H 8
```
