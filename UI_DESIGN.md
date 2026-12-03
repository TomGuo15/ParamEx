# ParamEx 2.1 — Modern Split-Shell Studio Stellar UI/UX Specification

This specification governs `src/ui/`, `src/platform/`, and `resources/`. The portable engine (`src/core`, `src/io`, `src/physics`) also serves the headless CLI (`--extract`). Studio ships as a single executable and uses Windows inbox graphics libraries.

---

## 1. Core UX & Visual Principles (Linear / Figma / macOS-Grade Studio Stellar)

1. **Edge-to-Edge Hairline Split Shell (Zero Floating-Card Soup):**
   - Replace thick `#CDDEE5` outer gutters and floating drop-shadowed cards with an architectural **edge-to-edge split shell**:
     - **`48 DIP` Top Bar** (`#000F30` `studio-navy`)
     - **`256 DIP` Left Sidebar** (`#F3F7F9`, i.e. `studio-mist` `#CDDEE5` at 26% over `#FFFFFF`, separated from the main workspace by a single `1 DIP` `#DDE7EC` hairline)
     - **Pure `#FFFFFF` Main Workspace** (divided horizontally into `44 DIP` Context Bar + Plot Stage + Seamless Data Table + Pinned `Overall` Footer by crisp `1 DIP` `#DDE7EC` / `#EBF1F4` hairlines).
2. **One Unified 3-Mode Top Switcher (`Transfer · Output · TLM`):**
   - **Plots and table ALWAYS switch together.** Never show two separate tab bars!
   - The center of the `#000F30` top bar carries ONE segmented track (`#000000 @ alpha 108` fill, `1 DIP` `white @ alpha 24` border, `8 DIP` radius) with **3 segments**:
     **`Transfer`** (with muted loaded count, e.g. `7`) · **`Output`** (`4`) · **`TLM`** (`1`). Keys `1`, `2`, `3` select these modes.
   - Active segment is a crisp `#FFFFFF` pill (`5.5 DIP` radius) with `#000F30` Semibold `12 px` text; inactive segments are transparent with `white @ alpha 184` text.
3. **Zero "Cohort" Jargon Anywhere in the UI:**
   - Never display the word `"Cohort"` in any UI label, table or footer.
   - Use **`Devices`** in the sidebar, **`Apply W/L`** in Parameters, and **`Overall (n = X, Y rejected)`** in the pinned table footer.
4. **Typography — Proportional `Segoe UI` (`tnum`) + Scientific Superscripts:**
   - Enable OpenType **`DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES`** (`'tnum'`) on `Segoe UI` (`Regular` & `Semibold`) everywhere — zero `Consolas` slashed terminal zeros.
   - Format wide-range UI numbers (`|v| >= 1e5` or `0 < |v| < 1e-3`) in clean scientific notation with real superscripts (**`7.77 × 10`<sup>`8`</sup>**, **`2.49 × 10`<sup>`−7`</sup>**, Unicode minus `−` `\xE2\x88\x92`), while keeping CSV/XLSX exports at full IEEE-754 precision.
   - Format `R²` to 4 fixed decimals (`R² 0.9998`, `R² 1.0000` — never `R² 1`), and clamp sub-`1e-12 * |mean|` floating-point roundoff SDs to `0` in UI display.
   - Render real subscripts/superscripts on every quantity and unit (`V`<sub>`TH`</sub>, `V`<sub>`on`</sub>, `µ`<sub>`sat`</sub>, `µ`<sub>`lin`</sub>, `I`<sub>`on`</sub>`/I`<sub>`off`</sub>, `ΔV`<sub>`TH`</sub>, `C`<sub>`ox`</sub>, `R`<sub>`c`</sub>`·W`, `R`<sub>`sh`</sub>, `L`<sub>`T`</sub>, `µ`<sub>`0`</sub>, `cm²/V·s`, `V`<sup>`−1`</sup>).

---

## 2. Studio color tokens

