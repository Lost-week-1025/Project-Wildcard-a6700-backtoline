# Creative Looks & Hardware Fujifilm 8-Sim Guide

Project Wildcard installs a live hardware ISP **Creative Looks** switcher under **`Exposure/Color → Color/Tone → Creative Looks`**.

Every fresh load starts cleanly on **Sony Stock** — you can switch between all three packs live in camera RAM with **zero reboot**, running natively inside Sony's BIONZ XR hardware pipeline across **Stills, 4K Video, 3:2 Open Gate, and EVF/LCD**.

![Project Wildcard a6700 Hardware BIONZ XR Creative Looks Comparison](../assets/wildcard_creative_looks_showcase.png)

---

## Live Pack Slot Map

When you switch packs, Sony's native `Creative Look` menu, `Fn` tile, headers, and help text automatically rename to show the active simulation name. *(The tiny bitmap badge like `[ST]` or `[FL]` is a fixed ROM icon, while all menu labels and descriptions update dynamically.)*

| Sony Slot | **Stock** *(Default)* | **FX2 (FL2 / FL3)** | **Fujifilm 8-Sim** *(v4.1 Lmat-Calibrated)* | Character & Best Use |
|---|---|---|---|---|
| `ST` | Standard | Standard *(stock)* | **Provia** | Balanced everyday film: natural skin tones, gentle sky blues, faithful color |
| `PT` | Portrait | Portrait *(stock)* | **Astia** | Soft-contrast portrait film: smooth skin roll-off, luminous warm highlights |
| `VV` | Vivid | Vivid *(stock)* | **Velvia** | High-impact slide film: deep punchy greens, cobalt skies, rich reds for landscapes |
| `VV2` | Vivid 2 | Vivid 2 *(stock)* | **Classic Neg.** | Nostalgic street film: amber/warm skin highlights, cool teal shadows, crisp contrast |
| `FL` | Film | Film *(stock)* | **Classic Chrome** | Documentary favorite: muted saturation, cyan-leaning skies, restrained reds |
| `IN` | Instant | **FL2 (Film 2)** | **Pro Neg. Hi** | Studio & lifestyle portrait: clean sculpted shadows, accurate skin tones |
| `SH` | Soft Highkey | **FL3 (Film 3)** | **Eterna** | Cinema film stock: low-contrast soft highlights, subtle desaturated shadow roll-off |
| `BW` | Black & White | B&W *(stock)* | **Acros** | Fine monochrome: rich micro-contrast with full 10-bit highlight latitude |
| `NT` | Neutral *(stock)* | Neutral *(stock)* | Neutral *(100% stock)* | Always kept 100% stock for clean reference |
| `SE` | Sepia *(stock)* | Sepia *(stock)* | Sepia *(100% stock)* | Always kept 100% stock |

---

## Recommended White Balance (WB), Kelvin & Shift Guide (Fujifilm 8-Sim)

> **Built right into your camera:** When the **Fujifilm 8-Sim** pack is active, highlight any Fuji film inside **`MENU → Exposure/Color → Color/Tone → Creative Look`** and press the **`?` / Trash (Help)** button to view its built-in two-line **`Rec WB:`** Kelvin & A–B / G–M shift guide right on your a6700 screen!

**How White Balance & Kelvin work on Sony:**
- Real Fujifilm cameras do **not** automatically change White Balance when you scroll through base Film Simulations — those famous warm/amber WB shifts come from **custom Fujifilm "recipes"** dialed in on top.
- Because Project Wildcard's `v4.1` hardware matrices are white-preserving across all 16 Kelvin bins (`10,000K → 1,000K`), **regular `AWB (Standard)` or matching `Daylight` / `Kelvin`** already produces the authentic straight-out-of-camera Fujifilm look.
- **Sony preset Kelvin equivalents:** **`Daylight` ≈ `5300K–5500K`**, **`Cloudy` ≈ `6000K`**, **`Shade` ≈ `7500K`**. Higher Kelvin (`5800K → 6500K`) = warmer/golden; lower Kelvin (`4500K → 3200K`) = cooler/bluer.
- **Quick a6700 tips:**
  - Highlight any WB preset (like `Daylight` or `C.Temp./Filter`) and tap **Right** on the control wheel to open the **A–B / G–M** fine-tune grid right on top of your Kelvin value.
  - Under **Priority Set in AWB**, switching from `Standard` to `Ambience` acts as an instant 1-click warm film boost!

