# Validation report · PDF Viewer 1.0.0-preview.2

**15 December 2026 · Windows 11 x64 · Manual and reference-machine checks remain**

The Windows x64 release build opened and rendered the first and last pages of all **24 valid generated PDFs**. All **32 original test files** retained their recorded SHA-256 values through the suite. The fixture manifest regenerated identically in a second build on this host. The Word implementation plan was left unchanged. No user PDFs were used for testing.

The [corpus record](results/corpus.json) includes exact names, byte lengths, page counts, expected behavior and SHA-256 for every file. There are 10 ordinary files, 8 mixed files, 6 stress files, 7 negative cases and 1 text allocation case. Temporary lock, replacement, alias and oversize cases are constructed at run time. These results cover the supplied tests. They do not establish compatibility with every PDF, physical printer or assistive technology.

## Test environment and boundaries

- Dell Latitude 5540, Intel Core i7-1355U with 10 cores and 12 logical processors, 25,439,191,040 bytes of physical memory, Samsung PM9B1 512 GB NVMe storage, Intel Iris Xe graphics.
- Windows 11 Enterprise 25H2, build 26200.9974, x64. Two 1920 × 1080 displays reported 96 and 120 DPI. Automated viewer checks used a private desktop and temporary settings directories. The shell and Explorer checks used the interactive session.
- The plan's four-core, 8 GiB reference system was unavailable. Ambient load, power and antivirus configuration were left alone. The system was not rebooted and its file caches were not flushed.
- **Cold-start results remain open.** The [reference procedure](../README.md#controlled-cold-measurements) uses the same timing endpoints and a separate test program. On a dedicated PC, restart Windows and wait a fixed settling interval before one launch. Repeat independently 20 times per case without pre-opening the binary or PDFs. Record power, antivirus and background load. The cold p95 targets are 1,000 ms empty and 2,000 ms for each ordinary document.
- GUI checks use the release window, message handlers, engine, storage, print and rendering objects in a native test harness. Accessibility, shell, startup, ordinary reading, idle and stress measurements launch the actual portable executable. [Build and dependency information](DEPENDENCIES.md) covers the prebuilt PDFium binary, compiler and packaging.

## Windows appearance and interaction

The viewer started in the host’s dark app mode. Compare the same search result in [dark mode](reader.png) and [light mode](reader-light.png). These captures show the client area. The title bar and menus were checked separately.

- **Following Windows.** The [theme tests](results/theme.log) used a [process-private registry hive](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regloadappkeyw) to change the app and taskbar settings independently. The app preference won in both combinations. Missing or invalid values selected light. Windows color and theme notifications refreshed open windows, menus and a modal dialog. Both title-bar flags were read back from the Desktop Window Manager.
- **Reading continuity.** The test compared all 278,400 visible page pixels including the search highlight, with zero differences. Fifty changes retained the page, raster cache, selection, active search, keyboard focus and fullscreen state. The GDI object count stayed at 78. Normal text and accent pairs tested in both palettes met a 4.5 to 1 contrast ratio. The contrast-mode test checked the system color mapping and standard menu drawing with the current palette. Switching the actual Windows contrast theme remains a manual check.
- **Multiple displays.** A live window crossed from 100% to 125% scaling and back. Viewport bounds, text selection and link targets remained correct through resizing and theme changes. Additional [layout tests](results/full.log) cover 100%, 150%, 200% and 300% scaling and a 3840 × 2160 window.
- **Accessibility.** [Windows UI Automation](results/access.log) found named menus, the keyboard-focusable document pane, toolbar, search controls, thumbnails, bookmark tree and dialogs. The test triggered navigation and checked ten individual Match case toggles against the native checkbox state. One change arrived asynchronously. The test waits for each requested state before proceeding. Speech output still needs a live Narrator session.
- **Corrections.** The preview fixes dark field hints, menu sizing and redraw on DPI changes, dialog icon backgrounds, the document pane’s accessibility role and focus reporting, and the enabled states of print and copy controls on restricted PDFs. [Keyboard and pointer tests](results/keys.log) cover focus order, navigation, zoom, selection and link hit testing.

## Performance

### Warm startup and first useful page

Each row has one unrecorded warm-up followed by **30 new viewer processes**. Timing begins before dispatching `CreateProcessW`. The harness waits for the initial message loop and controls. For documents it also waits for the title matching the file, visible canvas and page position. The application commits that title only after producing a preview. The harness checks a synchronous message round trip and requests an immediate redraw. Timing excludes compositor scanout and later high-resolution tiles. No resident viewer is preloaded.

All percentiles use nearest rank, the sorted observation at `ceil(p × n)` with one-based indexing. For 30 observations the median is observation 15 and p95 is observation 29. [Raw warm startup data](results/startup.csv) records launch times and memory per process. Values below are milliseconds.

| Case | Pages | Median ms | p95 ms | p95 target ms |
|---|---:|---:|---:|---:|
| Empty | — | 77.97 | 113.42 | 500 |
| o01 | 1 | 101.03 | 123.15 | 1,000 |
| o02 · Arabic filename | 2 | 110.29 | 181.75 | 1,000 |
| o03 | 3 | 116.96 | 183.60 | 1,000 |
| o04 | 5 | 105.53 | 153.55 | 1,000 |
| o05 | 8 | 108.68 | 160.09 | 1,000 |
| o06 | 12 | 101.43 | 132.55 | 1,000 |
| o07 | 20 | 101.92 | 129.52 | 1,000 |
| o08 | 30 | 109.47 | 159.37 | 1,000 |
| o09 | 64 | 106.95 | 139.32 | 1,000 |
| o10 | 100 | 100.32 | 139.41 | 1,000 |

### Startup with new file copies

For each of [220 launches](results/fresh.csv), the harness made new copies of the executable, DLL and applicable PDF using [CopyFile2 with unbuffered I/O](https://learn.microsoft.com/en-us/windows/desktop/api/winbase/ns-winbase-copyfile2_extended_parameters). It used a fresh settings directory, kept the input names constant and checked file identities using metadata only. The timer used the same endpoints as the warm test. After each exit it checked the copies byte for byte and removed them. The [launch log](results/fresh.log) accounts for 640 distinct file identities.

Each case has 20 runs, with p95 at observation 19. The last column gives the plan’s controlled cold target for context. Windows components, prefetching, storage caches, antivirus and machine load were uncontrolled. These observations cannot establish cold performance.

| Case | Pages | Median ms | p95 ms | Cold reference ms |
|---|---:|---:|---:|---:|
| Empty | — | 666.25 | 803.33 | 1,000 |
| o01 | 1 | 761.43 | 862.99 | 2,000 |
| o02 · Arabic filename | 2 | 760.15 | 854.41 | 2,000 |
| o03 | 3 | 853.58 | 957.41 | 2,000 |
| o04 | 5 | 787.34 | 858.43 | 2,000 |
| o05 | 8 | 875.04 | 962.48 | 2,000 |
| o06 | 12 | 747.70 | 941.59 | 2,000 |
| o07 | 20 | 385.47 | 483.16 | 2,000 |
| o08 | 30 | 363.10 | 446.28 | 2,000 |
| o09 | 64 | 395.64 | 493.52 | 2,000 |
| o10 | 100 | 391.27 | 437.36 | 2,000 |

### Input feedback

The UI harness posts a Tab key while each operation is pending. It times message dispatch through the focus change and synchronous repaint of the focused control. Open, render and search use o07. The print probes run during a single four-page job on Microsoft Print to PDF. These are queue-to-paint samples, excluding physical input, display latency, and time until the background work completes. The [120 individual samples](results/feedback.csv) are independent of the [command and message round trips](results/response.csv) collected during the black-box scenarios.

| Operation | Samples | Median ms | p95 ms | Maximum ms |
|---|---:|---:|---:|---:|
| Opening | 30 | 1.92 | 12.38 | 15.89 |
| Rendering | 30 | 1.82 | 5.21 | 5.38 |
| Searching | 30 | 2.77 | 6.17 | 16.99 |
| Printing | 30 | 2.25 | 6.86 | 7.29 |

Each observed p95 was below 100 ms. A blocked printer driver or a native decoder without cancellation checkpoints may behave differently.

### Thumbnail scroll delay

During development of preview.1, a diagnostic run found a delay when Next selected page 5, the first partly clipped thumbnail in this window. The [30 paired baseline runs](results/navigation-before.csv) measured 369.60 ms at p95 for that command. Updating the native list viewport and selection together, then redrawing once, brought the [immediate retest](results/navigation-after.csv) to 8.01 ms at p95. The same cache and response targets apply to preview.2.

The [release rerun](results/navigation.csv) repeated 30 traversals of pages 2–9 with thumbnails open and 30 with them closed. The page 5 command with thumbnails took 7.54 ms at p95. The largest per-transition p95 including a synchronous redraw across all 16 combinations was 17.01 ms. The [recalculated metrics](results/metrics.log) show each transition separately.

### Memory and idle

The [memory counters](results/memory.csv) report private committed bytes (`PrivateUsage`), working set, peak process commit (`PeakPagefileUsage`) and peak working set separately. One MiB equals 1,048,576 bytes. Each scenario is one instrumented traversal. CPU measures process kernel plus user time over 30 settled seconds as a percentage of one logical processor. A negative idle value in the CSV means no idle interval was sampled.

The ordinary scenario opens o07, traverses all 20 pages, changes zoom twice, finds “Observation 0010” by wrapping from page 20, then settles for five seconds. It runs in separate processes with the sidebar closed and open. Stress cases open thumbnails, jump to the last page, fit width, rotate and return to the first page. The long document is searched through page 2,000. The large scan traverses all 31 sheets. The 200-inch poster is zoomed to 800%.

| Scenario | Private MiB | Working set MiB | Peak private MiB | Peak working set MiB | Idle CPU |
|---|---:|---:|---:|---:|---:|
| Empty | 5.45 | 32.81 | 5.48 | 32.82 | 0.0521% |
| Ordinary reading | 48.16 | 77.05 | 48.21 | 77.05 | — |
| After 30 s idle | 48.13 | 77.05 | 48.21 | 77.07 | 0.0521% |
| Reading with thumbnails | 44.24 | 73.07 | 44.24 | 73.07 | — |
| s01 · 2,000 pages | 42.81 | 71.36 | 42.82 | 71.37 | — |
| s02 · 248.79 MiB scan | 103.71 | 131.31 | 152.86 | 180.32 | — |
| s03 · 200-inch poster | 26.31 | 55.11 | 26.32 | 55.11 | — |
| s04 · 300 alternating sizes | 38.64 | 67.36 | 38.64 | 67.36 | — |
| s05 · Dense vectors | 37.93 | 65.95 | 38.37 | 66.30 | — |
| s06 · Unusual font mapping | 19.18 | 47.89 | 19.18 | 47.89 | — |

The host targets are 35 MiB private when empty, 150 MiB after ordinary reading, 384 MiB peak on each stress file, and under 0.1% of a logical processor during settled idle. A [separate replacement test](results/feedback.log) read nine pages of the large scan and switched to the 2,000-page document. Peak process commit across that session including the earlier feedback tests was **102.65 MiB**. Peak working set was **149.16 MiB**.

### Reuse and shutdown

After five warm-up cycles, each of 50 measured cycles opens o07, jumps to the last page, selects its text, closes, and waits until the worker is idle. The harness verifies the document and page cache were released, with zero outstanding tracked raster and text reservations.

| Test | Private at baseline | Private after 50 | Change | Handles | GDI objects |
|---|---:|---:|---:|---:|---:|
| [Isolated reuse](results/reuse.log) | 12,238,848 B | 11,436,032 B | -0.77 MiB | 409 → 410 | 65 → 63 |
| [After UI and print tests](results/full.log) | 14,077,952 B | 14,143,488 B | +0.06 MiB | 551 → 551 | 72 → 72 |

Both trials finished within the 10 MiB allowance. The isolated trial ended with one additional handle, first recorded at cycle 40. The second trial stayed at 551 handles throughout the measured cycles. The [process harness](results/benchmark.log) checked independent New Window behavior, empty second-window state and clean exit. With history off, the generated test profile contained a single 48-byte viewer settings file.

To check whether the extra handle reflected continuing growth, a further [250-cycle run](results/endurance.log) changed between light and dark on every open document. Each cycle confirmed the final page and its text selection survived the switch, then checked cache and allocation release on close. Handles went from 409 to 410, then down to 407 by cycle 160 and stayed there. GDI objects fell from 67 to 65. Private memory ended at 9,699,328 bytes, 0.16 MiB above the 9,527,296-byte baseline.

### Package verification

| File or check | Result |
|---|---|
| Portable ZIP | 4,349,864 bytes (4.15 MiB) against 25 MiB |
| Extracted runtime | 8,685,928 bytes (8.28 MiB) in 28 files against 50 MiB |
| Portable ZIP SHA-256 | `b4d4a74b535c5022918471f13ad43e38b7458115ae2b0cc9f71ec78ec5265e04` |
| Executable SHA-256 | `7a17f695e6e3df1c0263d8e8ef3f09c460ddec51d3398a3634a4732ffcee5034` |
| [Launch from extracted ZIP](results/smoke.log) | Two empty and two sample-document launches from a separate directory containing spaces, with only Windows and System32 on the test process’s PATH. All closed normally. These four smoke checks are excluded from the warm sample set. |
| Offline source rebuild | Built in a fresh directory with only the two verified dependency archives in the build cache. SHA-256 matched for all 28 portable files and for both regenerated ZIPs on the same host. |

The launch test ran on the build host. Deployment on a fresh Windows installation remains open. A separate [reference kit trial](results/reference.log) verified a single launch of the two-page Arabic filename, post-launch hashes, refusal of a second launch on the same boot and rejection of an incomplete series. No trial time counts as a controlled cold measurement. See [the dependency inventory](DEPENDENCIES.md) for per-file contributions, hashes and provenance. The [source build instructions](../README.md) describe the development suite and recalculation of the recorded CSV results.


## Acceptance checks

The following matrix maps the implementation plan to observable checks. **Partial** means the code is present but the full acceptance condition still requires another environment or a live interaction.

| ID | Coverage | Evidence and limits |
|---|---|---|
| A01 · F01–F02 | Partial | [Native picker, cancel and Arabic filename](results/picker.log), quoted process launch, Unicode drop, password retry and cancel, invalid replacement, locked file, unsupported handler and 2 GiB + 1 rejection. The [Windows shell open verb](results/shell.log) launched the expected executable and loaded the correct two-page file using a private class. Explorer’s Open with chooser appeared, but dismissed before the final Just once selection. The default PDF association stayed unchanged. |
| A02 · F03 | Passed on corpus | [Independent reference comparison](results/comparison.json), form value and checkbox regions, stamp, transparency, embedded Arabic glyphs, cropped pages and intrinsically rotated sizes. An appearance does not establish signature validity. |
| A03 · F04–F07 | Passed in harness | [Transforms and history](results/native.log), [real window controls](results/full.log) and [keyboard and pointer tests](results/keys.log). Includes page entry, fit, high zoom, fullscreen, dragging with the Hand Tool and Ctrl+wheel zoom around an off-center pointer. Selection and link hit testing passed across four rotations and simulated DPI changes. Monitor-specific tests remain under A09. |
| A04 · F08–F09, F13 | Passed on corpus | Bidirectional wrapping and no-match status, mixed scan and text, selection on a cropped page, case matching, [Arabic clipboard and original capitalization](results/clipboard.log), stale search replacement, restricted copying and native page-text dialog. |
| A05 · F10–F12 | Passed on corpus | On-demand outline branches and cycle detection, 2,000-page navigation, virtual thumbnail list, and internal link followed by Back. HTTP/HTTPS parsing and rejected actions were tested without launching a browser. |
| A06 · F14 | Partial | Windows print options and cancellation were exercised. Microsoft Print to PDF received all pages, one selected page, overlapping ranges, mixed orientations, Fit and Actual Size. The harness sent two application-managed copies. [Two IPP drivers](results/drivers.log) reported printable areas used for layout tests. Physical output, actual margins on paper, driver-managed copies, collation and duplex remain unverified. |
| A07 · F15 | Passed in file tests | [Byte-for-byte checks](results/native.log) include the encrypted copy, locked source, same path, hard link, rename, replacement, deletion, concurrent reads and cancellation. Low space was simulated by injecting a disk-full error after actual writes. A reader denied the final rename, and a substitute destination survived a long copy. All fixture hashes matched after viewing and printing. |
| A08 · F16 | Passed in harness | Repeated scroll, zoom, search, replacement and close. Failed reload retains the old view. Shorter replacement clamps the page. Document, view and search generations reject obsolete work. Both reuse trials completed. A slow native call can delay cancellation. |
| A09 · Controls and DPI | Partial | [Keyboard and pointer](results/keys.log), [UI Automation](results/access.log), [mixed-DPI monitor movement](results/theme.log), minimum-width layout, simulated 100–300% scaling and a 3840 × 2160 window passed. Live Narrator, a live Windows contrast theme and a physical 4K display remain open. |
| A10 · Resource and packaging | Partial | [Host benchmark](results/benchmark.log), [fresh file launches](results/fresh.log), binary imports, package accounting, independent-process exit and cache teardown. Controlled cold launches, a four-core 8 GiB reference PC and a clean Windows 11 runtime without development tools remain open. |
| A11 · F17–F19 | Passed on host | File title, author, path copy, independent process, opt-in history, last page, history clearing, 20 entries, 64 KiB, concurrent writers, corrupt recovery and half-million-character selection failure. [Show in Folder](results/explorer.log) opened a new Explorer view and selected exactly the requested Arabic PDF beside another file. The test closed only the new view. |

### Visual comparison and print evidence

[The comparison script](../tests/verify.py) rasterizes the original documents and printed sheets independently with Poppler 26.11.0. For seven display comparisons and four print-to-source comparisons it applies a 0.8-pixel Gaussian blur, then measures the mean absolute RGB channel difference on a 0–255 scale. The project check requires a value below 6. It additionally checks for ink or color at designated glyph, form, checkbox, transparency and annotation locations. These sample comparisons allow edge antialiasing differences. They cannot detect every possible rendering defect.

The [visual log](results/visual.log) records each result. The all-pages print contains five sheets. Page 4 alone and the three sheets from overlapping ranges are also compared against their corresponding all-pages output with a 0.2 threshold. The low-resolution case checks image width against a 150 DPI cap for the 8.5-inch source. The worker test prints an unrotated form during a simultaneous view zoom and rotation. Cancellation stops band generation and the direct abort test produces no nonempty PDF. Previously spooled pages can still be produced by a driver.

The [printer information checks](results/drivers.log) queried two installed Microsoft IPP Class Driver queues at 300 DPI. On 2550 × 3300 pixel paper, one reported a 2446 × 3196 pixel area inset 52 pixels on each edge. The other reported 2448 × 3198 with a 51-pixel inset. Both passed Fit and Actual Size calculations. No job was sent to either queue.

### Coverage limits and design decisions

- The viewer uses the pinned prebuilt PDFium DLL from the [dependency record](DEPENDENCIES.md). Rebuilding the browser project's engine from source was outside this local verification. No other PDF runtime ships.
- The page images use 512 × 512 clipped tiles after a first preview of up to 1,024 × 1,024 pixels. The application accounts for 64 MiB of cached display data, 8 MiB of thumbnails, 16 MiB of text and geometry, and 16 MiB of in-flight rasters. Print bands use at most 4 MiB each. Allocation failure can reduce tile size to 128 pixels. Cache budgets exclude allocations inside PDFium, the OS, fonts, printer drivers and general UI structures.
- PDFium can retain image streams after a page closes. For unencrypted, form-free inputs larger than 64 MiB, the viewer can rebuild parser state from the retained source between pages after 64 MiB of reads. It verifies the new reader's page count, permissions and form type. This heuristic reduced retained scan data in the test corpus. It is not a process memory limit. All 31 original sheets still rendered after replacing the test pathname.
- One active engine request and at most eight pending requests share one PDFium thread per viewer. A second temporary thread handles saving or spooling without calling PDFium. A 14 ms cooperative slice is a pause target. No engine thread is terminated forcibly. There is no crash isolation or sandbox.
- The viewer accepts up to 2 GiB and one million physical pages. It limits the outline to 32 levels, 512 siblings per branch and 4,096 nodes. At most 512 link annotations are inspected on one page. Search is literal within a page and accepts up to 1,024 UTF-16 units. Text quality and order depend on PDFium's mapping. OCR and semantic reading of tagged PDFs are outside scope.
- XFA documents identified by PDFium are declined. Existing ordinary AcroForm appearances can be displayed and printed. No form edits, PDF script callbacks, signature validation or automatic actions run. Supported low-resolution printing is capped at 150 DPI. Unrestricted raster printing targets 300 DPI on paper. The screen rotation is ignored for printing.
- The test suite has no reason to change the user's clipboard, file associations, power settings or printer defaults. The clipboard check requires a noninteractive station before it copies and retrieves synthetic text. See the [Windows window station API](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-createwindowstationw).