| Token / Derived Mix | Hex / RGBA | Role |
| --- | --- | --- |
| `studio-navy` | `#000F30` | `48 DIP` top bar fill; primary body/table/title ink (`18.6:1` on `#FFFFFF`) |
| `studio-blue-deep` | `#001163` | Pressed primary button; muted Reverse sweep overlay (`alpha 80` in `Both` mode, full `#001163` in `Reverse` mode) |
| `studio-blue-shade` | `#0023A4` | Hover primary button; sidebar/inline action links (`Clear`, `Apply W/L`, `Stack calc`); header range chip text |
| `studio-blue` | `#003CFF` | Top-bar `Export` CTA button; active device `3 DIP` left accent bar; primary measured curve; fit-window boundary lines (`1.4 DIP`) & vertical pill trim handles (`5×28 DIP`, `2.5 DIP` radius) |
| `studio-blue-tint` | `#5288FF` | `1.5 DIP` active input focus ring |
| `studio-blue-pale` | `#B0CBFF` | Fit-window translucent wash (`alpha 56` over `#FFFFFF`); selected table row fill (`alpha 56` over `#FFFFFF`) |
| `studio-mist` | `#CDDEE5` | Sidebar wash (`#F3F7F9`), `1 DIP` structural hairlines (`#DDE7EC`), soft row dividers (`#EBF1F4`), table header/footer tint (`#F7FAFB`), light segmented track (`#EDF2F5`) |
| `studio-crimson` | `#A51E56` | **Dashed linear fit tangent line (`1.6 DIP`) + `V`<sub>`TH`</sub> intercept dot** on white plots so the fit line stands out crisply against the `#003CFF` data curve! Also destructive `Clear` hover |
| `gray` (`#6E7785` / `#888888`) | `#737C8C` | Dashed gate-leakage `|I`<sub>`G`</sub>`|` trace; muted labels use `#000F30 @ alpha 148` (`> 5:1` contrast) |
| **OK / Auto** | Dot `#3C7C71` · Pill `#B7D1CB` / `#002E28` | `studio-teal` dot, pale fill and deep text |
| **Reviewed** | Dot `#5B59B3` · Pill `#C3C6F5` / `#342E79` | `studio-indigo` dot, pale fill and deep text |
| **Warn** | Dot `#F6C663` · Pill `#EFDBB6` / `#654900` | `studio-amber` dot, pale fill and deep text |
| **Error** | Dot `#A51E56` · Pill `#F8B5C6` / `#680031` | `studio-crimson` dot, pale fill and deep text |
| **Stepped Output / TLM Cycle** | `#003CFF`, `#0023A4`, `#144F47`, `#A51E56`, `#5B59B3`, `#654900` | Contrast-verified Studio shade/deep cycle (`>= 4.5:1` on white) |

---

## 3. Exact Zone-by-Zone Layout (`1280×800` Reference, Responsive `1024×680` to `4K`)

### A. Top Bar (`48 DIP` height, `#000F30`)
- **Left (`14 DIP` pad):** `28×28 DIP` TFT Gate & Channel tile: a white gate beside a cyan active channel on slate `#1E293B` (`6.2 DIP` radius, `1 DIP` `white @ alpha 36` border) + **`ParamEx`** (`14 px` Semibold `#FFFFFF`) + subtle session pill (`igzo_lot07.paramex` or `Unsaved session`, `white @ alpha 148` on `white @ alpha 16` rounded-5 chip).
- **Center:** Unified 3-segment pill **`[ Transfer · Output · TLM ]`** (`84×26 DIP` segments with measured mode names and counts). Selecting Transfer again returns from a capacitance companion to the device's Transfer sweep.
- **Right (`14 DIP` pad):**
  - **Open ▾** offers **Files or session…** (`Ctrl+O`) and **Folder…** (`Ctrl+Shift+O`). **Save** writes the session as `.paramex`. Save, Export and the sidebar's Clear control dim when the workspace is empty.
  - Primary **`Export`** button with white down-chevron (`28 DIP` height, `6 DIP` radius, `#003CFF` fill, `#FFFFFF` Semibold) opening a clean dropdown menu: **`Export Bundle`** · **`Export Workbook (.xlsx)`** · **`Export Results (.csv)`**. While the menu is open, Escape closes it and workspace navigation and scrolling pause. The bundle includes the workbook, Results/Summary/Diagnostics CSVs and `session.paramex`.
  - The **`?`** guide button (`24×24 DIP`) follows Export. Its header shows the running version and lets the user check for updates or restart into an installed release. Dismiss the guide with its close target, `Esc`, or the backdrop.
  - After WinHTTP downloads a release and BCrypt verifies its SHA-256, a DirectWrite-measured **Restart · vX.Y.Z** button appears immediately left of Open. Header controls retain `6 DIP` gutters and a `14 DIP` right margin. Restart is user-initiated and prompts when the workspace contains unsaved work.

