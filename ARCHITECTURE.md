# ParamEx 2.1 Architecture

ParamEx is a portable Windows x64 scientific desktop application and CLI for thin-film transistor (TFT), contact (TLM), and gate-dielectric (C-V / C-f) characterization. Written in pure C++20 with Win32, Direct2D, DirectWrite, DirectComposition, and WIC, linking only inbox `ucrt.lib` and Windows OS DLLs.

## Hard Engineering Targets

- **Distribution:** One x64 executable. The build reports its unpacked size and verifies every PE import against the Windows inbox DLL allowlist. Zero `.NET`, zero VC++ Redistributable (`libucrt.lib` replaced by inbox `ucrt.lib`), zero WebView2, zero third-party DLLs.
- **Compile & link discipline:** MSVC `/std:c++20 /O1 /Oi /Os /Ob1 /GL /Gy /Gw /MT /EHsc /GR- /W4 /WX /utf-8 /Zc:throwingNew /Zc:threadSafeInit-` and `/LTCG /OPT:REF /OPT:ICF=10`.
- **Performance:** Cold first-frame paint **< 10 ms**; parsing + full cohort extraction of 100 multi-sweep B1500A files **< 5 ms**; interactive fit-window dragging at **120+ Hz** with zero heap churn on steady frames.
- **Non-destructive transparency:** Invalid files, missing channels, weak fits, and leakage-limited windows stay visible in session state, UI badges, and exported tables with explicit status + diagnostic reason. Nothing is silently dropped.

## One-Way Layer Topology

```mermaid
flowchart TD
    App["src/app (WinMain & CLI entry)"]
    UI["src/ui (3-zone Direct2D Studio: device rail, fit-window review, numeric results)"]
    Platform["src/platform (Win32 Window, D2D/DWrite/DComp Surface, WIC PNG, Workers, Dialogs)"]
    Physics["src/physics (C-V/C-f, Transfer Lin/Sat + SS + mu(Vg), Output, TLM, House v2 Stats)"]
    IO["src/io (Keysight B1500A EasyEXPERT CSV, TSV/CSV, ZIP+XML .xlsx, .paramex JSON)"]
    Core["src/core (Types, IEEE-754 Numerics/OLS, UTF-8, JSON, RFC 1951 Inflate/ZIP)"]

    App --> UI
    UI --> Platform
    UI --> IO
    Platform --> Core
    IO --> Physics
    Physics --> Core
    IO --> Core
```

`src/core`, `src/io`, and `src/physics` reject Windows headers at compile time. DirectWrite text layout lives in `src/platform`. The guide generator supplies equation geometry because DirectWrite lacks a TeX layout engine.

## Layer Responsibilities

### 1. `src/core` — Zero-Dependency Primitives
- `std::string` owns UTF-8 text and binary buffers. `std::vector` stores ordered samples and `std::map` keeps metadata, ZIP entries and bias groups in key order. Parsers and exporters return diagnostics as values.
- Locale-independent `binary64` parsing and formatting with `std::from_chars` and `std::to_chars`, UTF-8/UTF-16 helpers, compact JSON reader/writer preserving round-trip floats and unknown fields.
- Numerics: ordinary least squares (OLS) with $R^2$ and residual variance, through-origin fit, monotone/acquisition-order branch splitting, log-grid linear interpolation, sample median/IQR, sample SD (`ddof = 1`), and geometric standard deviation (`GSD`).
- Minimal self-contained RFC 1951 raw `DEFLATE` inflater + CRC-32 ZIP directory reader/writer for `.xlsx` ingestion and export. Windows provides no inbox raw DEFLATE ZIP-entry API for this portable layer.

### 2. `src/io` — Instrument Ingestion & `.paramex` Session
- **Keysight B1500A EasyEXPERT CSV (primary lab format):**
  - Detects `SetupTitle` preamble; extracts `SetupParameters` / `Measurement.Bias` metadata (fixed $V_\text{DS}$, $V_\text{GS}$ step, frequency, integration time, timestamp) before reading `DataName` headers and `DataValue` rows. Supports multi-block / appended sweeps in one file.
- **Delimited text (`.csv`, `.tsv`, `.txt`, `.dat`) & Excel (`.xlsx`):**
  - Scans up to 200 preamble rows for unambiguous normalized column headers (`normalizeLabel` strips bracketed units `(V)`, `[A]` and squashes separators). Ambiguous matches fail explicitly with column names rather than guessing.
  - `.xlsx` reads `xl/workbook.xml`, `xl/sharedStrings.xml`, and `xl/worksheets/sheet*.xml` via a tiny pull-scanner; supports multi-sheet workbooks plus legacy Keithley `List(*)` / `Setup(*)` TLM sheets.
