# Build and dependency record

This record applies to **PDF Viewer 1.0.0-preview.3** for Windows 11 x64. The [bootstrap script](../build.ps1) checks the two compressed archives by SHA-256 before extraction. It checks the PDFium DLL and its no-V8, no-XFA, non-debug and non-component flags on each invocation. The source package contains the native viewer code and build recipe. It does not bundle toolchains or the PDFium source tree.

## Native viewer

The build used [w64devkit 2.12.0 for x64](https://github.com/skeeto/w64devkit/releases/tag/v2.12.0), including GCC 16.2.0, GNU Make 4.4.1, GNU ld and windres 2.47.20260726. The kit's MinGW-w64 header macros report 14.0.0 alpha. The viewer uses these headers and import libraries with `WINVER` and `_WIN32_WINNT` set to `0x0A00`. It does not use a separate Microsoft SDK installation.

The [Makefile](../Makefile) selects C++20, `-Os`, section garbage collection, static C++ runtime linkage, the Unicode Windows subsystem, stripped release binaries and a zero PE linker timestamp. The manifest requests Per-Monitor V2, common controls v6, long paths and the caller's privilege level. The built-in icon is in [assets](../assets/viewer.ico) with [its generator](../tools/icon.ps1). Regenerating the icon is unnecessary for a build.

## Windows appearance

The [theme code](../src/theme.cpp) reads the current user’s `AppsUseLightTheme` value, checks the Windows high contrast flag and responds to system notifications. The viewer only reads this preference. A missing or unrecognized value selects light mode. The [Windows title bar](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/ui/apply-windows-themes) uses `DWMWA_USE_IMMERSIVE_DARK_MODE`. [SetWindowTheme](https://learn.microsoft.com/en-us/windows/win32/api/uxtheme/nf-uxtheme-setwindowtheme) requests matching common-control styles where available. The dark visual style names are optional and appearance can vary with Windows builds.

The native menu uses [MSAAMENUINFO](https://learn.microsoft.com/en-us/windows/win32/winauto/exposing-owner-drawn-menu-items) for the accessible names of custom-drawn entries. [Direct annotation](https://learn.microsoft.com/en-us/windows/win32/winauto/using-direct-annotation) exposes the document pane and its keyboard focus behavior. These features use Windows system libraries and add no separate theme runtime.

## PDF engine

This preview uses the unmodified **prebuilt** `pdfium-win-x64.tgz` from the [161.0.8206.0 release](https://github.com/bblanchon/pdfium-binaries/releases/tag/chromium/8206). Its release notes identify `chromium/8206`. The corresponding [PDFium revision](https://pdfium.googlesource.com/pdfium/+/9469fd74d12d2ed03cbbf600962d95cb032bf7b9/) is `9469fd74d12d2ed03cbbf600962d95cb032bf7b9`. The [binary packaging repository](https://github.com/bblanchon/pdfium-binaries/tree/eef255536b8752cbf8f71ea48e038a9e6d9e36f7) has a separate revision, `eef255536b8752cbf8f71ea48e038a9e6d9e36f7`.

The engine's upstream [installation recipe](https://github.com/bblanchon/pdfium-binaries/blob/eef255536b8752cbf8f71ea48e038a9e6d9e36f7/steps/01-install.sh) specifies Windows SDK 10.0.28000.0. The [pinned DEPS file](https://pdfium.googlesource.com/pdfium/+/9469fd74d12d2ed03cbbf600962d95cb032bf7b9/DEPS) references `tools/clang` revision `1692d7278beb9a529be6e860f5f029cc37d0ca83`. Its [Clang package declaration](https://chromium.googlesource.com/chromium/src/tools/clang/+/1692d7278beb9a529be6e860f5f029cc37d0ca83/scripts/update.py) names LLVM 24, `llvmorg-24-init-22088-g7ba4f04e-2`. These values describe the upstream recipe. The exact compiler process and SDK used by the binary publisher were not independently observed. The local reproducibility boundary is the downloaded archive and DLL hashes.

The package includes these `args.gn` settings verbatim. See the publisher's [GN configuration](https://github.com/bblanchon/pdfium-binaries/blob/eef255536b8752cbf8f71ea48e038a9e6d9e36f7/steps/05-configure.sh) and [Ninja build](https://github.com/bblanchon/pdfium-binaries/blob/eef255536b8752cbf8f71ea48e038a9e6d9e36f7/steps/06-build.sh).

```gn
is_component_build = false
is_debug = false
pdf_enable_v8 = false
pdf_enable_xfa = false
pdf_is_standalone = true
pdf_use_partition_alloc = false
target_cpu = "x64"
target_os = "win"
treat_warnings_as_errors = false
```

PDFium is the only PDF implementation in the application. It provides random-access loading, page rendering, annotations, passive AcroForm appearances, character data, navigation, [page object editing](https://pdfium.googlesource.com/pdfium/+/9469fd74d12d2ed03cbbf600962d95cb032bf7b9/public/fpdf_edit.h) and [saving](https://pdfium.googlesource.com/pdfium/+/9469fd74d12d2ed03cbbf600962d95cb032bf7b9/public/fpdf_save.h). Screen and print paths share the same renderer. Only the engine thread calls into the DLL, including shutdown. This build performs no document scripting, automated actions or form input.

The editor uses the [ICU library supplied with Windows](https://learn.microsoft.com/en-us/windows/win32/intl/international-components-for-unicode--icu-) for [Arabic shaping](https://unicode-org.github.io/icu-docs/apidoc/released/icu4c/ushape_8h.html) and [bidirectional text](https://unicode-org.github.io/icu-docs/apidoc/released/icu4c/ubidi_8h.html). It uses Windows normalization and GDI font APIs to map characters for extraction and to obtain installed fonts for new non-ASCII text. A PDF can include a subset of an installed font where embedding is permitted. The application package contains no font files.

## Inputs and hashes

For an offline build place the two archives at the paths below. The toolchain archive is extracted with Windows tar. Its self-extracting stub is never launched.

| Path | SHA-256 |
|---|---|
| [`.build/w64devkit.7z.exe`](https://github.com/skeeto/w64devkit/releases/download/v2.12.0/w64devkit-x64-2.12.0.7z.exe) | `1d4842404cc394b15e49978707e8995c8ba29da366bcd2c34561381ddd556d5e` |
| [`.build/pdfium-win-x64.tgz`](https://github.com/bblanchon/pdfium-binaries/releases/download/chromium/8206/pdfium-win-x64.tgz) | `6b24b1d1247e2471ef90042546ec8500bffc3d6948b03c367bc148e87dd45489` |
| `dist/pdfium.dll` | `6cf559f7cfc9b780802a2416494b3b3043f67be8e09b08037a3b35e6a7002f8b` |

For an engine update, inspect the release tree, revision, compiler recipe, disabled features and license inventory again. Update the bootstrap pins, About dialog, notice index and this record together. Build in a fresh directory and repeat the corpus and performance checks. No updater runs as part of the viewer.

## Runtime file accounting

| Payload | Bytes | Purpose |
|---|---:|---|
| `PDFViewer.exe` | 532,992 | Viewer, icon, menus, dialog resources, C++ and MinGW runtime code |
| `pdfium.dll` | 8,073,216 | PDF parsing, rendering, editing and saving |
| `Notices/PDFium` | 135,150 | Binary package license, all 18 supplied component notices, VERSION and args.gn |
| MinGW and GCC notices | 53,547 | Kit's runtime notice, GNU GPLv3 and GCC Runtime Library Exception |
| Guide and notice index | 7,443 | Keyboard instructions and credits |
| **Total** | **8,802,348** | **28 files** |

Static runtime code is counted inside the executable. The two GCC notice documents correspond to [GCC 16.2.0 COPYING3](https://gcc.gnu.org/git/?p=gcc.git;a=blob;f=COPYING3;hb=refs/tags/releases/gcc-16.2.0) and [COPYING.RUNTIME](https://gcc.gnu.org/git/?p=gcc.git;a=blob;f=COPYING.RUNTIME;hb=refs/tags/releases/gcc-16.2.0). The [notice index](../notices/README.txt) includes the FreeType and Independent JPEG Group credits.

Import inspection of the release PE files found `pdfium.dll` and Windows system libraries. The executable imports `WinHttpCrackUrl` to parse clicked web addresses locally. There is no HTTP client request path in the viewer. Python, Poppler, the compiler, the test harness and corpus are development tools or fixtures and contribute zero runtime bytes.