### B. Left Sidebar (`256 DIP` at `1280` width, scales `240..300 DIP`; `#F3F7F9` fill, `1 DIP` `#DDE7EC` right border)
1. **Top — `Devices` List (flex height):**
   - Header (`12 DIP` pad): `Devices · N loaded` (`11.5 px` Semibold muted) on left, `Clear` (`#0023A4` Semibold, `#A51E56` on hover) on right.
   - **Single-line `34 DIP` device rows** (`8 DIP` horizontal inset, `7 DIP` radius):
     - Active row: `#FFFFFF` fill + `1 DIP` `#DDE7EC` border + `3×20 DIP` `#003CFF` left accent bar + Semibold title.
     - Left of row: `7 DIP` semantic status dot and middle-elided device or group name.
     - Right of row: Companion tags (`Out`, `C–f`, `C–V`) or a status pill (`Reviewed`, `Warn`, `Corrupt`), followed by a reserved `20 DIP` remove slot. Hover reveals its vector `×`. A blue outline and tinted fill identify the selected companion. The TLM row selects the group and refreshes its diagnostic. Its chevron independently folds the members.
   - The empty rail contains one dashed “Drop files or folder” card. Click it to browse or drop inputs anywhere in the window. Once loaded, the rail shows the device list and diagnostics.
2. **Bottom — Docked `Parameters` Property Grid (`1 DIP` `#DDE7EC` top border, `#FFFFFF @ alpha 115` dock background):**
   - Header: `Parameters · Global` (or `Parameters · Manual`) on left + `Apply W/L` link on right. A measured companion provides `Use C–f for lot` or `Use C–V for lot` in the stage.
   - **Flush `#FFFFFF` bordered property grid (`8 DIP` radius, `1 DIP` `#DDE7EC` outer border, `1 DIP` `#EBF1F4` internal cell dividers, `32 DIP` row height):**
     - *In `Transfer` & `Output`:*
       - Row 1 (2 equal cells): `W` left / right-aligned `200 µm` · `L` left / right-aligned `20 µm` (click any cell to edit inline!).
       - Row 2 shows editable areal capacitance in nF/cm². A green badge identifies a measured C–f, C–V or mixed source.
       - Footer line below grid (`11.5 px`): `V`<sub>`DS`</sub>` = −20 V` on left · `Stack calc` with disclosure chevron on right (toggles a framed `ε`<sub>`r`</sub> | `t (nm)` pair and an Apply control when devices are loaded).
     - *In `TLM`:*
       - Row 1 (2 equal cells): `V`<sub>`GS`</sub> left / `< 1 V >` step selector or inline edit · `W` left / `200 µm`. A raw member shows editable `L (µm)` in the first cell. An ungated aggregate displays a static `Ohmic` label.
       - Row 2 (2 equal cells): `C`<sub>`ox`</sub> left / `38.36 nF/cm²` · `Fallback V`<sub>`DS`</sub> left / `0.1 V` (live update, no reload!).

### C. Main Workspace (`#FFFFFF` pure canvas)

#### Mode 1: `Transfer`
1. **`44 DIP` Context Bar (`1 DIP` `#EBF1F4` bottom hairline, `18 DIP` horizontal pad):**
   - Left: Light segmented pill (`#EDF2F5` track, `#FFFFFF` active pill) **`[ Forward | Reverse | Both ]`** + vertical divider + **eye-level active-device KPI strip** (`V`<sub>`TH`</sub>, `µ`<sub>`sat`</sub> or `µ`<sub>`lin`</sub>, `SS`, `I`<sub>`on`</sub>`/I`<sub>`off`</sub>, `ΔV`<sub>`TH`</sub>).
   - Right: Show `Reset windows` when a reasoned override can be cleared in the current selection and branch. Each overridden band has its own `VT reason` or `SS reason` link. During a reason edit, a framed context bar contains the metric prompt, a separate edit field, and the Enter / Esc hint. Reviewed identifies a metric extracted using a manual window and a recorded reason.