| Slot | Fujifilm Sim | Authentic Fuji Baseline | Manual Kelvin Starting Point | Optional "Fuji Recipe" Twist (Sony A–B / G–M Shift) |
|---|---|---|---|---|
| `ST` | **Provia** | `AWB (Standard)` or `Daylight` | **`5500K`** | `0, 0` *(or `A1` outdoors for slightly warmer skin)* |
| `PT` | **Astia** | `AWB (Standard)` or `Daylight` | **`5500K–5800K`** | `AWB (Ambience)` or **`A1`** *(optional `M0.5`)* for a soft portrait glow |
| `VV` | **Velvia** | `Daylight` *(keeps sunsets rich!)* | **`5500K`** *(or **`6000K`** at sunset)* | `0, 0` or **`A1`** *(or `Shade`)* for punchy golden-hour landscapes |
| `VV2` | **Classic Neg.** | `AWB (Standard)` | **`5500K–5800K`** | `Daylight` or `AWB (Ambience)` + **`A2, G1`** *(nostalgic street film vibe)* |
| `FL` | **Classic Chrome** | `AWB (Standard)` or `Daylight` | **`5500K–5800K`** | `Daylight` + **`A2–A3, G1`** *(warm documentary recipe look)* |
| `IN` | **Pro Neg. Hi** | `AWB (White Priority)` or exact light | **`5500K`** day / **`3200K`** indoor | Keep at **`0, 0`** for clean, true-to-life studio skin tones |
| `SH` | **Eterna** | Locked Manual Kelvin | **`5600K`** day / **`3200K`** indoor | **`A1, G0.5`** *(cinematic tint, zero WB drift mid-shot)* |
| `BW` | **Acros** | `AWB (Standard)` | **`5500K`** | Optional B&W trick: warm WB (**`6500K+`** / **`A4`**) mimics a subtle yellow filter for brighter skin & deeper skies |

---

## How the BIONZ XR Hardware Pipeline Works (`v4.1`)

Unlike LUT overlays or post-production filters, Project Wildcard updates the coprocessor's real-time hardware ISP color tables in volatile CP RAM:

- **`U0D` (`0x02A4000D` / `Lmat`, 28,672 B):** Each Creative Look slot holds a `3 × 16` grid of white-preserving **3×3 linear RGB color correction matrices** in Q10 fixed-point (`1024 = 1.0`), indexed across **3 luminance/ISO bands × 16 Kelvin color-temperature bins (`10,000K → 1,000K`)**.
- **Sensor-Calibrated Composition:** Rather than overwriting Sony's factory sensor calibration, Project Wildcard composes each Fujifilm color transform `T_fuji` directly onto the a6700's native sensor-calibrated matrix across all 16 Kelvin bins (`M_fuji(b, K) = T_fuji · M_stock_a6700(b, K)`), keeping white balance neutral and zero hardware clamping across lighting conditions (`0 / 2,016` clamped cells).
- **`U01` (`0x02A40001` / Chroma, 8,192 B):** Three parallel 8-channel chroma arrays interpolated by scene lighting/ISO, controlling per-hue saturation response alongside Sony's native Contrast / Highlights / Shadows / Fade / Sharpness sliders.
- **Clean Native Descriptor Allocation (`v4.1` Fix):** Coprocessor descriptor slots `20..36` belong to Sony's Picture Profile subsystem and trigger hardcoded `EC_Ref` highlight clamping (`65,536 / 122,880` → `546/1023` Full Range, `576/1023` Video TV Range). `v4.1` places every single Fuji simulation exclusively on unhooked Creative Look descriptors (`37..44`, `1/11` for Astia, `4/14` for Acros) while relocating stock Sepia (`SE`) cleanly onto unhooked `desc[3/13]` — delivering full **10-bit `1023 / 1023`** highlights across all 8 simulations in both Stills and 4K/Open Gate Video.

![v4.1 Acros Highlight Fix Before vs After Proof](../assets/wildcard_v41_acros_fix_proof.png)

---

## Returning Creative Looks to 100% Factory Stock
- **On-camera:** Open **`Exposure/Color → Color/Tone → Creative Looks`** → select **`Stock`**, then power the camera OFF normally once.
- **Via USB loader:** Pick **`[R] Restore Creative Looks to 100% factory stock`** on Windows/macOS, or tap **Restore Stock Looks** in the Android app, then power the camera OFF normally once before pulling the battery.
