# Creative Looks & Hardware Fujifilm 8-Sim Guide

Project Wildcard installs a live hardware ISP **Creative Looks** switcher under **`Exposure/Color → Color/Tone → Creative Looks`**.

Every fresh load starts cleanly on **Sony Stock** — you can switch between all three packs live in camera RAM with **zero reboot**, running natively inside Sony's BIONZ XR hardware pipeline across **Stills, 4K Video, 3:2 Open Gate, and EVF/LCD**.

---

## Live Pack Slot Map

When you switch packs, Sony's native `Creative Look` menu, `Fn` tile, headers, and help text automatically rename to show the active simulation name. *(The tiny bitmap badge like `[ST]` or `[FL]` is a fixed ROM icon, while all menu labels and descriptions update dynamically.)*

| Sony Slot | **Stock** *(Default)* | **FX2 (FL2 / FL3)** | **Fujifilm 8-Sim** *(v4.0 Lmat-Calibrated)* | Character & Best Use |
|---|---|---|---|---|
| `ST` | Standard | Standard *(stock)* | **Provia** | Balanced everyday film: natural skin tones, gentle sky blues, faithful color |
| `PT` | Portrait | Portrait *(stock)* | **Astia** | Soft-contrast portrait film: smooth skin roll-off, luminous warm highlights |
| `VV` | Vivid | Vivid *(stock)* | **Velvia** | High-impact slide film: deep punchy greens, cobalt skies, rich reds for landscapes |
| `VV2` | Vivid 2 | Vivid 2 *(stock)* | **Classic Neg.** | Nostalgic street film: amber/warm skin highlights, cool teal shadows, crisp contrast |
| `FL` | Film | Film *(stock)* | **Classic Chrome** | Documentary favorite: muted saturation, cyan-leaning skies, restrained reds |
| `IN` | Instant | **FL2 (Film 2)** | **Pro Neg. Hi** | Studio & lifestyle portrait: clean sculpted shadows, accurate skin tones |
| `SH` | Soft Highkey | **FL3 (Film 3)** | **Eterna** | Cinema film stock: low-contrast soft highlights, subtle desaturated shadow roll-off |
| `BW` | Black & White | B&W *(stock)* | **Acros** | Fine monochrome: rich micro-contrast with smooth highlight gradations |
| `NT` | Neutral *(stock)* | Neutral *(stock)* | Neutral *(100% stock)* | Always kept 100% stock for clean reference |
| `SE` | Sepia *(stock)* | Sepia *(stock)* | Sepia *(100% stock)* | Always kept 100% stock |

---

## How the BIONZ XR Hardware Pipeline Works (v4.0 Lmat)

Unlike LUT overlays or post-production filters, Project Wildcard updates the coprocessor's real-time hardware ISP color tables in volatile CP RAM:

- **`U0D` (`0x02A4000D` / `Lmat`, 28,672 B):** Each Creative Look slot holds a `3 × 16` grid of white-preserving **3×3 linear RGB color correction matrices** in Q10 fixed-point (`1024 = 1.0`), indexed across **3 luminance/ISO bands × 16 Kelvin color-temperature bins (`10,000K → 1,000K`)**.
- **Sensor-Calibrated Composition:** Rather than overwriting Sony's factory sensor calibration, v4.0 composes each Fujifilm color transform `T_fuji` directly onto the a6700's native sensor-calibrated matrix across all 16 Kelvin bins (`M_fuji(b, K) = T_fuji · M_stock_a6700(b, K)`), keeping white balance neutral and zero hardware clamping across lighting conditions (`0 / 2,016` clamped cells).
- **`U01` (`0x02A40001` / Chroma, 8,192 B):** Three parallel 8-channel chroma arrays interpolated by scene lighting/ISO, controlling per-hue saturation response alongside Sony's native Contrast / Highlights / Shadows / Fade / Sharpness sliders.

---

## Returning Creative Looks to 100% Factory Stock
- **On-camera:** Open **`Exposure/Color → Color/Tone → Creative Looks`** → select **`Stock`**, then power the camera OFF normally once.
- **Via USB loader:** Pick **`[R] Restore Creative Looks to 100% factory stock`** on Windows/macOS, or tap **Restore Stock Looks** in the Android app, then power the camera OFF normally once before pulling the battery.