2. **Dual Scientific Plot Stage (`~54%` height, `18 DIP` gap, `1 DIP` `#DDE7EC` bottom hairline):**
   - **Zero slider clutter below the plots!** Each plot has:
     - **`26 DIP` Plot Header:** Bold `13 px` title + inline line-swatch legend on left (`Threshold & Mobility` with `#003CFF` `√|I`<sub>`D`</sub>`|` or linear `|I`<sub>`D`</sub>`|` with green `g`<sub>`m`</sub> & `#A51E56` `Fit`; `Subthreshold & Leakage` with `#003CFF` `|I`<sub>`D`</sub>`|` & measured `#737C8C` `|I`<sub>`G`</sub>`|` when available), and a **clickable Range + R² chip** (`#F4F8FA` fill, `1 DIP` `#DDE7EC` border, `6 DIP` radius: **`−10.0 → −3.25 V | R² 0.9998`** — click left or right bound in the chip to type exact numbers!).
     - **Crisp `#FFFFFF` Plot Box (`1 DIP` `#DDE7EC` frame, `#EEF3F6` gridlines, `1–2–5` ticks with Unicode `−`):**
       - `studio-blue-pale` (`#B0CBFF @ alpha 56`) shaded fit window, `1.4 DIP` `#003CFF` vertical window guides, and **centered `5×28 DIP` rounded `#003CFF` vertical pill trim handles** for direct pointer dragging!
       - `#003CFF` (`2.0 DIP`) active curve (plus subtle `#001163 @ alpha 72` opposite-branch curve when `Both` is selected), and **`#A51E56` (`1.6 DIP` dashed) fit tangent line** (with intercept dot on `V`<sub>`TH`</sub>)!
3. **Seamless Data Grid + Pinned `Overall` Footer (remaining height):**
   - Edge-to-edge header bar (`31 DIP`, `#F7FAFB` fill, `1 DIP` `#DDE7EC` bottom border): `Device`, `V`<sub>`TH`</sub>` (V)`, `V`<sub>`on`</sub>` (V)`, `µ`<sub>`sat`</sub>` (cm²/V·s)` (or `µ`<sub>`lin`</sub> when linear), `SS (mV/dec)`, `I`<sub>`on`</sub>` (µA)`, `I`<sub>`on`</sub>`/I`<sub>`off`</sub>, `ΔV`<sub>`TH`</sub>` (V)`, `Status`.
   - Scrollable `32 DIP` rows (`1 DIP` `#EBF1F4` row hairlines, `#B0CBFF @ alpha 56` active-row fill, `2.5 DIP` `#CDDEE5` right scroll thumb when needed). Status column shows concise status pills (`Auto`, `Reviewed · <reason>`, `SS leakage-limited`, `Corrupt workbook`).
   - **Pinned `34 DIP` bottom footer row (`#F6F9FB` fill, `1 DIP` `#DDE7EC` top border):** **`Overall (n = X, Y rejected)`** showing House Standard v2 summary right underneath each metric column (`0.48 ± 0.25` for `V`<sub>`TH`</sub>/`V`<sub>`on`</sub>/`ΔV`<sub>`TH`</sub>; `0.558 ± 16.2%` CoV for `µ`/`SS`/`I`<sub>`on`</sub>; `3.98 × 10`<sup>`8`</sup>` ×1.62` GSD for `I`<sub>`on`</sub>`/I`<sub>`off`</sub>)!

#### Mode 2: `Output`
- **Context Bar:** Gate step selector pill (`All steps` or individual `V`<sub>`GS`</sub> step for window editing) + active-step KPI strip (`g`<sub>`ds`</sub>, `r`<sub>`o`</sub>, `V`<sub>`A`</sub>, `g`<sub>`ohmic`</sub>, `R`<sub>`on`</sub>) + conditional `Reset windows` and a metric-specific reason link for a reviewed window. Clicking a gate legend selects its series.
- **Plot Stage:** Wide `I`<sub>`D`</sub>` (µA)` vs. `V`<sub>`DS`</sub>` (V)` stepped family plot using the 6-color Studio cycle, `#B0CBFF` saturation window with `#003CFF` pill trim handles, `#A51E56` dashed fit line, and header range chip (`−9.0 → −6.5 V | R² 0.9952`).
- **Seamless Data Grid + `Overall` Footer:** `Device`, `V`<sub>`GS`</sub>` (V)`, `g`<sub>`ohmic`</sub>` (S)`, `R`<sub>`on`</sub>` (Ω)`, `g`<sub>`ds`</sub>` (S)`, `r`<sub>`o`</sub>` (Ω)`, `V`<sub>`A`</sub>` (V)`, `λ (V`<sup>`−1`</sup>`)`, `Status`.

