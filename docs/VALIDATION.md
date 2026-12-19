# Validation report · PDF Viewer 1.0.0-preview.3

**19 December 2026 · Windows 11 x64**

Preview 3 passed the automated editor, reader, print-to-file and performance checks on the development PC. The suite opened and rendered the first and last pages of all **24 valid PDFs** and confirmed the original SHA-256 values for **all 32 files** after editing and printing. Tests used generated documents only.

[Editing in dark mode](editor.png) · [Editing in light mode](editor-light.png) · [Current test records](results/preview3/) · [Preview 2 report](PREVIEW_2.md)

## Editing and saving

| Check | What passed |
|---|---|
| [Change and add text](results/preview3/native.log) | Replaced an existing text object, removed the old words from the visible text layer, and added a searchable line. Three comparisons found zero changed pixels outside the edited lines. |
| [Text after reopening](results/preview3/visual.log) | Checked accented Latin text, Arabic joining and ligatures, changed text in a previously saved font subset, and repeated saves. The native and independent readers both checked output. |
| [Select and move objects](results/preview3/editor.log) | Double-click editing, F6 selection, arrow-key moves with a rotated view, image drag and removal, zoomed editing on page 3, and switching Windows colors with a selection. |
| [Drawing and history](results/preview3/editor.log) | Highlight, pen, canceled gesture, 12 rapid strokes, single-stroke undo, redo, and clearing redo after a new edit. Rotation, confirmed page deletion and undo passed. The final page cannot be deleted. |
| [Protect the original](results/preview3/native.log) | Signed and password-protected examples stayed read-only. Save cancellation, failure and retry, source rename, alias detection and a changed destination were exercised. The UI kept the draft after a failed save and prompted before leaving an unsaved document. |
| [Page integrity](results/preview3/visual.log) | Checked cropped and rotated pages, retained form values, annotation, outline, links, moved and removed images, and visible ink outside the text layer. |
| [Large inputs](results/preview3/native.log) | Edits on a 2,000-page file and retained draft content after heavy reads on a 249 MiB scan. Checked history and text limits. |
| [Printing a draft](results/preview3/full.log) | A local Microsoft Print to PDF job included a new mark before the draft was saved. The [comparison script](../tests/verify.py) checked the color change against a printout of the original page. |

The editor builds a candidate from the open file and the current history, then renders a preview before applying a change. Save As writes a temporary PDF and reopens it. It checks the page count, dimensions and extracted characters on changed pages and renders those pages before replacing the selected destination. The source stays open read-only.

**Limits.** PDF text can be split across objects or stored as outlines or pixels. Editing supports separate, visible, top-level text and image objects. There is no paragraph reflow, OCR or form filling. A fallback font can change spacing. Complex scripts, custom encodings and clipping paths can affect fidelity. Review saved pages and links, especially after deleting a page. A visual or text-layer check cannot prove that information has been erased. **Do not use object or page removal for secure redaction.**

## Reading, appearance and accessibility

- [Windows theme](results/preview3/theme.log) — The app followed the Windows app preference independently of the taskbar preference in an isolated test. Fifty mode changes retained the page, cached raster, active search, focus, selection and fullscreen state. All 278,400 compared page pixels matched across modes, including the search highlight. GDI objects went from 81 to 79.
- [Scaling and gestures](results/preview3/keys.log) — A live window moved between 96 and 120 DPI displays and back. Simulated layouts covered 100%, 150%, 200% and 300% scaling and a 3840 × 2160 window. Selection, links, hand drag and pointer-centered zoom were checked across four rotations.
- [Windows UI Automation](results/preview3/access.log) — The extracted viewer exposed toolbar names, active editing tool, enabled and disabled actions, pen width and color, page pane, bookmarks, thumbnails, search and read-only page text. All ten Match case changes agreed with the native checkbox state, including one delayed transition.
- [Opening and reading](results/preview3/full.log) — Checked [file-picker selection and cancellation](results/preview3/picker.log), the [Windows shell open command](results/preview3/shell.log), Unicode paths, drag and drop, password retry, link navigation, page history, bookmarks, [isolated clipboard text](results/preview3/clipboard.log), settings, reload and recovery after a failed open.
- [Endurance](results/preview3/endurance.log) — After five warm-ups, 250 open, select and close cycles completed with a theme switch in each cycle. At cycle 250 the harness reported 409 handles, 65 GDI objects and 12,177,408 private bytes. A [separate 50-cycle test](results/preview3/reuse.log) also passed.

