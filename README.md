# PDF Viewer for Windows

**1.0.0-preview.2 · Windows 11 x64 · English interface**

**[Download the portable ZIP](https://github.com/OsamaRadwan/pdf-viewer/releases/download/v1.0.0-preview.2/PDFViewer-1.0.0-preview.2-win-x64.zip)** · [Download page](https://osamaradwan.github.io/pdf-viewer/) · [Release notes and source](https://github.com/OsamaRadwan/pdf-viewer/releases/tag/v1.0.0-preview.2) · [SHA-256 checksums](https://github.com/OsamaRadwan/pdf-viewer/releases/download/v1.0.0-preview.2/SHA256SUMS.txt)

A portable, read-only PDF viewer built with C++20, Win32 and PDFium. It opens one document per process. Local reading works offline, with no account, tray application, automatic updater or document index.

![Dark mode with search and page thumbnails in a sample field guide](docs/reader.png)

## Follow the Windows app theme

The viewer picks up Light or Dark from **Settings → Personalization → Colors**. In Custom mode it follows the **default app mode**. The taskbar can use a different color. Changing the app mode updates open viewer windows and dialogs without closing the document or losing the search result. Windows contrast themes take priority. There is no separate theme preference or background polling.

Pages, thumbnails and printouts retain the document colors. Windows controls system file pickers, print dialogs and printer properties, which may look different. [View the same page in light mode](docs/reader-light.png).

## Start reading

Extract the entire `PDFViewer-1.0.0-preview.2-win-x64.zip` archive. Keep `pdfium.dll` beside `PDFViewer.exe` and run the executable. Press **Ctrl+O**, drop one PDF into the window, or use Windows **Open with**. The viewer also accepts a single quoted path.

```powershell
.\PDFViewer.exe "D:\Reading files\دليل المدينة.pdf"
```

Use **F4** for thumbnails and bookmarks, **Ctrl+F** for search, and **F1** for the keyboard guide. **Edit → Current Page Text** opens a read-only, selectable view of the page's text layer. **File → Save Copy** preserves the exact open version of the PDF, including its encryption. The Windows print dialog includes a **PDF scaling** tab.

Read the [quick guide](GUIDE.txt) for shortcuts, settings, print behavior and limits. The viewer leaves Windows file associations unchanged.

## Build from the source ZIP

For a byte-for-byte rebuild of Preview 2, start from the [published source ZIP](https://github.com/OsamaRadwan/pdf-viewer/releases/download/v1.0.0-preview.2/PDFViewer-1.0.0-preview.2-source.zip) or [release tag](https://github.com/OsamaRadwan/pdf-viewer/tree/v1.0.0-preview.2). The main branch also contains the download website and newer documentation.

Use a writable directory on Windows 11 x64, PowerShell, and the Windows `curl.exe` and `tar.exe` commands. The tested environment used PowerShell 7.7.0. In the extracted source folder run the following commands.

```powershell
.\build.ps1
.\dist\PDFViewer.exe
.\build.ps1 package
Get-Content .\SHA256SUMS.txt
```

The first build downloads the [pinned compiler and PDFium archive](docs/DEPENDENCIES.md) over HTTPS, checks SHA-256 before extraction and builds in `.build`. It needs no machine-wide installation. Use `.\build.ps1 prepare` to fetch dependencies alone or `.\build.ps1 app -Jobs 2` to limit parallel compilation. An offline rebuild works with both verified archives in `.build`. Start from a fresh source extraction to exclude old objects when changing toolchains.

The `app` target builds the executable and copies the DLL into `dist`. The `package` target also stages the guide and notices, checks the size limits, then writes the portable ZIP, the source ZIP and `SHA256SUMS.txt` at the project root. Distribute the complete portable ZIP. This preview is unsigned.

## Run the checks

Python is only used to generate test PDFs and compare outputs. The tested versions are Python 3.12.16, the [pinned Python packages](tests/requirements.txt), and Poppler `pdftoppm.exe` 26.11.0 for independent comparisons. Fixture generation uses Windows Arial. Allow space for the 249 MiB image-only test PDF and generated print files. Keep the machine idle during performance measurements.

```powershell
python -m venv .build\venv
$python = (Resolve-Path .build\venv\Scripts\python.exe).Path
& $python -m pip install -r tests\requirements.txt
.\tools\test.ps1 -Python $python
```

With **Microsoft Print to PDF** enabled and `pdftoppm.exe` on PATH, run the print and performance checks. All print jobs explicitly name the Windows PDF driver and write local files under `.build`. The print-dialog test changes a scaling choice, then cancels the dialog.

```powershell
.\tools\test.ps1 -Python $python -WithPrint -Benchmark -FreshFiles
```

The base suite checks live theme changes, keyboard navigation, clipboard text, UI Automation and the shell open command. It isolates the Windows app color preference and shell class within the test process. The UI tests use temporary profiles and a separate desktop. The clipboard test additionally requires a noninteractive window station.

- `-FreshFiles` measures 220 launches using new, unbuffered file copies. It writes about 1.88 GB cumulatively and deletes the copies between runs. System caches remain enabled.
- `-InspectPrinters` reads capabilities and checks printable areas on installed Microsoft IPP Class Driver queues. It sends no jobs. Drivers may contact printers and take time to respond.
- `-Explorer` opens a temporary folder in the interactive Windows session, checks the selected PDF and closes the new test window. Use it when Explorer is available.
- `-Endurance` adds 250 open, select and close cycles. Each cycle switches the app theme while the last page’s text is selected and checks the selection, memory reservations and cache cleanup.
- `-ReuseFixtures` skips generation when a complete local corpus is present.

Test failures return an error. Logs appear in `.build\final`, measurement CSVs in `.build\bench`, `.build\bench-fresh` and `.build\bench-navigation`, and comparisons in `.build\comparison.json`. The [validation report](docs/VALIDATION.md) lists results and remaining checks.

Recalculate the recorded startup, input, navigation, memory and idle results with just the Python standard library.

```powershell
python tests\metrics.py docs\results --feedback docs\results\feedback.csv --navigation docs\results\navigation.csv --fresh docs\results\fresh.csv
```

### Controlled cold measurements

The optional [reference test](tools/reference.ps1) runs one timed launch per Windows boot. It never restarts the computer or schedules tasks. On the development PC, after generating the fixtures and packaging this version, run `.\tools\reference.ps1 -Action Stage`. Copy the new `.build\reference` folder, including its `.build` subdirectory, to a dedicated Windows 11 x64 test PC. It contains the extracted portable ZIP, a standalone native test program, the ten ordinary PDFs and the test script. The target needs no compiler, Python or PDF tools.

1. On the test PC run `.\tools\reference.ps1 -Action Trial` from the kit folder. This checks the executable, Unicode path, process exit and file hashes. It contributes no timing result.
2. For each measurement, restart the test PC and wait the same settling interval. Keep the power profile, background load and antivirus configuration consistent. Record these conditions and the actual Windows build, hardware and display. Avoid opening the viewer, the PDFs or the kit in Explorer before timing.
3. From the kit folder run `.\tools\reference.ps1 -Action Measure` once. The harness opens the next case without a warm-up. The script validates input hashes after exit. It retains a marker for every attempted launch, including failures. It refuses another launch on that boot.
4. After 20 rounds of all eleven cases, run `.\tools\reference.ps1 -Action Summary`. This checks for a consistent series of 220 samples with distinct boots and reports nearest-rank median and p95. Review the raw records in `results` alongside the environment log before accepting any cold-start claim.

## Where to change the code

| Files under `src` | Responsibility |
|---|---|
| `main.cpp`, `window.cpp`, `commands.cpp`, `dialogs.cpp`, `ui.h` | Native window, keyboard focus, menus, controls and dialogs |
| `theme.*` | Windows app mode, contrast colors, caption and control styles, menu drawing and keyboard access |
| `session.cpp`, `worker.*` | Opening, staged replacement, generation checks, queueing, cancellation and thread ownership |
| `engine.*` | All PDFium access, form appearances, clipping, text, search, destinations and document metadata |
| `core.*`, `canvas.cpp` | Geometry, transforms, caches, page presentation, selection, pointer handling and scrolling |
| `storage.*`, `printing.*` | Stable read-only file, byte-preserving copy, preferences, print sizing and band submission |

The engine thread owns all PDFium handles. The UI receives copied metadata and pixel buffers. A temporary I/O thread can save or spool while the engine supplies print bands. The viewer uses a 64 MiB page cache, an 8 MiB thumbnail cache, and separate 16 MiB allowances for text and in-flight raster buffers. PDFium and Windows can make other allocations.

## Compatibility and privacy

- Local and Windows-accessible files up to 2 GiB. Windows may contact a server for a network path. Only an explicit click on a validated HTTP or HTTPS link requests a browser.
- No editing, form input, signature verification, JavaScript, XFA, attachment launching, OCR or automatic recovery. Image-only pages remain viewable and printable when permitted.
- Preferences live in `%LOCALAPPDATA%\LightweightPDFViewer\settings.dat`. Recent files and last-page restoration are separate opt-ins. Either can save up to 20 paths. The viewer does not maintain a disk cache of text, images or decrypted documents.
- PDFium is hosted inside the viewer process. A parser fault can terminate the window. Cancellation waits for native operations to return. The viewer provides no sandbox.
- The portable ZIP includes the exact third-party notices supplied with PDFium plus the MinGW-w64 and GCC runtime notices. See [dependency records](docs/DEPENDENCIES.md).