#### Mode 3: `TLM`
- **Context Bar:** `[ Selected V`<sub>`GS`</sub>` | V`<sub>`GS`</sub>` Sweep ]` view pill + interactive `V`<sub>`GS`</sub> scrub track (`V`<sub>`GS`</sub>` = 1 V`) + KPI strip (`R`<sub>`c`</sub>`·W`, `R`<sub>`sh`</sub>, `2R`<sub>`c`</sub>, `L`<sub>`T`</sub>, `µ`<sub>`0`</sub>) + conditional `Reset windows`.
- **Dual Plot Stage:** Left: `R`<sub>`tot`</sub>`·W (Ω·cm)` vs. `L (µm)` points (`#003CFF`) + `#A51E56` dashed OLS line + header `R²` chip; Right: Gate-bias sweep `R`<sub>`c`</sub>`·W` (`#003CFF`) & `µ`<sub>`0`</sub> (`#144F47`) vs. `V`<sub>`GS`</sub>` (V)`.
- **Seamless Data Grid + `Overall` Footer:** `Group`, `V`<sub>`GS`</sub>` (V)`, `2R`<sub>`c`</sub>` (Ω)`, `R`<sub>`c`</sub>`/contact (Ω)`, `R`<sub>`c`</sub>`·W (Ω·cm)`, `R`<sub>`sh`</sub>` (Ω/□)`, `L`<sub>`T`</sub>` (µm)`, `µ`<sub>`0`</sub>` (cm²/V·s)`, `Status`.

---

### D. Technical Guide

The `?` opens a centered white card up to `880×576 DIP` over a translucent navy backdrop (`#000F30` at alpha 115). Allow `32 DIP` at each side and `28 DIP` above and below the card. The header contains the title, a three-segment Transfer / Output / TLM switch, and a `28×28 DIP` vector close control with a hover frame. The initial page matches the workspace mode. Clicking a guide tab or pressing `1–3` or Left / Right browses the guide independently of the workspace selection.

Inside the `24 DIP` margins, the `264 DIP` input column pairs format, column, bias, geometry and review requirements with their values. A `20 DIP` gutter separates it from the equation cards. Transfer covers saturation and linear thresholds and mobility, subthreshold swing, hysteresis, and gate capacitance from C–f, a C–V plateau or a dielectric stack. Output covers low-field conductance and the high-field fit used for resistance and Early voltage. TLM covers the width-normalized length fit and contact-free mobility across gate biases.

Each equation card has a pale `#F4F8FB` fill, a hairline border and a physical interpretation. LaTeX sets the display equations in Computer Modern. Direct2D draws their checked-in glyph outlines and rules at native resolution. Short viewports scroll the body while the header and shortcut strip stay fixed.

### E. Layout and scientific readouts

Measure text at its rendered size, including scripts. C–f plots use a logarithmic frequency axis with decade ticks. Both drag handles and typed bounds use Hz. An editable reference frequency defaults to 1000 Hz and is saved with the session. A single-frequency result has a vertical marker. C–V plots use a linear swept-bias axis. Both context bars report areal capacitance. Without a measured or fallback drain bias, Transfer displays `Auto (Sat)`. The hysteresis readout follows the active forward/reverse pair. A drawer row identifies review reasons for the selected source and sweep and distinguishes a missing file or changed source from an unreadable workbook.

## 4. Required 192 DPI Offscreen Previews (`-RenderPreviews`)

`ParamExTests.exe --render-previews <dir>` MUST render these four 192-DPI (`2560×1600 px`) Studio previews:
1. `stellar-transfer.png` — `Transfer` mode (matching the approved Split-Shell design: single-line device rows, docked 2×2 `Parameters` grid, KPI context bar, dual plots with `#003CFF` pill trim handles + `#A51E56` dashed fit lines + header range chips, scientific `× 10⁸` table, and pinned `Overall` footer).
2. `stellar-output.png` — `Output` mode (stepped `I`<sub>`D`</sub>`–V`<sub>`DS`</sub> family + `Output` table).
3. `stellar-tlm.png` — `TLM` mode (dual `R`<sub>`tot`</sub>`·W(L)` + `R`<sub>`c`</sub>`·W(V`<sub>`GS`</sub>`)` plots + `TLM` table).
4. `stellar-guide.png` — `?` Technical Guide modal open over `Transfer` mode.

The same command renders the Output and TLM guide tabs as `stellar-guide-output.png` and `stellar-guide-tlm.png`. The `stellar-compact-*` counterparts use a 1024×680 DIP viewport at 96 DPI. `stellar-compact-cf-stack.png` shows the 20 Hz–1 MHz MIM frequency sweep with its single-frequency marker and expanded stack calculator; `stellar-compact-cv.png` shows the bias plateau.