## Rendering and printing

The [corpus manifest](results/corpus.json) records 10 ordinary files, 8 mixed files, 6 stress files, 7 negative cases and a text allocation case. The manifest matched the earlier run byte for byte. The [native tests](results/preview3/native.log) checked invalid inputs, unsupported security, XFA, permissions, memory budgets and the half-million-character selection limit.

The [independent comparison](results/preview3/comparison.json) used Poppler to render references. After a 0.8-pixel Gaussian blur the maximum mean absolute RGB channel difference on a 0–255 scale was 3.900 across seven display samples and 2.236 across four print samples. All were below the threshold of 6. Targeted checks also covered text, forms, transparency, a stamp, normalized page ranges, copies, low-resolution output and cancellation. These samples cannot detect every rendering defect.

Only **Microsoft Print to PDF** received test jobs. No physical print job was submitted.

## Performance on the test PC

Windows 11 Enterprise 25H2 build 26200.9974, Intel Core i7-1355U, approximately 24 GiB of RAM and NVMe storage. The timing harness launched the release executable on a private desktop at 1920 × 1080 and 96 DPI. New-process timing begins before process creation and ends after the initial responsive window and requested redraw, including a page preview for file launches. It excludes display scanout and subsequent high-resolution tiles.

| Measurement | Observations | Result |
|---|---:|---|
| [Warm startup, empty window](results/preview3/startup.csv) | 30 | Median 76.18 ms, p95 121.73 ms |
| [Warm startup with documents](results/preview3/startup.csv) | 300 | Per-file p95 ranged from 138.20 to 317.26 ms |
| [New unbuffered file copies](results/preview3/fresh.csv) | 220 | Empty p95 443.74 ms, highest document p95 543.60 ms |
| [Tab key to focus repaint](results/preview3/feedback.csv) | 120 | Highest p95 2.82 ms across open, render, search and print |
| [Next page plus redraw](results/preview3/navigation.csv) | 480 | Highest p95 17.72 ms across 16 page and sidebar combinations |
| [Private memory](results/preview3/memory.csv) | 10 cases | 5.55 MiB empty, 48.27 MiB ordinary reading, 152.62 MiB highest stress peak |
| [Idle CPU](results/preview3/benchmark.log) | Two 30-second samples | Empty 0.0521%, settled reading 0.0000% |

Each warm case followed an unrecorded warm-up. Percentiles use nearest rank. The [fresh-file test](results/preview3/fresh.log) verified 640 distinct file identities and compared contents after exit. Windows caches and background activity remained uncontrolled. The [full metrics](results/preview3/metrics.log) can be recalculated from the CSV files using the [test instructions](../README.md#run-the-checks). Results describe this PC only.

## Distribution and remaining checks

The unsigned Windows ZIP contains 28 files totaling 8,802,348 bytes after extraction. The [standalone check](results/preview3/smoke.log) launched both an empty window and an ordinary document from a separate path containing spaces with only Windows and System32 on PATH. All test processes closed cleanly. See the [dependency record](DEPENDENCIES.md) for the compiler, engine, system libraries and included notices.

A clean Windows installation, physical printer output, live Narrator speech, switching the actual Windows contrast theme, a physical 4K display and the full Explorer **Open with** chooser remain manual checks. The [controlled cold-start procedure](../README.md#controlled-cold-measurements) needs a dedicated reference PC and a restart for every observation. Fresh copies do not establish cold-start performance.
