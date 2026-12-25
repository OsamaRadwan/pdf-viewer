# Linux preview validation

**PDF Viewer 1.0.0-preview.3 · Linux x86-64 · 25 December 2026**

The application was built with GCC 11.4, Qt 6.2.4 and PDFium 161.0.8206.0 on Ubuntu 22.04 under WSL 2. The window tests ran on isolated X11 and Wayland desktops. A separate Debian 12 filesystem tested installation with Qt 6.4.2. Both environments shared the WSL 2 Linux kernel.

[Reading a PDF with thumbnails](linux-reading.png) · [Dark editor](linux-editor.png) · [Build and test instructions](../linux/README.md)

All six test groups passed in the release build and again with AddressSanitizer and UndefinedBehaviorSanitizer. They covered startup without a display, editing, reading, storage and printing, desktop controls, and independent checks on the saved PDFs. The sanitizer run used the same prebuilt PDFium library and had leak detection disabled.

## Document checks

| Area | Result |
|---|---|
| Reading | All 24 valid documents opened. First and last page renders matched clipped regions within tolerance. |
| Error handling | Invalid, empty, truncated and zero-page files, unsupported XFA and security methods, and wrong passwords were rejected. A cyclic outline stayed bounded. |
| Stress cases | A 2,000-page document, a 249 MiB scan, a 200-inch poster at 800%, mixed page sizes, dense vectors and a 500,000-character page exercised memory limits and cancellation. |
| Editing | Existing text replacement, added text, font size and color, moving and removing text and images, pen strokes, highlights, rotation, deletion, undo and redo passed. Arrow keys moved a selected image by 1 point or 10 with Shift. Changing pages cleared the selection. |
| International text | Tests covered an Arabic filename, accent marks, Arabic search, embedded text, repeated saves and replacement of an Arabic line. |
| Preservation | Form appearances, stamps, links and bookmarks survived the tested edits. Each of the original 32 test files kept its SHA-256. |
| File safety | Tests rejected the original path, aliases, hard links, symlinks, special files, unexpected changes and files over 2 GiB. Canceled and failed writes preserved the previous destination. |
| Printing | The Qt PDF print target handled selected ranges, current page, actual size, mixed sizes, forms and annotations. Poppler confirmed that printed output included an unsaved highlight and measured at most 150 dpi on the restricted output. |

## Desktop and packaging

The Qt window tests cover document navigation, link jumps, thumbnails, bookmarks, search in both directions, copying, both color themes, a simulated desktop theme notification, drag and drop, optional history, passwords, edit dialogs and unsaved changes. The tests passed at 100%, 150% and 200% scaling on X11. Three consecutive Wayland runs passed on Weston with a virtual keyboard and pointer. The optional Wayland run in `linux/test.sh` also passed.

APT installed the Debian package on Ubuntu 22.04.5 and Debian 12.15 with recommended packages disabled. Desktop keystrokes added text, undid and redid the change, saved a copy and opened the print dialog. Poppler read back the added text. The Ubuntu run used a filename with spaces and Arabic letters. The Debian run used an unprivileged account. The portable archive passed the same checks in a folder with spaces in its name.

Both installations retained the bundled notices in `/usr/share/doc/osamaradwan-pdf-viewer/copyright`, including on a minimal Ubuntu system that omits most documentation. Removing the package cleared its executable, library, application menu entry, icon and documentation on both systems.

The [packaging script](../linux/package.sh) creates an installer, a portable archive and a Linux source archive. A clean source extraction compiled and ran the test suite. Repackaging on the same toolchain produced matching SHA-256 checksums for all three archives. The PDFium library is private to the application. Qt and the font libraries come from the operating system.

## Scope

The tests used synthetic documents. They did not send a job to a physical printer, run on bare-metal Linux, test ARM processors or cover every desktop environment. The Windows deterministic regression suite was also rerun in a separate build directory. The existing Windows downloads and GitHub release were left unchanged.