- **Numeric result tables:** `tables.cpp` builds Results, Summary and Diagnostics from analysis records. Workbook and CSV exports preserve full-precision numeric cells; Summary has two-row headers, display-unit scaling, and valid/rejected device counts.
- **Session Model (`Cohort -> Substrate -> Device`):**
  - Groups measurements across four families (`CV`, `Transfer`, `Output`, `TLM`) under physical devices with shared or per-device geometry ($W$, $L$, $C_\text{i}$ source: measured `CV`, dielectric stack $\varepsilon_r/t$, or manual scalar).
  - Persists to `.paramex` JSON: relative/resolved source paths, SHA-256 file fingerprints, geometry, cohort/group labels, and **reviewed fit-window overrides** (`metric`, `branch`, `xMin`, `xMax`, `reason`).

### 3. `src/physics` — TFT, Contact & Dielectric Extraction
- **Dielectric (`CV` / `Cf`):** Extracts areal gate capacitance $C_\text{i}$ ($\text{nF/cm}^2$) from accumulation/plateau C-V or reference-frequency C-f sweeps, feeding device/cohort $C_\text{i}$ directly into Transfer and TLM.
- **Transfer (`Id`-`Vg`):**
  - Preserves acquisition order; splits double sweeps at turning points into Forward and Reverse branches with acquisition-order direction metadata.
  - **Regime check:** Automatic fits check overdrive at both ends of an on-state window. Missing drain bias defaults to saturation ELR; a user may supply a fallback bias for these sweeps. Invalid recorded bias rejects the threshold fit. When neither strict regime fits at $|V_\text{DS}| > 1\text{ V}$, a saturation fit limited only by excess overdrive is marked `Warn`.
  - **Saturation fit ($\sqrt{|I_\text{D}|} = m V_\text{G} + b$):** Extracts $V_\text{T} = -b/m$, $K$, and $\mu_\text{sat} = 2 m^2 / (C_\text{i} W/L)$, checking half-window slope consistency ($\le 10\%$ kink warning).
  - **Linear fit ($|I_\text{D}|$ vs. $V_\text{G}$):** Extracts $g_{\text{m,max}}$, $\mu_\text{lin} = |g_\text{m}| L / (W C_\text{i} |V_\text{DS}|)$, and linear $V_\text{T}$ extrapolation, restricted to on-state current fraction.
  - **Subthreshold swing:** Searches contiguous step-adaptive windows (`>= 4` points) above the leakage/off floor, from the off-state minimum toward $V_\text{T}$ (or up to 10% of peak current if the threshold is unavailable or leaves too few points). Picks the steepest slope on the first passing (decades, $R^2$) rung: (1, 0.99), (0.5, 0.98), (0.3, 0.90). The last rung is flagged `Warn`.
  - **Companion metrics & curves:** Turn-on voltage $V_\text{on}$, $I_\text{on}$ (branch max positive $|I_\text{D}|$), $I_\text{off}$, $I_\text{on}/I_\text{off}$, double-sweep log-current median hysteresis $\Delta V_\text{T}$, and continuous $\mu(V_\text{G})$ & $g_\text{m}(V_\text{G})$ curves.
  - **Window provenance:** Automatic threshold selection scores linearity plus a small voltage-width preference on the first passing $R^2$ rung. Manual windows fit all measured samples in the interval and retain the review reason, with physical warnings appended. Derived metrics keep the fit status and provenance.
- **Output (`Id`-`Vd` families):**
  - Groups distinct $V_\text{GS}$ steps from B1500A multi-step files or attached device sweeps; checks low-$|V_\text{DS}|$ ohmic linearity (contact crowding indicator) and fits high-$|V_\text{DS}|$ saturation $g_\text{ds}$, $r_\text{o} = 1/|g_\text{ds}|$, Early voltage $V_\text{A}$, and $\lambda$.
