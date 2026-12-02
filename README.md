# ParamEx 2.1

ParamEx is a Windows 10/11 x64 desktop studio and batch extractor for thin-film transistor, contact-resistance and dielectric measurements. The native C++20 executable uses Direct2D, DirectWrite and DirectComposition and needs only Windows inbox DLLs. The unpacked `dist\ParamEx.exe` has a strict **350 KiB** size limit.

## From instrument export to results

1. Run `dist\ParamEx.exe`. Drop files or a measurement folder onto the window, or use **Open ▾** (**Ctrl+O** for files or a `.paramex` session, **Ctrl+Shift+O** for a folder). ParamEx reads Keysight B1500A EasyEXPERT CSV, ordinary CSV/TSV and Excel workbooks, including paired Setup/List sheets.
2. Choose **Transfer**, **Output** or **TLM**. Select a device or group in the sidebar and edit its **Parameters**. Plots and results switch together. Drag a plot handle or click a range endpoint, then enter a reason to save a reviewed window.
3. Compare measurements in the results grid and its pinned **Overall** row. **Ctrl+S** saves the session, including source fingerprints, geometry and reviews. **Ctrl+E** exports `results.xlsx`, `Results.csv`, `Summary.csv`, `Diagnostics.csv` and `session.paramex` together. To export only the workbook or the Results CSV, use **Export ▾**.


### Studio installation and updates

Opening a downloaded Studio installs it for your account at `%LOCALAPPDATA%\Programs\ParamEx\ParamEx.exe`, adds **ParamEx** to the Start Menu, and registers `.paramex` sessions to open in Studio.
Use `--portable` to run in place. Batch extraction and builds launched from a developer checkout also run in place.

Studio checks the ParamEx GitHub releases shortly after launch and every six hours. You can also open **? → Check for updates**. Studio downloads the Windows x64 executable over HTTPS with WinHTTP and verifies its SHA-256 with BCrypt before installing it beside the running copy. Installation requires write access to the executable's folder.

Keep working until your next launch, or select **Restart · vX.Y.Z** to use the update immediately. Restart reopens your last opened or saved `.paramex` file. If you have unsaved measurements or edits, choose **Cancel** and save them first. Batch extraction runs offline.

### Characterization

- **C–f / C–V** extracts specific gate capacitance from a quasi-static C–f frequency sweep (at $f_{\mathrm{ref}}$ or a reviewed plateau window) or a C–V accumulation plateau. A measured capacitance can supply the cohort's mobility calculation.
- **Transfer** separates forward and reverse sweeps, checks the drain-bias regime and fits threshold voltage, linear or saturation mobility, and leakage-qualified subthreshold swing.
- **Output** groups drain sweeps by gate bias and fits low- and high-field conductance.
- **TLM** fits width-normalized resistance against channel length at common gate biases to obtain sheet resistance, contact resistance and transfer length.

The House Standard v2 workbook and CSV tables contain full-precision numeric results, fit windows, review reasons and diagnostics. The summary averages repeated measurements per device first. For each metric, `n` counts devices with a usable value and `n_rejected` counts devices whose reported values were all unusable.

### Keyboard

Open **?** for workspace-specific input contracts, LaTeX extraction equations and shortcuts. **1–3** select Transfer, Output and TLM, respectively. **J/K** or **↓/↑** step through devices. **F/B** select the forward or reverse transfer branch.

## Batch extraction

From Command Prompt, use `start /wait` to collect the desktop executable's exit code. Pass one or more files, a folder, or a saved session.

```bat
start /wait "" dist\ParamEx.exe --extract "data\run 01" --out "results\run 01"
echo %ERRORLEVEL%
```

Exit code **0** means extraction completed cleanly. **2** means the bundle was written with diagnostics or failed fits. Inspect `Results.csv` and `Diagnostics.csv` for details. **1** indicates a usage, loading or export failure.

## Build and verify

Run from the repository root with the x64 MSVC toolchain and Windows SDK selected by `build\toolchain.ps1`.

```powershell
powershell -ExecutionPolicy Bypass -File build\build-cpp.ps1
powershell -ExecutionPolicy Bypass -File build\build-cpp.ps1 -RenderPreviews obj\previews
```

Both commands compile with `/W4 /WX`, run the native tests, check PE imports and enforce the unpacked executable limit of 350 KiB. The second also writes eight deterministic Studio previews at 192 DPI covering Transfer, Output, TLM, compact C–f/Transfer layouts, and the three Technical Guide pages.