- **TLM (`Gated` & `Ohmic`):**
  - Accepts channel lengths $L$ ($\mu\text{m}$) from B1500A parameters, filename tokens (`L50`, `50um`), folder names, or inline table edits; uses leakage-guarded channel current $I_\text{ch} = \min(|I_\text{D}|, |I_\text{S}|)$ when $I_\text{S}$ is available.
  - Computes width-normalized total resistance $R_\text{tot} W(L) = m_W L + 2 R_\text{c} W$: reports $2R_\text{c}$ ($\Omega$), $R_\text{c}/\text{contact}$ ($\Omega$), width-normalized **$R_\text{c} W$** ($\Omega\cdot\text{cm}$), sheet resistance **$R_\text{sh}$** ($\Omega/\square$), transfer length **$L_\text{T}$** ($\mu\text{m}$), $R^2$, and across-$V_\text{G}$ sweep intrinsic contact-corrected mobility **$\mu_0(V_\text{G})$**.
- **House Standard v2 Cohort Statistics:**
  - All stored/exported statistics are strictly numeric (never `mean ± std` text strings): `Mean`, sample `SD` (`ddof = 1`), valid `n`, **`CoV (%)`** strictly on ratio-scale metrics ($\mu_\text{sat}, \mu_\text{lin}, \mu_0, SS, K, I_\text{on}, C_\text{i}, R_\text{c} W, R_\text{sh}$), **`GSD`** ($\exp(\text{SD}(\ln x))$) on log-scale metrics ($I_\text{off}, I_\text{on}/I_\text{off}$), and **`Mean`/`SD` only** (blank spread) on offset/signed metrics ($V_\text{T}, V_\text{on}, \Delta V_\text{T}$).

### 4. `src/platform` & `src/ui` — Modern Direct2D / DirectComposition Studio

- The platform validates UTF-8 paths before constructing native wide `std::filesystem::path` values. Session paths use forward slashes and retain absolute paths across drives or UNC shares.
- Interactive launches install and forward their arguments to `%LOCALAPPDATA%\Programs\ParamEx\ParamEx.exe`, which owns the Start Menu shortcut and per-user `.paramex` association.
  `--portable`, build checkouts and the batch CLI skip installation. If the per-user home is unavailable, Studio opens in place.
- Interactive Studio schedules release checks on a cancellable worker separate from measurement I/O. Inbox WinHTTP fetches bounded HTTPS responses from the ParamEx GitHub release. The updater matches the tag and asset URL, then checks the executable's size, PE prefix and BCrypt SHA-256 against the release digest or the exact entry in `SHA256SUMS.txt`. It flushes a sibling `.new` file, renames the running executable to `.old`, and restores it if the final rename fails. Interactive startup cleans up stale siblings. The CLI and preview renderer never schedule checks.
- **Surface & Palette:** Premultiplied-alpha DirectComposition + Direct2D swap chain (layered fallback when composition is unavailable), per-monitor DPI v2 scaling, precision-instrument palette, zero flicker on resize (`SWP_NOREDRAW` + synchronous commit).
- **Split-Shell Studio Layout:**
  1. **Left Device Rail & Parameters Inspector:** Collapsible TLM group/device list, companion measurement tags (`C–f`, `C–V`, `Out`), status pills (`Auto`, `Reviewed`, `Warn`, `Corrupt`), empty-state drop target, and device/global geometry ($W, L, C_{\mathrm{ox}}$ with `C–f`/`C–V` link or dielectric stack calculator).
  2. **Center Canvas (3 instant modes — keys `1`, `2`, `3`):**
     - **1 · Transfer:** Review forward/reverse transfer fits or inspect a selected `C–f` / `C–V` dielectric sweep.
     - **2 · Output:** Select a gate bias to review drain sweeps and ohmic/saturation fits.
     - **3 · TLM:** Inspect width-normalized resistance against length or compare contact parameters across gate biases.
  3. **Bottom Summary Drawer:** Scrollable device/sweep metric table with a pinned House Standard v2 `Overall` cohort summary row.
- **Keyboard-First Controls:** `J`/`K` or `Up`/`Down` step devices, `1`/`2`/`3` switch canvas mode (or Technical Guide tab), `F`/`B` switch sweep branch, `Ctrl+O` open files/session, `Ctrl+Shift+O` open folder, `Ctrl+S` save `.paramex`, `Ctrl+E` export bundle.
- **Headless CLI & Test/Preview Modes:**
  - `ParamEx.exe --extract <input...> --out <dir>` writes the same numeric workbook, CSV tables and session as Studio's Export Bundle.
  - `ParamExTests.exe --render-previews <dir>` renders deterministic 96 and 192 DPI Studio snapshots covering Transfer, Output, TLM, C–V/C–f, compact layouts, and all Technical Guide LaTeX pages.
